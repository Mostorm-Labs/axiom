#include "canvas/render/selection_region_geometry.hpp"
#include "canvas/render/internal/temporary_outline.hpp"
#include "canvas/scene/corner_geometry.hpp"
#include "selection_region_geometry_internal.hpp"
#include "exact_history_path_observer.hpp"
#include "long_query_preparation_observer.hpp"
#include "canvas/foundation/internal/g5_observation.hpp"
#include "canvas/scene/sketch_geometry.hpp"
#include "canvas/ink/compact_geometry.hpp"
#if CANVAS_RENDER_HAS_SKIA
#include "skia_prepared_geometry.hpp"
#include "temporary_outline_internal.hpp"
#include "skia_mask_history.hpp"
#include "navigation_mask_plan.hpp"
#include "navigation_mask_observation.hpp"
#include "mask_residency_policy.hpp"
#include "mask_primitive_observation.hpp"
#include "skia_geometry_internal.hpp"
#include "connector_cap_geometry.hpp"
#include "cpu_exact_path_kernel.hpp"
#include "compact_contour_skia_path.hpp"
#include "canvas/render/brush_outline_skia_path.hpp"
#include "canvas/render/image_crop_geometry.hpp"
#include "canvas/text/text_layout.hpp"
#include "canvas/semantic/table_content.hpp"
#include "include/core/SkMatrix.h"
#include "include/core/SkPathUtils.h"
#include "include/pathops/SkPathOps.h"
#include <algorithm>
#include <cmath>
#include <chrono>
#include <new>
#include <list>
#if defined(AXIOM_ENABLE_FRAME_TIMING)
#include <cstdio>
#endif
namespace canvas::render {
namespace internal {
using ErasePathUsage=MaskHistoryUsage;
struct EraseMaskPathCache::Entry {
    resources::ResourceLease lease;semantic::EraseMaskGeometry geometry;SkPath path;
    std::shared_ptr<ErasePathUsage> usage;std::size_t bytes=0;std::uint64_t used=0;
    std::function<void()> retireIndex;
    ~Entry(){if(retireIndex)retireIndex();if(usage){usage->bytes-=bytes;
#if defined(AXIOM_UR2D_TESTS) || defined(AXIOM_MASK_PRIMITIVE_OBSERVATION)
        usage->categories[5]-=bytes;
#endif
    }}
};
struct ExactHistoryProof final {
    scene::SharedVector<semantic::EraseMaskRecord> records;
    std::vector<std::weak_ptr<const EraseMaskPathCache::Entry>> paths;
    std::shared_ptr<MaskHistorySourceCharge> source;
    resources::ResourceLease metadata;
    std::shared_ptr<MaskHistoryUsage> usage;
    std::size_t bytes=0;
    std::uint64_t used=0,identity=0;
    ~ExactHistoryProof(){if(usage){usage->bytes-=bytes;
#if defined(AXIOM_UR2D_TESTS) || defined(AXIOM_MASK_PRIMITIVE_OBSERVATION)
        usage->categories[3]-=bytes;
#endif
    }}
};
#if defined(AXIOM_UR2D_TESTS)
SkPath longQueryPreparationPath(const std::shared_ptr<const EraseMaskPathCache::Entry>& e){return e?e->path:SkPath{};}
#endif
}
namespace {
using Hit=SelectionGeometryHit;
float f(double v){return static_cast<float>(v);}
std::optional<SkPath> timedQueryOp(const SkPath& a,const SkPath& b,SkPathOp op,std::uint64_t* nanoseconds){
    G5_SCOPE(g5ExactOp,op==kDifference_SkPathOp?foundation::internal::g5::Tag::wa_difference:foundation::internal::g5::Tag::wa_intersection,foundation::internal::g5::Purpose::none);
#if defined(AXIOM_G5_UR0_DIAGNOSTICS) || defined(AXIOM_UR2D_TESTS)
    const auto started=std::chrono::steady_clock::now();const auto result=Op(a,b,op);
    if(nanoseconds)*nanoseconds+=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-started).count();return result;
#else
    (void)nanoseconds;return Op(a,b,op);
#endif
}

SkRect rect(double x,double y,double w,double h){return SkRect::MakeXYWH(f(x),f(y),f(w),f(h));}
SkPath rectangle(double x,double y,double w,double h){SkPathBuilder b;b.addRect(rect(x,y,w,h));return b.detach();}
SkPath stroke(const SkPath& path,double width,SkPaint::Cap cap=SkPaint::kButt_Cap) {
    SkPaint p;p.setStyle(SkPaint::kStroke_Style);p.setStrokeWidth(f(width));p.setStrokeCap(cap);p.setStrokeJoin(SkPaint::kRound_Join);
    return skpathutils::FillPathWithPaint(path,p);
}
bool unite(SkPath& a,const SkPath& b){auto r=Op(a,b,kUnion_SkPathOp);if(!r)return false;a=*r;return true;}
std::optional<SkPath> erasePath(const semantic::EraseMaskGeometry& mask,std::uint64_t* unions=nullptr) {
        G5_SCOPE(g5Build,foundation::internal::g5::Tag::wa_path_build,foundation::internal::g5::Purpose::none);
        return internal::cpuExactPath(mask,unions);
}
bool fillVisible(const RuntimeSceneRecord& r) {
    for(const auto& p:r.properties.entries)if(p.field_id==0x100U)if(const auto* v=std::get_if<semantic::FillStyleValue>(&p.value)) {
        const auto* solid=std::get_if<semantic::SolidFill>(v);if(const auto* pattern=std::get_if<semantic::PatternFillV1>(v))return pattern->color.a>0;return solid&&solid->color.a>0;
    }
    return r.kind!=semantic::ObjectKind::kVectorPath || std::none_of(r.properties.entries.begin(),r.properties.entries.end(),[](const auto& p){return p.field_id==0x102U;});
}
Hit geometry(const RuntimeSceneRecord& r,SkPath& path,std::vector<SkPath>& decorations,bool applyMasks=true,internal::ExactQueryWork* exact=nullptr,
             SelectionGeometryUse use=SelectionGeometryUse::kRegion) {
    const auto* connector=std::get_if<scene::ConnectorGeometry>(&r.derivedGeometry);
    const bool warning=connector && connector->showsWarning() && use==SelectionGeometryUse::kPoint;
    switch(r.kind) {
    case semantic::ObjectKind::kVectorPath: {
        const auto* c=std::get_if<semantic::VectorPathContent>(&r.content.get());if(!c)return Hit::kInvalid;
        const auto body=internal::semanticPath(c->geometry);
        if(fillVisible(r))path=body;
        for(const auto& e:r.properties.entries)if(e.field_id==0x101U)if(const auto* v=std::get_if<semantic::StrokeStyleValue>(&e.value))if(const auto* s=std::get_if<semantic::SolidStroke>(v);s&&s->color.a>0&&s->width>0)if(!unite(path,skpathutils::FillPathWithPaint(body,internal::geometryStrokePaint(*s))))return Hit::kInvalid;
        break;
    }
    case semantic::ObjectKind::kVectorStroke: {
        if(const auto* c=std::get_if<semantic::BrushStrokeContent>(&r.content.get())) {
            if(c->stroke.snapshot.paint.alpha*c->stroke.snapshot.paint.opacity>0)
                path=buildVectorBrushOutlineSkPath(c->stroke.vector_output.outline,c->stroke.vector_output.fill_rule,c->stroke.vector_output.closed);
        } else if(const auto* compact=std::get_if<semantic::CompactStrokeContent>(&r.content.get())) {
            const auto& s=compact->stroke;const auto& config=s.config;
            const auto valid=semantic::validCompactStroke(s);
            if(exact){++exact->fullValidations;if(valid)exact->validationKnots+=s.knots.size();else ++exact->invalidValidationScans;}
            if(!valid)return Hit::kInvalid;
            if(config.family!=foundation::InkFamily::kRound&&config.family!=foundation::InkFamily::kMarker)return Hit::kUnsupported;
            if(config.opacity*config.color[3]<=0)break;
            if(config.algorithmVersion!=4)return Hit::kUnsupported;
            // Reuse the renderer's compiler and ribbon path, including pressure,
            // smoothing, caps and tapers. No second brush geometry algorithm.
            if(exact){++exact->compileCalls;exact->compileInputs+=s.knots.size();}
            const auto contour=ink::compileCompactContour(config,s.knots);
            for(std::size_t i=0;i+1<contour.patches.size();++i)
                {decorations.push_back(internal::compactContourRibbon(std::span(contour.patches).subspan(i,2)));if(exact)++exact->constructedComponents;}
            for(const auto& cap:contour.caps){
                SkPathBuilder b;b.addCircle(0,0,f(cap.radius));auto p=b.detach();
                SkMatrix matrix;matrix.setTranslate(f(cap.x),f(cap.y));
                if(config.family==foundation::InkFamily::kMarker){matrix.preRotate(f(config.markerAngle*57.29577951308232));matrix.preScale(1,f(config.markerFlatness));}
                decorations.push_back(p.makeTransform(matrix));if(exact)++exact->constructedComponents;
            }
        } else if(const auto* legacy=std::get_if<semantic::VectorStrokeContent>(&r.content.get())) {
            const auto* data=std::get_if<semantic::VectorStrokeData>(&legacy->stroke.data);if(!data)return Hit::kInvalid;
            if(legacy->stroke.brush.opacity*legacy->stroke.brush.color.a<=0)break;
            for(std::size_t i=1;i<data->samples.size();++i) {
                const auto a=data->samples[i-1].position,b=data->samples[i].position;
                SkPathBuilder line;line.moveTo(f(a.x),f(a.y));line.lineTo(f(b.x),f(b.y));
                if(!unite(path,stroke(line.detach(),legacy->stroke.brush.nominal_size)))return Hit::kInvalid;
            }
        } else return Hit::kInvalid;
        break;
    }
    case semantic::ObjectKind::kDabStroke: {
        const semantic::DabStrokeData* data=nullptr;bool disk=false;double alpha=0;
        if(const auto* c=std::get_if<semantic::DabBrushStrokeContent>(&r.content.get())) {
            // Textured chalk/membrane alpha coverage is not a disk oracle.
            if(c->stroke.snapshot.material_mode!=1||c->stroke.snapshot.package_revision>=3)return Hit::kUnsupported;
            data=&c->stroke.dab_output;disk=true;alpha=c->stroke.snapshot.paint.alpha*c->stroke.snapshot.paint.opacity;
        } else if(const auto* legacy=std::get_if<semantic::DabStrokeContent>(&r.content.get())) {
            data=std::get_if<semantic::DabStrokeData>(&legacy->stroke.data);alpha=legacy->stroke.brush.opacity*legacy->stroke.brush.color.a;
        }
        if(!data)return Hit::kInvalid;if(alpha<=0)break;
        for(const auto& d:data->dabs)if(d.opacity>0&&d.size>0) {
            SkPathBuilder b;const auto area=rect(d.center.x-d.size/2,d.center.y-d.size/2,d.size,d.size);
            if(disk)b.addOval(area);else b.addRect(area);
            if(!unite(path,b.detach()))return Hit::kInvalid;
        }
        break;
    }
    case semantic::ObjectKind::kConnector: {
        const auto* g=connector;
        if(!g || (g->status!=runtime::ConnectorRouteStatus::kReady && !warning) || g->route.size()<2)return Hit::kUnsupported;
        semantic::SolidStroke style{{1,1,1,1},4};
        for(const auto& p:r.properties.entries)if(p.field_id==0x101U)if(const auto* v=std::get_if<semantic::StrokeStyleValue>(&p.value)) {
            const auto* solid=std::get_if<semantic::SolidStroke>(v);if(!solid)return Hit::kMiss;style=*solid;
        }
        if(style.width<=0||style.color.a<=0)return Hit::kMiss;
        auto paint=internal::geometryStrokePaint(style);
        if(warning) {
            // A failed route exposes just its current diagnostic chord for point picking.
            internal::applyConnectorWarningPaint(paint);
            SkPathBuilder chord;
            chord.moveTo(g->route.front().x,g->route.front().y);
            chord.lineTo(g->route.back().x,g->route.back().y);
            path=skpathutils::FillPathWithPaint(chord.detach(),paint);
            break;
        }
        const auto shaftInk=[&](const SkPath& centerline,bool first,bool last)->std::optional<SkPath> {
            auto ink=skpathutils::FillPathWithPaint(centerline,paint);
            const auto cap=internal::connectorCapOverhang(*g,paint,first,last);
            return cap.isEmpty()?std::optional<SkPath>{std::move(ink)}:Op(ink,cap,kDifference_SkPathOp);
        };
        if (!g->curved && std::any_of(r.properties.entries.begin(),r.properties.entries.end(),[](const auto& e){return e.field_id==0x103U;})) {
            const auto rounded=scene::sketchGeometry(r.content,r.properties,g);if(!rounded)return Hit::kInvalid;
            paint.setStrokeWidth(f(style.width*rounded->outlineWidthScale));
            const auto ink=shaftInk(internal::semanticPath(rounded->outline),true,true);
            if(!ink)return Hit::kInvalid;
            path=*ink;
        } else {
            const auto shaft = scene::connectorShaft(*g);
            if (g->curved) {
                SkPathBuilder centerline;
                centerline.moveTo(shaft.front().x, shaft.front().y);
                for (const auto p : std::span(shaft).subspan(1)) centerline.lineTo(p.x, p.y);
                const auto ink = shaftInk(centerline.detach(), true, true);
                if (!ink) return Hit::kInvalid;
                path = *ink;
            } else {
                for (std::size_t i = 1; i < shaft.size(); ++i) {
                    SkPathBuilder centerline;
                    centerline.moveTo(shaft[i - 1].x, shaft[i - 1].y);
                    centerline.lineTo(shaft[i].x, shaft[i].y);
                    const auto ink = shaftInk(centerline.detach(), i == 1, i + 1 == shaft.size());
                    if (!ink || !unite(path, *ink)) return Hit::kInvalid;
                }
            }
        }
        for (bool start : {false, true}) {
            const auto marker = scene::connectorMarkerGeometry(*g, start);
            if (!marker.count) continue;
            auto outline = internal::connectorMarkerPath(marker);
            if (!marker.filled) {
                auto markerPaint = internal::geometryStrokePaint(style);
                markerPaint.setPathEffect(nullptr);
                markerPaint.setStrokeJoin(SkPaint::kRound_Join);
                outline = skpathutils::FillPathWithPaint(outline, markerPaint);
            }
            decorations.push_back(std::move(outline));
        }
        break;
    }
    case semantic::ObjectKind::kTable: {
        const auto* t=std::get_if<semantic::TableContent>(&r.content.get());if(!t)return Hit::kInvalid;
        for(std::size_t i=0;i<t->cells.size();++i){const auto area=semantic::tableCellRect(*t,i);const auto cell=rectangle(area[0],area[1],area[2]-area[0],area[3]-area[1]);
            if(t->cells[i].fill.a>0&&!unite(path,cell))return Hit::kInvalid;
            if(r.textLayout&&i<r.textLayout->tableCells.size())if(const auto& layout=r.textLayout->tableCells[i])for(const auto& line:layout->lines)if(line.utf8End>line.utf8Start){const auto& b=line.bounds;const auto text=rectangle(area[0]+6+b.left,area[1]+6+b.top,b.right-b.left,b.bottom-b.top);const auto clipped=Op(text,cell,kIntersect_SkPathOp);if(!clipped||!unite(path,*clipped))return Hit::kInvalid;}
        }
        if(t->grid.width>0&&t->grid.color.a>0){const auto width=semantic::tableWidth(*t),height=semantic::tableHeight(*t);double x=0,y=0;SkPathBuilder lines;lines.moveTo(0,0);lines.lineTo(0,f(height));for(const auto& a:t->columns){x+=a.size;lines.moveTo(f(x),0);lines.lineTo(f(x),f(height));}lines.moveTo(0,0);lines.lineTo(f(width),0);for(const auto& a:t->rows){y+=a.size;lines.moveTo(0,f(y));lines.lineTo(f(width),f(y));}if(!unite(path,stroke(lines.detach(),t->grid.width)))return Hit::kInvalid;}
        break;
    }
    case semantic::ObjectKind::kSection: {
        const auto* c=std::get_if<semantic::SectionContent>(&r.content.get());if(!c)return Hit::kInvalid;
        // Keep the established whole-boundary acquisition area. Membership and
        // header semantics still use the stable authored rectangle.
        const double titleHeight=scene::sectionTitleHeight(*c);
        path=rectangle(c->boundary.x,c->boundary.y-titleHeight,c->boundary.width,c->boundary.height+titleHeight);
        break;
    }
    case semantic::ObjectKind::kImage: {
        const auto* c=std::get_if<semantic::ImageContent>(&r.content.get());if(!c)return Hit::kInvalid;
        if(c->content_mode==semantic::ImageContentMode::kFit) {
            if(c->intrinsic_width<=0||c->intrinsic_height<=0)return Hit::kUnsupported;
            const auto source=c->source_rect.value_or(semantic::NormalizedRect{0,0,1,1});
            const auto full=imageCropSourceBounds(*c);
            path=rectangle(full.left+source.x*(full.right-full.left),full.top+source.y*(full.bottom-full.top),
                source.width*(full.right-full.left),source.height*(full.bottom-full.top));
        } else path=rectangle(0,0,c->width,c->height);
        break;
    }
    case semantic::ObjectKind::kRichText: {
        if(!r.textLayout||!r.textLayout->diagnostics.empty())return Hit::kUnsupported;
        if(r.textLayout->lines.empty())if(const auto* text=std::get_if<semantic::RichTextContent>(&r.content.get()))
            for(const auto& paragraph:text->document.paragraphs)for(const auto& run:paragraph.runs)
                if(!run.text.empty())return Hit::kUnsupported;
        for(const auto& line:r.textLayout->lines)if(line.utf8End>line.utf8Start) {
            const auto& b=line.bounds;if(!unite(path,rectangle(b.left,b.top,b.right-b.left,b.bottom-b.top)))return Hit::kInvalid;
        }
        break;
    }
    case semantic::ObjectKind::kShape: {
        const auto* c=std::get_if<semantic::ShapeContent>(&r.content.get());if(!c)return Hit::kInvalid;
        SkPathBuilder b;
        if(c->shape_kind==1)b.addRect(rect(0,0,c->width,c->height));
        else if(c->shape_kind==2)b.addOval(rect(0,0,c->width,c->height));
        else if(c->shape_kind>=3 && c->shape_kind<=5) {
            const auto polygon = scene::shapePolygon(*c);
            b.moveTo(f(polygon[0].x), f(polygon[0].y));
            const std::size_t size = c->shape_kind == 3 ? 3 : polygon.size();
            for (std::size_t i=1;i<size;++i) b.lineTo(f(polygon[i].x), f(polygon[i].y));
            b.close();
        }
        else return Hit::kUnsupported;
        // Preserve the established Skia oval/conic representation for unrounded shapes.
        // Replacing it with an equivalent cubic ellipse can make a union with
        // particular rough strokes fail in Skia PathOps.
        const bool rounded=std::any_of(r.properties.entries.begin(),r.properties.entries.end(),[](const auto& p){return p.field_id==0x103U;});
        const auto derived=rounded?scene::sketchGeometry(r.content,r.properties):nullptr;
        const auto shape=derived?internal::semanticPath(derived->body):b.detach();if(fillVisible(r))path=shape;
        for(const auto& p:r.properties.entries)if(p.field_id==0x101U)if(const auto* v=std::get_if<semantic::StrokeStyleValue>(&p.value))
            if(const auto* solid=std::get_if<semantic::SolidStroke>(v);solid&&solid->width>0&&solid->color.a>0)
                if(!unite(path,skpathutils::FillPathWithPaint(shape,internal::geometryStrokePaint(*solid))))return Hit::kInvalid;
        if(c->label) {
            const bool hasText=std::any_of(c->label->document.paragraphs.begin(),c->label->document.paragraphs.end(),[](const auto& paragraph){
                return std::any_of(paragraph.runs.begin(),paragraph.runs.end(),[](const auto& run){return !run.text.empty();});
            });
            if(hasText&&(!r.textLayout||!r.textLayout->diagnostics.empty()||r.textLayout->lines.empty()))return Hit::kUnsupported;
        }
        if(r.textLayout&&!r.textLayout->placeholder) {
            if(!r.textLayout->diagnostics.empty())return Hit::kUnsupported;
            SkPath label;
            const auto sx=r.textLayout->shapeLabel?r.textLayout->labelScaleX:1.0F;
            const auto sy=r.textLayout->shapeLabel?r.textLayout->labelScaleY:1.0F;
            for(const auto& line:r.textLayout->lines)if(line.utf8End>line.utf8Start) {
                const auto& area=line.bounds;
                if(!unite(label,rectangle(area.left*sx,area.top*sy,(area.right-area.left)*sx,(area.bottom-area.top)*sy)))return Hit::kInvalid;
            }
            // Published fragments already contain the label offset. Match the
            // painter's scale and shape clip without measuring text again.
            const auto clipped=Op(label,shape,kIntersect_SkPathOp);
            if(!clipped||!unite(path,*clipped))return Hit::kInvalid;
        }
        break;
    }
    default:return Hit::kUnsupported;
    }
    if(const auto sketch=warning ? nullptr : scene::sketchGeometry(r.content,r.properties,connector)) {
        double width=r.kind==semantic::ObjectKind::kConnector?4:r.kind==semantic::ObjectKind::kSection?1:0;
        if(const auto* table=std::get_if<semantic::TableContent>(&r.content.get()))width=table->grid.color.a>0?table->grid.width:0;
        for(const auto& e:r.properties.entries)if(const auto* v=std::get_if<semantic::StrokeStyleValue>(&e.value)){if(const auto* s=std::get_if<semantic::SolidStroke>(v))width=s->color.a>0?s->width:0;else width=0;}
        // The visible set is a union, but acquisition need not first Boolean-union
        // a complex random outline with its body. Skia PathOps can reject that
        // intermediate union even when both parts are individually valid.
        const bool roundedConnector=connector&&!connector->curved&&std::any_of(r.properties.entries.begin(),r.properties.entries.end(),[](const auto& p){return p.field_id==0x103U;});
        if(width>0&&!roundedConnector)decorations.push_back(stroke(internal::semanticPath(sketch->outline),width));
        if(width>0&&!sketch->arrowFill.commands.empty())decorations.push_back(internal::semanticPath(sketch->arrowFill));
    }
    if(applyMasks)for(const auto& mask:r.eraseMasks) {
        const auto built=erasePath(mask.geometry);if(!built)return Hit::kInvalid;
        const auto& eraser=*built;
        const auto subtract=[&](SkPath& candidate){auto remaining=Op(candidate,eraser,kDifference_SkPathOp);if(!remaining)return false;candidate=*remaining;return true;};
        if(!subtract(path))return Hit::kInvalid;
        for(auto& decoration:decorations)if(!subtract(decoration))return Hit::kInvalid;
    }
    return path.isFinite()&&std::all_of(decorations.begin(),decorations.end(),[](const auto& p){return p.isFinite();})?Hit::kHit:Hit::kInvalid;
}
}
namespace internal {
std::shared_ptr<const TemporaryNativeOutline> makeTemporaryNativeOutline(const RuntimeSceneRecord& record) noexcept {
    try {
        // Avoid unbounded PathOps work for long compact strokes; this object alone
        // falls back to its selection bounds when exact geometry is too costly.
        if (const auto* compact = std::get_if<semantic::CompactStrokeContent>(&record.content.get());
            compact && compact->stroke.knots.size() > 512) return {};
        if (const auto* vector = std::get_if<semantic::VectorPathContent>(&record.content.get());
            vector && vector->geometry.commands.size() > 8192) return {};
        if (const auto* brush = std::get_if<semantic::BrushStrokeContent>(&record.content.get());
            brush && brush->stroke.vector_output.outline.size() > 8192) return {};
        if (const auto* legacy = std::get_if<semantic::VectorStrokeContent>(&record.content.get()))
            if (const auto* data = std::get_if<semantic::VectorStrokeData>(&legacy->stroke.data);
                data && data->samples.size() > 512) return {};
        if (const auto* dab = std::get_if<semantic::DabBrushStrokeContent>(&record.content.get());
            dab && dab->stroke.dab_output.dabs.size() > 512) return {};
        if (const auto* legacy = std::get_if<semantic::DabStrokeContent>(&record.content.get()))
            if (const auto* data = std::get_if<semantic::DabStrokeData>(&legacy->stroke.data);
                data && data->dabs.size() > 512) return {};
        if (record.eraseMasks.size() > 256) return {};
        if (const auto* compact = std::get_if<semantic::CompactStrokeContent>(&record.content.get());
            compact && compact->stroke.config.algorithmVersion <= 2 &&
            compact->stroke.config.family == foundation::InkFamily::kRound) {
            const auto& stroke = compact->stroke;
            if (!semantic::validCompactStroke(stroke) || stroke.config.opacity * stroke.config.color[3] <= 0) return {};
            const auto circle = [](double x, double y, double r) {
                SkPathBuilder path; path.addCircle(f(x),f(y),f(r)); return path.detach();
            };
            const auto& first = stroke.knots.front();
            SkPath body = circle(first.x,first.y,ink::compactRadius(stroke.config,first.pressure));
            for (std::size_t i=1; i<stroke.knots.size(); ++i) {
                const auto& a=stroke.knots[i-1]; const auto& b=stroke.knots[i];
                const double dx=b.x-a.x, dy=b.y-a.y, length=std::hypot(dx,dy);
                const double ra=ink::compactRadius(stroke.config,a.pressure), rb=ink::compactRadius(stroke.config,b.pressure);
                if (length < 1e-9) continue;
                const double nx=-dy/length, ny=dx/length;
                SkPathBuilder strip;
                strip.moveTo(f(a.x+nx*ra),f(a.y+ny*ra));strip.lineTo(f(b.x+nx*rb),f(b.y+ny*rb));
                strip.lineTo(f(b.x-nx*rb),f(b.y-ny*rb));strip.lineTo(f(a.x-nx*ra),f(a.y-ny*ra));strip.close();
                if (!unite(body,strip.detach())) return {};
                const double angle=std::atan2(dy,dx)*57.29577951308232;
                const auto half=[&](double x,double y,double radius,double start) {
                    SkPathBuilder cap;cap.arcTo(rect(x-radius,y-radius,2*radius,2*radius),f(start),180,true);cap.close();return cap.detach();
                };
                if (!unite(body,half(a.x,a.y,ra,angle+90)) ||
                    !unite(body,half(b.x,b.y,rb,angle-90))) return {};
            }
            for (const auto& mask : record.eraseMasks) {
                const auto eraser=erasePath(mask.geometry);if (!eraser) return {};
                const auto remaining=Op(body,*eraser,kDifference_SkPathOp);if (!remaining) return {};
                body=*remaining;
            }
            if (body.isEmpty() || !body.isFinite()) return {};
            return std::make_shared<const TemporaryNativeOutline>(std::move(body));
        }
        SkPath body;
        std::vector<SkPath> decorations;
        if (geometry(record,body,decorations) != Hit::kHit || decorations.size() > 1024) return {};
        for (const auto& part : decorations) {
            if (part.isEmpty()) continue;
            if (body.isEmpty()) body = part;
            else if (!unite(body,part)) return {};
        }
        if (body.isEmpty() || !body.isFinite()) return {};
        if (const auto* vector = std::get_if<semantic::VectorPathContent>(&record.content.get())) {
            bool open = false, active = false;
            for (const auto& command : vector->geometry.commands) {
                if (std::holds_alternative<semantic::MoveTo>(command)) { open = open || active; active = true; }
                else if (std::holds_alternative<semantic::ClosePath>(command)) active = false;
                else active = true;
            }
            if (open || active) {
                const auto closed=Simplify(body);if (!closed) return {};
                body=*closed;
            }
        }
        return std::make_shared<const TemporaryNativeOutline>(std::move(body));
    } catch (...) { return {}; }
}
}
namespace {
SelectionGeometryHit eraseGeometryQuery(const RuntimeSceneRecord& record,const semantic::EraseMaskGeometry& mask,EraseGeometryWork* work,bool shareQuery,internal::EraseMaskPathCache* pathCache=nullptr,internal::ExactQueryWork* exact=nullptr,const internal::PreparedNavigationGeometry* prepared=nullptr,const std::shared_ptr<internal::ExactHistoryProof>& history={},MaskHistoryWork* historyWork=nullptr,const SkPath* provenQuery=nullptr,bool strictReady=false) noexcept {
    G5_SCOPE(g5Evaluate,foundation::internal::g5::Tag::wa_exact_eval,foundation::internal::g5::Purpose::none);
    try {
        std::vector<std::shared_ptr<const internal::EraseMaskPathCache::Entry>> pins;
        const auto pathFor=[&](const semantic::EraseMaskGeometry& geometry,bool historical=false){
            // A full owner-validated Worker path is pinned for this exact
            // decision. Never silently rebuild a rejected/missing import.
            if(!historical&&provenQuery)return std::optional<SkPath>{*provenQuery};
            if(pathCache)if(auto entry=strictReady?pathCache->lookup(geometry):pathCache->get(geometry,historical)){pins.push_back(entry);return std::optional<SkPath>{entry->path};}
            if(strictReady)return std::optional<SkPath>{};
            const auto at=std::chrono::steady_clock::now();std::uint64_t unions=0;
            auto path=erasePath(geometry,&unions);
            if(historyWork){
                (historical?historyWork->historyUnionOps:historyWork->queryUnionOps)+=unions;
                ++(historical?historyWork->historyPathBuilds:historyWork->queryPathBuilds);
                (historical?historyWork->historyPathNanoseconds:historyWork->queryPathNanoseconds)+=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-at).count();
            }
            return path;
        };
        const auto historicalPath=[&](std::size_t i){
            if(!strictReady&&pathCache&&history)if(auto entry=pathCache->exactHistoricalPath(history,i)){
                pins.push_back(entry);return std::optional<SkPath>{entry->path};
            }
            return pathFor(record.eraseMasks[i].geometry,true);
        };
        const auto invalidGeometry=[]([[maybe_unused]]const char* stage){
#if defined(AXIOM_ENABLE_FRAME_TIMING)
            std::fprintf(stderr,"AXIOM_ERASE_PATHOPS_FAILURE stage=%s\n",stage);
#endif
            return Hit::kInvalid;
        };
        SkPath visible;std::vector<SkPath> decorations;
        const auto status=prepared?Hit::kHit:geometry(record,visible,decorations,false,exact);if(status!=Hit::kHit)return status;
        const auto eraser=pathFor(mask);if(!eraser||!eraser->isFinite())return invalidGeometry("new_mask_path");
        const auto visitComponents=[&](const SkPath& demand,const auto& visitor){
            if(prepared){internal::ExactComponentWork local;
                const auto completed=prepared->visitExact(demand.getBounds(),visitor,local);
                if(exact){exact->indexNodes+=local.groups;exact->boundsTests+=local.boundsTests;exact->componentChecks+=local.components;exact->replayKnots+=local.replayKnots;exact->materializedPaths+=local.materializedPaths;}
                return completed;
            }
            if(!visitor(visible))return false;
            for(const auto& part:decorations)if(!visitor(part))return false;return true;
        };
        // Query only the new intersection. Subtraction distributes over the
        // component union, so a visible hit need not prepare unrelated parts.
        // Paths are query-local and built lazily once, never retained in Scene.
        std::vector<SkPath> previousMasks;
        const auto disjoint=[](const SkPath& a,const SkPath& b){
            const auto x=a.getBounds(),y=b.getBounds();
            return x.isFinite()&&y.isFinite()&&!x.isEmpty()&&!y.isEmpty()&&!SkRect::Intersects(x,y);
        };
        // Factor history out of the component loop:
        // (body intersect query) minus history == body intersect (query minus history).
        // This remains an exact PathOps query, never a raster/GPU hit test.
        // Retain the original component query below as the failure oracle:
        // a failed optional PathOps proof cannot reject an otherwise valid hit.
        if(shareQuery&&!record.eraseMasks.empty()){
            const auto sharedQuery=[&]()->std::optional<Hit>{
                bool outside=true;visitComponents(*eraser,[&](const SkPath& part){if(!part.isEmpty()&&!disjoint(part,*eraser)){outside=false;return false;}return true;});
                if(outside)return Hit::kMiss;
                auto remaining=*eraser;
                for(std::size_t i=0;i<record.eraseMasks.size();++i){
                    const auto& maskRecord=record.eraseMasks[i];
                    if(maskRecord.geometry==mask)return Hit::kMiss;
                    const auto old=historicalPath(i);if(!old||!old->isFinite())return {};
                    if(disjoint(remaining,*old))continue;
                    if(work)++work->historicalDifferences;
                    auto next=timedQueryOp(remaining,*old,kDifference_SkPathOp,historyWork?&historyWork->differenceNanoseconds:nullptr);if(!next)return {};
                    remaining=*next;if(remaining.isEmpty())return Hit::kMiss;
                }
                const auto hit=[&](const SkPath& part)->std::optional<Hit>{
                    if(part.isEmpty()||disjoint(part,remaining))return Hit::kMiss;
                    if(work)++work->componentIntersections;
                    const auto result=timedQueryOp(part,remaining,kIntersect_SkPathOp,historyWork?&historyWork->intersectionNanoseconds:nullptr);if(!result)return {};
                    return result->isEmpty()?Hit::kMiss:Hit::kHit;
                };
                std::optional<Hit> result=Hit::kMiss;
                visitComponents(remaining,[&](const SkPath& part){result=hit(part);return result&&*result!=Hit::kHit;});
                return result;
            };
            if(const auto result=sharedQuery())return *result;
        }
        // A repeat/no-op must not exhaust every brush ribbon. This is only
        // a proof of an empty query, never an approximate positive hit. Keep
        // source/new-mask validation above, including invalid-source handling.
        if(!record.eraseMasks.empty()){
            auto remaining=*eraser;
            // Optional proofs are bounded; a long mask history keeps the
            // existing lazy component query rather than front-loading it.
            constexpr std::size_t proofMasks=8;
            for(std::size_t i=0;i<std::min(record.eraseMasks.size(),proofMasks);++i){
                if(record.eraseMasks[i].geometry==mask)return Hit::kMiss;
                const auto built=historicalPath(i);
                // Failure of this optional proof is not itself rejection:
                // the original component query below still owns the result.
                if(!built||!built->isFinite())break;
                previousMasks.push_back(*built);
                if(disjoint(remaining,*built))continue;
                if(work)++work->historicalDifferences;
                auto next=timedQueryOp(remaining,*built,kDifference_SkPathOp,historyWork?&historyWork->differenceNanoseconds:nullptr);
                if(!next)break;
                remaining=*next;
                if(remaining.isEmpty())return Hit::kMiss;
            }
        }
        const auto intersects=[&](const SkPath& body){
            if(body.isEmpty()||disjoint(body,*eraser))return Hit::kMiss;
            if(work)++work->componentIntersections;
            auto overlap=timedQueryOp(body,*eraser,kIntersect_SkPathOp,historyWork?&historyWork->intersectionNanoseconds:nullptr);if(!overlap)return invalidGeometry("component_intersection");
            if(overlap->isEmpty())return Hit::kMiss;
            for(std::size_t i=0;i<record.eraseMasks.size();++i){
                if(i==previousMasks.size()){
                    const auto built=historicalPath(i);
                    if(!built||!built->isFinite())return invalidGeometry("previous_mask_path");
                    previousMasks.push_back(*built);
                }
                if(disjoint(*overlap,previousMasks[i]))continue;
                if(work)++work->historicalDifferences;
                overlap=timedQueryOp(*overlap,previousMasks[i],kDifference_SkPathOp,historyWork?&historyWork->differenceNanoseconds:nullptr);
                if(!overlap)return invalidGeometry("previous_mask_difference");
                if(overlap->isEmpty())return Hit::kMiss;
            }
            return Hit::kHit;
        };
        bool invalid=false,found=false;
        visitComponents(*eraser,[&](const SkPath& part){const auto hit=intersects(part);found=hit==Hit::kHit;invalid=invalid||hit==Hit::kInvalid;return !found;});
        return found?Hit::kHit:invalid?Hit::kInvalid:Hit::kMiss;
    }catch(const std::bad_alloc&){return Hit::kInvalid;}
}
}
SelectionGeometryHit intersectEraseGeometry(const RuntimeSceneRecord& record,const semantic::EraseMaskGeometry& mask,EraseGeometryWork* work) noexcept {
    return eraseGeometryQuery(record,mask,work,true);
}
namespace internal {
struct EraseMaskPathCache::Impl {
    // Per-entry256-byte metadata includes this list node. Erase/clear releases
    // it immediately; an empty job owner retains no uncharged vector capacity.
    std::list<std::shared_ptr<Entry>> queryPrefixes;
    using NavigationHistories=std::map<NavigationMaskIdentity,std::shared_ptr<NavigationMaskPlan>,NavigationMaskIdentityLess>;
    NavigationHistories navigationHistories;
    struct DrawIdentities {std::size_t liveRows=0;std::map<NavigationMaskIdentity,std::weak_ptr<MaskHistoryPlan>,NavigationMaskIdentityLess> plans;};
    std::shared_ptr<DrawIdentities> drawIdentities=std::make_shared<DrawIdentities>();
    std::size_t drawingCapacity=0;
    void bindCapacity(const std::shared_ptr<resources::ResourceBudgetManager>& next,std::size_t wanted){
        if(budget!=next){usage=std::make_shared<ErasePathUsage>();budget=next;capacity=std::max(drawingCapacity,wanted);}
        else capacity=drawingCapacity?std::max({capacity,drawingCapacity,wanted}):wanted;
    }
    NavigationHistories::iterator navigationReaper=navigationHistories.end();
    std::shared_ptr<NavigationMaskUsage> navigationUsage=std::make_shared<NavigationMaskUsage>();
    std::size_t nextPrefixTarget=0;
    struct QueryResult {
        std::shared_ptr<const PreparedNavigationGeometry> body;
        semantic::EraseMaskGeometry query;
        std::shared_ptr<ExactHistoryProof> history;
        semantic::Transform2D transform{};
        std::uint32_t version=0;
        Hit result=Hit::kInvalid;
        resources::ResourceLease metadata;
        std::shared_ptr<ErasePathUsage> usage;
        std::size_t bytes=0;
        ~QueryResult(){if(usage){usage->bytes-=bytes;
#if defined(AXIOM_UR2D_TESTS) || defined(AXIOM_MASK_PRIMITIVE_OBSERVATION)
            usage->categories[4]-=bytes;
#endif
        }}
        QueryResult(std::shared_ptr<const PreparedNavigationGeometry> b,const semantic::EraseMaskGeometry& q,
            std::shared_ptr<ExactHistoryProof> h,semantic::Transform2D t,std::uint32_t v,Hit r,
            resources::ResourceLease lease,std::shared_ptr<ErasePathUsage> u,std::size_t n)
            :body(std::move(b)),query(q),history(std::move(h)),transform(t),version(v),result(r),metadata(std::move(lease)),usage(std::move(u)),bytes(n){usage->bytes+=bytes;
#if defined(AXIOM_UR2D_TESTS) || defined(AXIOM_MASK_PRIMITIVE_OBSERVATION)
            usage->categories[4]+=bytes;
#endif
        }
    };
    std::shared_ptr<QueryResult> lastQuery;
    std::list<std::shared_ptr<QueryResult>> cohortQueries;
    struct Refusal {
        std::weak_ptr<const std::vector<semantic::EraseMaskRecord>> owner;
        const void* pointee=nullptr;
        std::shared_ptr<const SourceRetention> source;
        std::shared_ptr<MaskHistorySourceCharge> localSource;
        resources::ResourceLease metadata;
        std::shared_ptr<ErasePathUsage> usage;
        std::size_t bytes=0,pathBytes=0;
        std::uint64_t used=0;
        ~Refusal(){if(usage){usage->bytes-=bytes;
#if defined(AXIOM_UR2D_TESTS) || defined(AXIOM_MASK_PRIMITIVE_OBSERVATION)
            usage->categories[6]-=bytes;
#endif
        }}
    };
    Work stats;std::shared_ptr<ErasePathUsage> usage=std::make_shared<ErasePathUsage>();
    std::shared_ptr<resources::ResourceBudgetManager> budget;
    ValidationPressure validationPressure;
    std::optional<std::uint64_t> reserve(resources::ResourceClass kind,std::size_t bytes,bool critical,std::size_t resident=std::numeric_limits<std::size_t>::max()){return reserveWithSourcePressure(budget,validationPressure,kind,bytes,critical,resident);}
    std::vector<std::shared_ptr<Entry>> entries;
    std::vector<std::shared_ptr<MaskHistoryPlan>> histories;
    std::vector<std::shared_ptr<ExactHistoryProof>> exactHistories;
    std::vector<std::shared_ptr<Refusal>> refusals;
    std::shared_ptr<SourceRetentionPool> sources=std::make_shared<SourceRetentionPool>();
    struct FinishedIndex {std::map<const Entry*,std::weak_ptr<Entry>> entries;};
    std::shared_ptr<FinishedIndex> finished=std::make_shared<FinishedIndex>();
    std::size_t capacity=0,residentUpperBound=8U*1024U*1024U;std::uint64_t tick=0,nextHistory=0;
    unsigned cohortDepth=0;
    static constexpr unsigned maxContourMisses = 256;
    unsigned contourMisses=0;
    // Retained CPU representations obey capacity. One synchronous construction
    // has a separate, fully precharged global staging lease; it is not another
    // resident cache or a pixel/GPU epoch allocation.
    bool constructing=false;
    std::function<void()> cohortPressure;
    bool cohortPressureAttempted=false;
    void observeState()const noexcept{
#if defined(AXIOM_UR2D_TESTS)
        HP_OBSERVE(HistoryPathEvent::kState,nullptr,nullptr,usage->bytes,capacity,budget?budget->used():0,size(),false,this,nullptr,usage->categories);
#endif
    }
    std::size_t size()const noexcept{return entries.size()+drawIdentities->liveRows+exactHistories.size()+refusals.size()+cohortQueries.size()+
        std::size_t(lastQuery&&std::find(cohortQueries.begin(),cohortQueries.end(),lastQuery)==cohortQueries.end())+queryPrefixes.size()+
        std::count_if(finished->entries.begin(),finished->entries.end(),[&](const auto& v){auto p=v.second.lock();return p&&p->usage==usage&&std::find(entries.begin(),entries.end(),p)==entries.end();});}
    std::size_t pathBytes()const noexcept{auto bytes=usage->bytes;for(const auto& r:refusals)bytes-=r->bytes;return bytes;}
    bool evict(bool drawPreparation=false, bool optionalCohortResult=false){
        observeState();
        if(cohortDepth&&!cohortPressureAttempted&&cohortPressure){
            HP_OBSERVE(HistoryPathEvent::kPressure,nullptr,nullptr,usage->bytes,capacity,0,size(),false,this);
            cohortPressureAttempted=true;cohortPressure();
        }
        // Draw flattening is optional to exact work. Active draw pins keep
        // their leases; only idle plans are reclaimed here.
        if(cohortDepth){
            auto draw=histories.end();for(auto it=histories.begin();it!=histories.end();++it)
                if(it->use_count()==1&&(draw==histories.end()||(*it)->used<(*draw)->used))draw=it;
            if(draw!=histories.end()){HP_OBSERVE(HistoryPathEvent::kEvict,draw->get(),nullptr,usage->bytes,2,(*draw)->bytes,size(),false,this,(*draw)->records.storage().get());histories.erase(draw);return true;}
        }
        // A one-query memo is optional and can pin paths/body/history. Drop it
        // first on actual quota pressure so existing work remains reclaimable.
        if(lastQuery&&!cohortDepth){HP_OBSERVE(HistoryPathEvent::kEvict,lastQuery.get(),nullptr,usage->bytes,4,lastQuery->bytes,size(),false,this);lastQuery.reset();return true;}
        if(!queryPrefixes.empty()){auto victim=std::min_element(queryPrefixes.begin(),queryPrefixes.end(),[](const auto&a,const auto&b){return a->used<b->used;});queryPrefixes.erase(victim);return true;}
        // Optional per-segment draw flattening must not displace completed
        // sequential PathOps histories. It can decline to the existing draw
        // path; the next exact Up cannot avoid compiling a lost history.
        // A sweep and its history paths can serve many different bodies.
        // A miss may not have visited those paths at all. Protect the path
        // cache from optional per-body results, even after such a miss.
        auto victim=entries.end();
        if(!drawPreparation && !optionalCohortResult)for(auto it=entries.begin();it!=entries.end();++it)
            if(it->use_count()==1&&(victim==entries.end()||(*it)->used<(*victim)->used))victim=it;
        auto plan=histories.end();for(auto it=histories.begin();it!=histories.end();++it)
            if(it->use_count()==1&&(plan==histories.end()||(*it)->used<(*plan)->used))plan=it;
        auto exact=exactHistories.end();for(auto it=exactHistories.begin();it!=exactHistories.end();++it)
            if(it->use_count()==1&&(exact==exactHistories.end()||(*it)->used<(*exact)->used))exact=it;
        if(exact!=exactHistories.end()&&(victim==entries.end()||(*exact)->used<(*victim)->used)&&
           (plan==histories.end()||(*exact)->used<(*plan)->used)){HP_OBSERVE(HistoryPathEvent::kEvict,exact->get(),nullptr,usage->bytes,3,(*exact)->bytes,size(),false,this,(*exact)->records.storage().get());exactHistories.erase(exact);return true;}
        auto refusal=std::min_element(refusals.begin(),refusals.end(),[](const auto& a,const auto& b){return a->used<b->used;});
        if(refusal!=refusals.end()&&(victim==entries.end()||(*refusal)->used<(*victim)->used)&&
           (plan==histories.end()||(*refusal)->used<(*plan)->used)){HP_OBSERVE(HistoryPathEvent::kEvict,refusal->get(),nullptr,usage->bytes,6,(*refusal)->bytes,size(),false,this);refusals.erase(refusal);return true;}
        if(plan!=histories.end()&&(victim==entries.end()||(*plan)->used<(*victim)->used)){HP_OBSERVE(HistoryPathEvent::kEvict,plan->get(),nullptr,usage->bytes,2,(*plan)->bytes,size(),false,this,(*plan)->records.storage().get());histories.erase(plan);return true;}
        if(victim!=entries.end()){HP_OBSERVE(HistoryPathEvent::kEvict,victim->get(),&(*victim)->geometry,usage->bytes,0,(*victim)->bytes,size(),false);entries.erase(victim);return true;}
        // Retire proven cohort results only after idle paths/proofs/draw plans;
        // their pins are the currently admitted work, not stale cache entries.
        if(!cohortQueries.empty()){
            auto it=std::find_if(cohortQueries.begin(),cohortQueries.end(),[&](const auto& q){return q!=lastQuery;});
            if(it!=cohortQueries.end()){HP_OBSERVE(HistoryPathEvent::kEvict,it->get(),nullptr,usage->bytes,4,(*it)->bytes,size(),false,this);cohortQueries.erase(it);return true;}
        }
        return false;
    }
    std::shared_ptr<MaskHistorySourceCharge> sourceCharge(const std::shared_ptr<const SourceRetention>& source,bool drawPreparation=false){
        // Weak discoverability belongs to the same local accounting lifetime,
        // including externally held plans surviving clear(). It owns no source.
        if(const auto it=usage->sources.find(source.get());it!=usage->sources.end())
            if(auto known=it->second.lock();known&&known->source==source)return known;
        const auto sourceCapacity=drawPreparation?(drawingCapacity?drawingCapacity:std::min<std::size_t>(capacity,8U*1024U*1024U)):capacity;
        constexpr auto metadata=sizeof(MaskHistorySourceCharge)+256;
        if(!source||source->bytes>sourceCapacity||source->indexBytes>sourceCapacity-source->bytes||
           metadata>sourceCapacity-source->bytes-source->indexBytes)return {};
        const auto weight=source->bytes+source->indexBytes+metadata;
        std::optional<std::uint64_t> token;
        for(;;){
            if(usage->bytes<=sourceCapacity-weight)token=reserve(resources::ResourceClass::kRecorded,metadata,true);
            if(token)break;if(!evict(drawPreparation))return {};
        }
        resources::ResourceLease reservation(budget,*token);
        auto charge=std::make_shared<MaskHistorySourceCharge>();charge->source=source;charge->metadata=std::move(reservation);
        charge->usage=usage;charge->bytes=weight;usage->bytes+=weight;usage->sources.insert_or_assign(source.get(),charge);
#if defined(AXIOM_UR2D_TESTS) || defined(AXIOM_MASK_PRIMITIVE_OBSERVATION)
        usage->categories[0]+=weight;
#endif
        HP_OBSERVE(HistoryPathEvent::kSourceAdmit,charge.get(),nullptr,usage->bytes,weight,source->bytes,size(),false,this,source->storage.get());return charge;
    }
};
EraseMaskPathCache::EraseMaskPathCache():impl_(std::make_unique<Impl>()){}
EraseMaskPathCache::~EraseMaskPathCache()=default;
bool EraseMaskPathCache::readyMatches(const std::shared_ptr<const Entry>& e,const semantic::EraseMaskGeometry& g)noexcept{return e&&e->geometry==g;}
const SkPath& EraseMaskPathCache::readyPath(const std::shared_ptr<const Entry>& e)noexcept{return e->path;}
void EraseMaskPathCache::setDrawingResidency(std::size_t value)noexcept{impl_->drawingCapacity=value;impl_->residentUpperBound=std::max(impl_->residentUpperBound,value);}
void EraseMaskPathCache::setResidentUpperBound(std::size_t value)noexcept{
 impl_->residentUpperBound=std::max<std::size_t>(1,value);
}
std::shared_ptr<const EraseMaskPathCache::Entry> EraseMaskPathCache::lookup(const semantic::EraseMaskGeometry& geometry)noexcept{
 for(auto& entry:impl_->entries)if(entry->geometry==geometry){entry->used=++impl_->tick;++impl_->stats.hits;++impl_->stats.history.finishedHits;return entry;}
 // An explicit same-budget clear may release discoverability while an active
 // intent/handoff still owns the charged entry. Recover it by full value.
 for(const auto& [id,weak]:impl_->finished->entries){(void)id;if(auto entry=weak.lock();entry&&entry->usage==impl_->usage&&entry->geometry==geometry){entry->used=++impl_->tick;++impl_->stats.hits;++impl_->stats.history.finishedHits;return entry;}}
 return {};
}
std::shared_ptr<const EraseMaskPathCache::Entry> EraseMaskPathCache::publishFinished(
 const semantic::EraseMaskGeometry& geometry,const SkPath& path,
 std::shared_ptr<resources::ResourceBudgetManager> budget,std::size_t capacity){
 auto& state=*impl_;capacity=std::min(capacity,state.residentUpperBound);
 if(state.budget!=budget||(!state.drawingCapacity&&state.capacity!=capacity))clear();state.bindCapacity(budget,capacity);
 if(auto ready=lookup(geometry))return ready;
 if(!state.budget||!path.isFinite())return {};
 const auto raw=std::visit([](const auto& g)->std::size_t{if constexpr(requires{g.segments;})return g.segments.size()*sizeof(semantic::EraseCubicSegment);else return g.path.commands.size()*sizeof(semantic::PathCommand);},geometry);
 const auto bytes=sizeof(Entry)+raw+256+path.approximateBytesUsed();
 if(bytes>state.capacity)return {};
 while(state.size()>=512||state.usage->bytes>state.capacity-bytes)if(!state.evict())return {};
 auto token=state.reserve(resources::ResourceClass::kRecorded,bytes,true);if(!token)return {};
 resources::ResourceLease admission(state.budget,*token);
 auto entry=std::make_shared<Entry>();entry->geometry=geometry;entry->path=path;
 const auto actualRaw=std::visit([](const auto& g)->std::size_t{if constexpr(requires{g.segments;})return g.segments.capacity()*sizeof(semantic::EraseCubicSegment);else return g.path.commands.capacity()*sizeof(semantic::PathCommand);},entry->geometry);
 if(actualRaw>raw)return {}; // Never publish an uncharged allocator capacity.
 entry->lease=std::move(admission);entry->usage=state.usage;entry->bytes=bytes;entry->used=++state.tick;
 state.usage->bytes+=bytes;
#if defined(AXIOM_UR2D_TESTS) || defined(AXIOM_MASK_PRIMITIVE_OBSERVATION)
 state.usage->categories[5]+=bytes;
#endif
 const auto weakIndex=std::weak_ptr<Impl::FinishedIndex>(state.finished);const auto id=entry.get();
 entry->retireIndex=[weakIndex,id]{if(auto index=weakIndex.lock())index->entries.erase(id);};
 state.finished->entries.insert_or_assign(id,entry);
 state.entries.push_back(entry);++state.stats.builds;++state.stats.history.finishedImports;return entry;
}
void EraseMaskPathCache::clear()noexcept{MPS_ADD(Clear);impl_->drawIdentities->plans.clear();impl_->navigationHistories.clear();impl_->navigationReaper=impl_->navigationHistories.end();impl_->queryPrefixes.clear();impl_->nextPrefixTarget=0;impl_->lastQuery.reset();impl_->cohortQueries.clear();std::vector<std::shared_ptr<Impl::Refusal>>{}.swap(impl_->refusals);std::vector<std::shared_ptr<MaskHistoryPlan>>{}.swap(impl_->histories);std::vector<std::shared_ptr<ExactHistoryProof>>{}.swap(impl_->exactHistories);std::vector<std::shared_ptr<Entry>>{}.swap(impl_->entries);}
void EraseMaskPathCache::beginCohort(std::function<void()> pressure)noexcept{
    if(!impl_->cohortDepth){impl_->cohortPressure=std::move(pressure);impl_->cohortPressureAttempted=false;impl_->contourMisses=0;}
    ++impl_->cohortDepth;
}
void EraseMaskPathCache::endCohort()noexcept{if(impl_->cohortDepth&&!--impl_->cohortDepth){impl_->cohortQueries.clear();impl_->cohortPressure={};impl_->cohortPressureAttempted=false;}}
void EraseMaskPathCache::setRetentionPool(std::shared_ptr<SourceRetentionPool> pool){if(pool&&pool!=impl_->sources){clear();impl_->sources=std::move(pool);}}
void EraseMaskPathCache::setValidationPressure(ValidationPressure pressure){impl_->validationPressure=std::move(pressure);}
EraseMaskPathCache::Work EraseMaskPathCache::work()const noexcept{auto v=impl_->stats;v.bytes=impl_->usage->bytes;v.history.retainedBytes=v.bytes;return v;}
namespace {
// A partial path owns only the segments actually folded into it. Unprocessed
// tail samples are never stamped as a completed prefix, even at equal length.
bool queryPrefixMatches(const semantic::SweptCircleMask& prefix,
                        const semantic::SweptCircleMask& input,std::size_t* compared=nullptr){
    if(prefix.segments.size()>input.segments.size())return false;
    return std::equal(prefix.segments.begin(),prefix.segments.end(),input.segments.begin(),
        [&](const auto&a,const auto&b){if(compared)++*compared;return a==b;});
}
bool finiteQuery(const semantic::SweptCircleMask& sweep,std::size_t* compared=nullptr){
    return std::all_of(sweep.segments.begin(),sweep.segments.end(),[&](const auto&p){
        if(compared)++*compared;
        return std::isfinite(p.p0.position.x)&&std::isfinite(p.p0.position.y)&&
            std::isfinite(p.p1.position.x)&&std::isfinite(p.p1.position.y)&&
            std::isfinite(p.control1.x)&&std::isfinite(p.control1.y)&&
            std::isfinite(p.control2.x)&&std::isfinite(p.control2.y)&&
            std::isfinite(p.p0.radius)&&std::isfinite(p.p1.radius);});
}
bool optionalQueryTime(const PreparationAllowance& allowance){
    // The caller may have published a frame without consuming a coverage
    // step. elapsed owner time is still real and cannot buy a free PathOp.
    return allowance.steps<allowance.limits.maxCoverageSteps&&allowance.limits.maxMicroseconds&&
        std::chrono::steady_clock::now()-allowance.start<std::chrono::microseconds(allowance.limits.maxMicroseconds);
}
}
void EraseMaskPathCache::discardQueryPrefixes()noexcept{impl_->queryPrefixes.clear();impl_->nextPrefixTarget=0;}
void EraseMaskPathCache::prepareQueryPrefix(const semantic::EraseMaskGeometry& geometry,
    std::shared_ptr<resources::ResourceBudgetManager> budget,std::size_t capacity,std::size_t maxSegments)noexcept {
    RenderPreparationBudget slice;slice.maxCoverageSteps=maxSegments;
    PreparationAllowance allowance(slice);
    advanceQueryPrefix(geometry,std::move(budget),capacity,maxSegments,&allowance);
}
void EraseMaskPathCache::advanceQueryPrefix(const semantic::EraseMaskGeometry& geometry,
    std::shared_ptr<resources::ResourceBudgetManager> budget,std::size_t capacity,std::size_t maxSegments,
    PreparationAllowance* allowance)noexcept {
    G5_SCOPE(g5Prefix,foundation::internal::g5::Tag::wa_prefix,foundation::internal::g5::Purpose::none);
    const auto began=std::chrono::steady_clock::now();
    std::uint64_t completedNow=0,resumed=0,denied=0,maxUnion=0;std::size_t compared=0,available=0;
    struct Observation {
        std::chrono::steady_clock::time_point began;
        std::uint64_t &completed,&resumed,&denied,&maximum;
        std::size_t &compared,&available;
        Impl& state;PreparationAllowance* allowance;
        ~Observation(){
            [[maybe_unused]]const auto elapsed=std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-began).count());
            LQP_OBSERVE(completed,compared,resumed,denied,available,state.usage->bytes,allowance?allowance->steps:0,elapsed,maximum,!allowance);
            G5_OBSERVE(foundation::internal::g5::Kind::Counter,foundation::internal::g5::Tag::wa_prefix,false,2,completed,compared,resumed,denied,available,state.usage->bytes,allowance?allowance->steps:0,elapsed,maximum,!allowance);
        }
    } observation{began,completedNow,resumed,denied,maxUnion,compared,available,*impl_,allowance};
    try{
        auto& state=*impl_;capacity=std::min(capacity,impl_->residentUpperBound);
        if(state.budget!=budget||(!state.drawingCapacity&&state.capacity!=capacity))clear();state.bindCapacity(budget,capacity);
        const auto* input=std::get_if<semantic::SweptCircleMask>(&geometry);
        if(!input||!state.budget||!maxSegments||state.constructing||
           (allowance&&!optionalQueryTime(*allowance))||!finiteQuery(*input,&compared))return;
        available=input->segments.size();std::shared_ptr<Entry> old;
        for(const auto& value:state.queryPrefixes){
            const auto* prefix=std::get_if<semantic::SweptCircleMask>(&value->geometry);
            if(prefix&&queryPrefixMatches(*prefix,*input,&compared)&&(!old||prefix->segments.size()>std::get<semantic::SweptCircleMask>(old->geometry).segments.size()))old=value;
        }
        const auto first=old?std::get<semantic::SweptCircleMask>(old->geometry).segments.size():0U;
        resumed=first;if(first==input->segments.size()){if(old)old->used=++state.tick;return;}
        if(allowance&&!optionalQueryTime(*allowance))return;
        const auto end=std::min(input->segments.size(),first+maxSegments);
        const auto raw=end*sizeof(semantic::EraseCubicSegment);
        const auto base=sizeof(Entry)+raw+65536U;
        const auto temporary=old?2*old->path.approximateBytesUsed():0U;
        const auto constructionCapacity=std::min<std::size_t>(capacity,8U*1024U*1024U);
        if(base>constructionCapacity||temporary>constructionCapacity-base||end>(constructionCapacity-base-temporary)/4096U)return;
        const auto estimate=base+end*4096U+temporary;
        // Entire original conservative estimate is globally precharged while
        // the old immutable prefix/COW path remains resident and charged.
        auto token=state.budget->reserve(resources::ResourceClass::kRecorded,estimate,true,0);
        if(!token){denied=1;return;}
        resources::ResourceLease staging(state.budget,*token);state.constructing=true;
        struct Active {bool& v;~Active(){v=false;}} active{state.constructing};
        SkPath path=old?old->path:SkPath{};std::size_t done=first;
        for(;done<end;++done){
            if(allowance&&!optionalQueryTime(*allowance))break;
            const auto& p=input->segments[done];const auto unionStart=std::chrono::steady_clock::now();
            ++state.stats.history.queryUnionOps;
            if(!cpuExactUnionSegment(path,p)||!path.isFinite())return;
            ++completedNow;if(allowance)++allowance->steps;
            maxUnion=std::max(maxUnion,std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-unionStart).count()));
        }
        if(done==first||!path.isFinite())return;
        auto value=std::make_shared<Entry>();semantic::SweptCircleMask prefix;
        prefix.segments.assign(input->segments.begin(),input->segments.begin()+done);
        value->geometry=std::move(prefix);value->path=std::move(path);
        const auto bytes=sizeof(Entry)+std::get<semantic::SweptCircleMask>(value->geometry).segments.capacity()*sizeof(semantic::EraseCubicSegment)+256+value->path.approximateBytesUsed();
        if(bytes>estimate||bytes>capacity)return;
        // Optional prefix preparation never evicts a historical compiled path.
        // Inactive optional views/other prefixes can yield under existing quota.
        while(state.size()>=512||state.usage->bytes>capacity-bytes)if(!state.evict(true))return;
        auto resident=state.budget->reserve(resources::ResourceClass::kRecorded,bytes,true);
        if(!resident){denied=1;return;}
        value->lease=resources::ResourceLease(state.budget,*resident);value->usage=state.usage;value->bytes=bytes;value->used=++state.tick;state.usage->bytes+=bytes;
#if defined(AXIOM_UR2D_TESTS) || defined(AXIOM_MASK_PRIMITIVE_OBSERVATION)
        state.usage->categories[5]+=bytes;
#endif
        const auto found=std::find(state.queryPrefixes.begin(),state.queryPrefixes.end(),old);
        if(found!=state.queryPrefixes.end())*found=value;else state.queryPrefixes.push_back(value);
        old.reset();staging.reset();
        if(!allowance){
            ++state.stats.history.queryPathBuilds;
            state.stats.history.queryPathNanoseconds+=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-began).count();
        }
    }catch(const std::bad_alloc&){denied=1;}
}
void EraseMaskPathCache::prepareQueryPrefixes(std::span<const ReferenceTraversalEntry> entries,
    std::shared_ptr<resources::ResourceBudgetManager> budget,std::size_t capacity,PreparationAllowance& allowance)noexcept{
    if(!optionalQueryTime(allowance))return;
    const auto began=std::chrono::steady_clock::now();std::size_t compared=0,uniqueCount=0;
    struct OwnerObservation {
        std::chrono::steady_clock::time_point began;PreparationAllowance& allowance;
        std::size_t &compared,&count;Impl& state;
        ~OwnerObservation(){
            [[maybe_unused]]const auto elapsed=std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-began).count());
            [[maybe_unused]]const auto inclusive=std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-allowance.start).count());
            LQP_OBSERVE(0,compared,0,0,count,state.usage->bytes,allowance.steps,inclusive,0,false,true);
            G5_OBSERVE(foundation::internal::g5::Kind::Counter,foundation::internal::g5::Tag::wa_prefix,false,3,count,compared,allowance.steps,elapsed,inclusive,allowance.limits.maxMicroseconds,allowance.limits.maxCoverageSteps);
        }
    } observation{began,allowance,compared,uniqueCount,*impl_};
    try{
        const auto bytes=entries.size()*sizeof(const ReferenceTraversalEntry*)+256U;
        auto token=budget->reserve(resources::ResourceClass::kRecorded,bytes,true,0);if(!token)return;
        resources::ResourceLease scratch(budget,*token);std::vector<const ReferenceTraversalEntry*> unique;unique.reserve(entries.size());
        for(const auto& entry:entries){
            if(!optionalQueryTime(allowance))return;
            if(!entry.presentationEraseActive||entry.presentationEraseMasks.empty())continue;
            const auto& geometry=entry.presentationEraseMasks.back().geometry;if(!std::holds_alternative<semantic::SweptCircleMask>(geometry))continue;
            // Transform is only a candidate filter. Complete local geometry is
            // still compared before an alias can share a preparation job.
            const auto known=std::find_if(unique.begin(),unique.end(),[&](const auto* other){
                if(other->record.transform!=entry.record.transform)return false;
                const auto* a=std::get_if<semantic::SweptCircleMask>(&other->presentationEraseMasks.back().geometry);
                const auto& b=std::get<semantic::SweptCircleMask>(geometry);
                return a&&a->segments.size()==b.segments.size()&&queryPrefixMatches(*a,b,&compared);
            });
            if(known==unique.end())unique.push_back(&entry);
        }
        uniqueCount=unique.size();
        if(unique.empty())return;
        std::size_t visited=0;
        while(optionalQueryTime(allowance)&&visited<unique.size()){
            const auto index=impl_->nextPrefixTarget++%unique.size();const auto* entry=unique[index];
            advanceQueryPrefix(entry->presentationEraseMasks.back().geometry,budget,capacity,32,&allowance);++visited;
        }
    }catch(const std::bad_alloc&){}
}
std::shared_ptr<const EraseMaskPathCache::Entry> EraseMaskPathCache::get(const semantic::EraseMaskGeometry& geometry,bool historical){
    G5_SCOPE(g5PathLookup,foundation::internal::g5::Tag::wa_path_lookup,foundation::internal::g5::Purpose::none);
    auto& state=*impl_;const auto denied=[&]()->std::shared_ptr<const Entry>{++state.stats.denied;return {};};
    if(auto finished=lookup(geometry))return finished;
    for(auto& entry:state.entries)if((++state.stats.pathValueComparisons,state.stats.pathPrimitiveComparisons+=std::visit([](const auto& g)->std::size_t{if constexpr(requires{g.segments;})return g.segments.size();else return g.path.commands.size();},geometry),entry->geometry==geometry)){entry->used=++state.tick;++state.stats.hits;return entry;}
    if(!historical){
        const auto* sweep=std::get_if<semantic::SweptCircleMask>(&geometry);
        if(sweep&&finiteQuery(*sweep)){
            std::shared_ptr<Entry> prefix;
            for(const auto& value:state.queryPrefixes){const auto* old=std::get_if<semantic::SweptCircleMask>(&value->geometry);
                if(old&&queryPrefixMatches(*old,*sweep)&&(!prefix||old->segments.size()>std::get<semantic::SweptCircleMask>(prefix->geometry).segments.size()))prefix=value;}
            if(prefix){
                const auto first=std::get<semantic::SweptCircleMask>(prefix->geometry).segments.size();
                if(first<sweep->segments.size())advanceQueryPrefix(geometry,state.budget,state.capacity,sweep->segments.size()-first,nullptr);
                for(auto it=state.queryPrefixes.begin();it!=state.queryPrefixes.end();++it)if((*it)->geometry==geometry){
                    auto ready=*it;state.queryPrefixes.erase(it);state.entries.push_back(ready);++state.stats.builds;return ready;}
            }
        }
    }
    const auto units=std::visit([](const auto& g){if constexpr(requires{g.segments;})return g.segments.size();else return g.path.commands.size();},geometry);
    const auto raw=std::visit([](const auto& g){if constexpr(requires{g.segments;})return g.segments.size()*sizeof(semantic::EraseCubicSegment);else return g.path.commands.size()*sizeof(semantic::PathCommand);},geometry);
    const auto base=sizeof(Entry)+raw+65536;
    const auto constructionCapacity=std::min<std::size_t>(state.capacity,8U*1024U*1024U);
    if(!state.budget||base>constructionCapacity||units>(constructionCapacity-base)/4096)return denied();
    const auto estimate=base+units*4096;
    HP_OBSERVE(HistoryPathEvent::kRequest,nullptr,&geometry,state.usage->bytes,estimate,0,state.size(),historical);
    if(state.constructing)return denied();
    std::optional<std::uint64_t> token;
    for(;;){
        // A large prospective PathOps working set must not evict completed
        // paths merely to leave the same amount free in the resident cache.
        // Keep the original per-construction bound/estimate, and charge every
        // byte to the existing shared hard budget before doing any work.
        token=state.reserve(resources::ResourceClass::kRecorded,estimate,true,0);
        if(token)break;if(!state.evict())return denied();
    }
    resources::ResourceLease lease(state.budget,*token);
    state.constructing=true;
    struct Construction {
        bool& active;~Construction(){active=false;}
    } construction{state.constructing};
    HP_OBSERVE(HistoryPathEvent::kConstruction,nullptr,&geometry,state.usage->bytes,estimate,state.budget->used(),state.size(),historical);
#if defined(AXIOM_G5_UR0_DIAGNOSTICS) || defined(AXIOM_UR2D_TESTS)
    const auto started=std::chrono::steady_clock::now();
#endif
    auto& unions=historical?state.stats.history.historyUnionOps:state.stats.history.queryUnionOps;
    auto path=erasePath(geometry,&unions);
#if defined(AXIOM_G5_UR0_DIAGNOSTICS) || defined(AXIOM_UR2D_TESTS)
    (historical?state.stats.history.historyPathNanoseconds:state.stats.history.queryPathNanoseconds)+=
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-started).count();
#endif
    ++(historical?state.stats.history.historyPathBuilds:state.stats.history.queryPathBuilds);
    if(!path||!path->isFinite())return denied();
    HP_OBSERVE(HistoryPathEvent::kBuild,nullptr,&geometry,state.usage->bytes,estimate,path->approximateBytesUsed(),state.size(),historical);
    auto candidate=std::make_shared<Entry>();candidate->geometry=geometry;candidate->path=*path;
    const auto bytes=sizeof(Entry)+raw+256+path->approximateBytesUsed();
    if(bytes>estimate||bytes>state.capacity)return denied();
    while(state.size()>=512||state.usage->bytes>state.capacity-bytes)
        if(!state.evict())return denied();
    std::optional<std::uint64_t> resident;
    for(;;){
        // Both leases overlap until all construction aliases are gone. A
        // conservative double charge is preferable to prematurely shrinking
        // staging or treating a retained CPU path as GPU scratch.
        resident=state.reserve(resources::ResourceClass::kRecorded,bytes,true);
        if(resident)break;if(!state.evict())return denied();
    }
    HP_OBSERVE(HistoryPathEvent::kTransfer,nullptr,&geometry,state.usage->bytes,estimate,state.budget->used(),state.size(),historical);
    // PathOps temporaries have returned; drop the remaining local COW alias
    // before releasing its construction lease. The complete geometry/path is
    // covered throughout, first by staging and then by its resident lease.
    path.reset();
    candidate->lease=resources::ResourceLease(state.budget,*resident);
    lease.reset();
    candidate->bytes=bytes;candidate->usage=state.usage;candidate->used=++state.tick;
    state.usage->bytes+=bytes;
#if defined(AXIOM_UR2D_TESTS) || defined(AXIOM_MASK_PRIMITIVE_OBSERVATION)
    state.usage->categories[5]+=bytes;
#endif
    state.entries.push_back(candidate);++state.stats.builds;HP_OBSERVE(HistoryPathEvent::kAdmit,candidate.get(),&geometry,state.usage->bytes,estimate,bytes,state.size(),historical);state.observeState();return candidate;
}
namespace {
bool equalMask(const semantic::EraseMaskRecord& a,const semantic::EraseMaskRecord& b,MaskHistoryWork& work){
    G5_SCOPE(g5Value,foundation::internal::g5::Tag::wa_history_value,foundation::internal::g5::Purpose::none);
    // This proves derived geometry only. Each plan retains its own complete
    // canonical records/source lease; mask IDs never alias canonical payloads.
    ++work.valueRecords;if(a.geometry.index()!=b.geometry.index())return false;
    return std::visit([&](const auto& x){
        using T=std::decay_t<decltype(x)>;const auto& y=std::get<T>(b.geometry);
        if constexpr(requires{x.segments;}) {
            return x.segments.size()==y.segments.size()&&std::equal(x.segments.begin(),x.segments.end(),y.segments.begin(),
                [&](const auto& p,const auto& q){++work.valuePrimitives;return p==q;});
        }else return x.path.fill_rule==y.path.fill_rule&&x.path.commands.size()==y.path.commands.size()&&
            std::equal(x.path.commands.begin(),x.path.commands.end(),y.path.commands.begin(),
                [&](const auto& p,const auto& q){++work.valuePrimitives;return p==q;});
    },a.geometry);
}
}
std::shared_ptr<MaskHistoryPlan> EraseMaskPathCache::history(
    const scene::SharedVector<semantic::EraseMaskRecord>& records,
    std::shared_ptr<resources::ResourceBudgetManager> budget,std::size_t capacity,
    const std::shared_ptr<MaskHistoryPlan>& previous,MaskHistoryAdmission* admission){
    G5_SCOPE(g5HistoryLookup,foundation::internal::g5::Tag::wa_history_lookup,foundation::internal::g5::Purpose::none);
    auto& state=*impl_;capacity=std::min(capacity,impl_->residentUpperBound);
    if(state.budget!=budget||(!state.drawingCapacity&&state.capacity!=capacity))clear();state.bindCapacity(budget,capacity);
    const auto drawCapacity=state.drawingCapacity?std::min(state.drawingCapacity,capacity):std::min<std::size_t>(capacity,8U*1024U*1024U);
    const auto singleCapacity=std::min(drawCapacity,MaskResidencyPolicy::singlePlan);
    auto status=MaskHistoryAdmission::kNotAdmitted;
    bool refusalHit=false,structural=false;
    const auto storage=records.storage();
    const auto result=[&]()->std::shared_ptr<MaskHistoryPlan>{
    if(records.empty())return {};
    for(auto& plan:state.histories){const auto known=std::as_const(plan->records).storage();
        if(known.get()==storage.get()&&!known.owner_before(storage)&&!storage.owner_before(known)){
            ++state.stats.history.identityHits;plan->used=++state.tick;return plan;
        }
    }
    const auto denied=[&]()->std::shared_ptr<MaskHistoryPlan>{++state.stats.history.denied;return {};};
    if(!state.budget||!state.capacity)return denied();
    const auto liveBytes=state.pathBytes();
    std::erase_if(state.refusals,[&](const auto& r){return r->owner.expired()||r->pathBytes!=liveBytes;});
    for(auto& r:state.refusals)if(r->pointee==storage.get()&&!r->owner.owner_before(storage)&&!storage.owner_before(r->owner)){
        r->used=++state.tick;refusalHit=true;++state.stats.refusalHits;return denied();
    }
    // Optional residency has a structural lower bound, independent of GPU
    // completion. Reject it before constructing a doomed primitive prefix.
    // This is not a mask/document limit: the original GPU draw remains valid.
    std::size_t count=0;for(const auto& mask:records){const auto n=std::visit([](const auto& g)->std::size_t{
        if constexpr(requires{g.segments;})return g.segments.size();else return 1;},mask.geometry);
        if(n>singleCapacity/sizeof(std::shared_ptr<const PreparedMaskPrimitive>)-count){structural=true;return denied();}count+=n;
    }
    std::size_t minimum=0;
    const auto charge=[&](std::size_t n,std::size_t bytes){if(bytes&&n>(singleCapacity-minimum)/bytes)return false;minimum+=n*bytes;return true;};
    if(!charge(1,sizeof(MaskHistoryPlan)+256)||!charge(count,sizeof(std::shared_ptr<const PreparedMaskPrimitive>))||
       !charge(records.size(),sizeof(std::size_t)+sizeof(std::shared_ptr<const void>))||
       !charge(1,sourceMaskBytes(*storage))||!charge(count,sizeof(PreparedMaskPrimitive)+128)){
        structural=true;return denied();
    }
    std::shared_ptr<MaskHistoryPlan> prefix;std::size_t common=0;
    const auto compare=[&](const std::shared_ptr<MaskHistoryPlan>& plan){
        if(!plan||plan->usage!=state.usage)return;std::size_t n=0;const auto& old=std::as_const(plan->records);
        while(n<std::min(old.size(),records.size())&&equalMask(old[n],records[n],state.stats.history))++n;
        if(n>common){prefix=plan;common=n;}
    };
    if(previous)compare(previous);
    else for(const auto& plan:state.histories){
        // A sweep often adds the same geometry to many independent strokes.
        // Only a strictly longer prefix can replace the first match. Keep
        // the new record identities and their own source charge below.
        if(plan->records.size()>common)compare(plan);
        if(common==records.size())break;
    }
    const auto metadata=sizeof(MaskHistoryPlan)+512+sizeof(NavigationMaskIdentity)+count*sizeof(std::shared_ptr<const PreparedMaskPrimitive>)+
        records.size()*(sizeof(std::size_t)+sizeof(std::shared_ptr<const void>));
    const auto quotaDenials=state.sources->statistics().quotaDenials;
    auto retention=state.sources->getMasks(records,state.budget,true);if(!retention){
        if(state.sources->statistics().quotaDenials!=quotaDenials)status=MaskHistoryAdmission::kResourcePending;
        return denied();
    }
    auto sourceCharge=state.sourceCharge(retention,true);if(!sourceCharge)return denied();
    const auto accounted=metadata;
    const auto reserve=[&](std::size_t bytes,std::size_t weight,bool admitted=false)->std::optional<std::uint64_t>{
        if(weight>drawCapacity)return {};
        for(;;){
            const bool room=(admitted?state.size()<=512:state.size()<512)&&state.usage->bytes<=drawCapacity-weight;
            if(room)
                if(auto token=state.reserve(resources::ResourceClass::kRecorded,bytes,true))return token;
            if(!state.evict(true)){status=room?MaskHistoryAdmission::kResourcePending:MaskHistoryAdmission::kNotAdmitted;return {};}
        }
    };
    auto token=reserve(metadata,accounted);if(!token)return denied();resources::ResourceLease lease(state.budget,*token);
    auto result=std::make_shared<MaskHistoryPlan>();result->records=records;result->metadata=std::move(lease);
    result->source=std::move(retention);result->localSource=std::move(sourceCharge);result->usage=state.usage;result->bytes=accounted;state.usage->bytes+=accounted;
    // A clear removes discovery, not the cardinality of externally pinned
    // plans. Metadata and its one row retire together at the final release.
    const auto weakIndex=std::weak_ptr<Impl::DrawIdentities>(state.drawIdentities);
    NavigationMaskIdentity identity{{storage,sourceTypeTag<std::vector<semantic::EraseMaskRecord>>(),0},state.budget};
    ++state.drawIdentities->liveRows;
    result->retireIdentity=[weakIndex,identity]{if(auto index=weakIndex.lock()){--index->liveRows;auto it=index->plans.find(identity);if(it!=index->plans.end()&&it->second.expired())index->plans.erase(it);}};
#if defined(AXIOM_UR2D_TESTS) || defined(AXIOM_MASK_PRIMITIVE_OBSERVATION)
    state.usage->categories[2]+=accounted;
#endif
    result->identity=++state.nextHistory;result->used=++state.tick;
    result->primitives.reserve(count);result->primitiveEnds.reserve(records.size());result->exactPaths.resize(records.size());
    std::size_t planWeight=accounted+result->localSource->bytes;
#if !defined(AXIOM_MPS_NO_SHARE)
    std::shared_ptr<NavigationMaskPlan> navigation;
    NavigationMaskIdentity navIdentity{{storage,sourceTypeTag<std::vector<semantic::EraseMaskRecord>>(),0},state.budget};
    if(auto it=state.navigationHistories.find(navIdentity);it!=state.navigationHistories.end()&&it->second->ready)navigation=it->second;
#endif
    [[maybe_unused]]std::size_t prepareRecord=common,preparePrimitive=0;
    if(prefix){
        const auto end=prefix->primitiveEnds[common-1];result->prefixIdentity=prefix->identity;result->prefixPrimitives=end;
        result->primitives.insert(result->primitives.end(),prefix->primitives.begin(),prefix->primitives.begin()+end);
        result->primitiveEnds.insert(result->primitiveEnds.end(),prefix->primitiveEnds.begin(),prefix->primitiveEnds.begin()+common);
        std::copy_n(prefix->exactPaths.begin(),common,result->exactPaths.begin());
        state.stats.history.prefixReuses+=common;state.stats.history.copiedBytes+=end*sizeof(result->primitives.front())+
            common*(sizeof(std::size_t)+sizeof(std::shared_ptr<const void>));
        for(const auto& primitive:result->primitives){if(primitive->bytes>singleCapacity-std::min(planWeight,singleCapacity))return denied();planWeight+=primitive->bytes;}
    }else ++state.stats.history.resets;
    const auto prepare=[&](const auto& value)->bool{
#if !defined(AXIOM_MPS_NO_SHARE)
        if(navigation){auto known=navigation->paths.find({prepareRecord,preparePrimitive});if(known!=navigation->paths.end()){
            const auto& primitive=known->second.primitive;
            if(primitive->bytes>singleCapacity-std::min(planWeight,singleCapacity))return false;
            result->primitives.push_back(primitive);planWeight+=primitive->bytes;
            MPS_ADD(Eligible);MPS_ADD(Reused);++preparePrimitive;return true;
        }}
#endif
        ++preparePrimitive;
        const auto units=[&]()->std::size_t{if constexpr(requires{value.path;})return value.path.commands.size();else return 4;}();
        if(units>(singleCapacity-std::min(singleCapacity,sizeof(PreparedMaskPrimitive)+65536U))/256U)return false;
        const auto estimate=sizeof(PreparedMaskPrimitive)+65536U+units*256U;
        if(planWeight>singleCapacity||estimate>singleCapacity-planWeight)return false;
        auto t=reserve(estimate,estimate,true);if(!t)return false;resources::ResourceLease reservation(state.budget,*t);
        auto primitive=makePreparedMaskPrimitive();
        if constexpr(requires{value.p0;}){
            primitive->swept=true;primitive->width=float(2*std::max(value.p0.radius,value.p1.radius));
            SkPathBuilder path;path.moveTo(float(value.p0.position.x),float(value.p0.position.y));
            path.cubicTo(float(value.control1.x),float(value.control1.y),float(value.control2.x),float(value.control2.y),float(value.p1.position.x),float(value.p1.position.y));
            primitive->path=path.detach();
            primitive->bounds=SkRect::MakeLTRB(float(std::min({value.p0.position.x,value.p1.position.x,value.control1.x,value.control2.x})),float(std::min({value.p0.position.y,value.p1.position.y,value.control1.y,value.control2.y})),float(std::max({value.p0.position.x,value.p1.position.x,value.control1.x,value.control2.x})),float(std::max({value.p0.position.y,value.p1.position.y,value.control1.y,value.control2.y})));
            primitive->bounds.outset(float(std::max(value.p0.radius,value.p1.radius)),float(std::max(value.p0.radius,value.p1.radius)));
        }else {primitive->path=semanticPath(value.path);primitive->bounds=primitive->path.getBounds();}
        const auto bytes=sizeof(PreparedMaskPrimitive)+128+primitive->path.approximateBytesUsed();
        if(bytes>estimate||!reservation.shrink(bytes))return false;
        primitive->lease=std::move(reservation);primitive->usage=state.usage;primitive->bytes=bytes;planWeight+=bytes;state.usage->bytes+=bytes;
#if defined(AXIOM_UR2D_TESTS) || defined(AXIOM_MASK_PRIMITIVE_OBSERVATION)
        state.usage->categories[1]+=bytes;
#endif
        result->primitives.push_back(std::move(primitive));++state.stats.history.primitiveBuilds;++state.stats.history.flattenedPrimitives;return true;
    };
    for(std::size_t i=common;i<records.size();++i){
        bool ok=true;std::visit([&](const auto& g){if constexpr(requires{g.segments;}){
            for(const auto& segment:g.segments)if(!prepare(segment)){ok=false;break;}
        }else ok=prepare(g);},records[i].geometry);
        if(!ok)return denied();result->primitiveEnds.push_back(result->primitives.size());++prepareRecord;preparePrimitive=0;
    }
#if !defined(AXIOM_MPS_NO_SHARE)
    state.drawIdentities->plans.insert_or_assign(std::move(identity),result);
#endif
    state.histories.push_back(result);++state.stats.history.admissions;HP_OBSERVE(HistoryPathEvent::kDrawAdmit,result.get(),nullptr,state.usage->bytes,accounted,count,state.size(),false,&state,storage.get());state.observeState();return result;
    }();
    if(result||records.empty())status=MaskHistoryAdmission::kReady;
    else if(status==MaskHistoryAdmission::kResourcePending)++state.stats.resourceWaits;
    else {
        ++state.stats.localRefusals;
        // Pin the immutable source: a weak identity alone would not force COW
        // when a caller mutates its last SharedVector owner. The source and
        // witness share the existing local/global quota and512 cardinality.
        // Occupancy changes invalidate it so held-plan pressure can recover.
        constexpr auto bytes=sizeof(Impl::Refusal)+sizeof(std::shared_ptr<Impl::Refusal>)+128;
        if(!refusalHit&&!structural&&state.budget&&bytes<=capacity){
            auto retained=state.sources->getMasks(records,state.budget,true);
            if(!retained||retained->bytes>capacity-bytes){if(admission)*admission=status;return result;}
            auto sourceCharge=state.sourceCharge(retained,true);if(!sourceCharge){if(admission)*admission=status;return result;}
            const auto weight=bytes;
            std::optional<std::uint64_t> token;
            for(;;){
                if(state.size()<512&&state.usage->bytes<=capacity-weight)
                    token=state.budget->reserve(resources::ResourceClass::kRecorded,bytes,true);
                if(token||!state.evict(true))break;
            }
            if(token){
                auto r=std::make_shared<Impl::Refusal>();r->owner=storage;r->pointee=storage.get();r->pathBytes=state.pathBytes();
                r->source=std::move(retained);r->localSource=std::move(sourceCharge);r->metadata=resources::ResourceLease(state.budget,*token);r->usage=state.usage;r->bytes=weight;r->used=++state.tick;
                state.usage->bytes+=weight;
#if defined(AXIOM_UR2D_TESTS) || defined(AXIOM_MASK_PRIMITIVE_OBSERVATION)
                state.usage->categories[6]+=weight;
#endif
                state.refusals.push_back(std::move(r));
            }
        }
    }
    if(admission)*admission=status;
    return result;
}
#include "navigation_mask_plan.inc"
std::shared_ptr<const EraseMaskPathCache::Entry> EraseMaskPathCache::historicalPath(const std::shared_ptr<MaskHistoryPlan>& plan,std::size_t index){
    if(!plan||plan->usage!=impl_->usage||index>=plan->records.size())return {};
    ++impl_->stats.history.exactPathLookups;
    if(plan->exactPaths[index]){++impl_->stats.history.exactPathHits;return std::static_pointer_cast<const Entry>(plan->exactPaths[index]);}
    auto built=get(std::as_const(plan->records)[index].geometry,true);if(built)plan->exactPaths[index]=built;return built;
}
std::shared_ptr<ExactHistoryProof> EraseMaskPathCache::exactHistory(const scene::SharedVector<semantic::EraseMaskRecord>& records){
    auto& state=*impl_;if(records.empty())return {};
    const auto owner=records.storage();
    for(auto& proof:state.exactHistories){const auto known=proof->records.storage();
        if(known.get()==owner.get()&&!known.owner_before(owner)&&!owner.owner_before(known)){
            ++state.stats.history.identityHits;proof->used=++state.tick;return proof;
        }
        const auto& old=std::as_const(proof->records);
        if(old.size()==records.size()&&std::equal(old.begin(),old.end(),records.begin(),
            [&](const auto& a,const auto& b){return equalMask(a,b,state.stats.history);})){
            proof->used=++state.tick;return proof;
        }
    }
    const auto denied=[&]()->std::shared_ptr<ExactHistoryProof>{++state.stats.history.denied;return {};};
    const auto count=records.size();
    if(!state.budget||!state.capacity||count>(state.capacity-std::min(state.capacity,sizeof(ExactHistoryProof)+256))/sizeof(std::shared_ptr<const Entry>))return denied();
    auto retained=state.sources->getMasks(records,state.budget,true);if(!retained)return denied();
    auto sourceCharge=state.sourceCharge(retained);if(!sourceCharge)return denied();
    const auto bytes=sizeof(ExactHistoryProof)+256+count*sizeof(std::shared_ptr<const Entry>);
    std::optional<std::uint64_t> token;
    for(;;){
        if(bytes<=state.capacity&&state.size()<512&&state.usage->bytes<=state.capacity-bytes)
            token=state.reserve(resources::ResourceClass::kRecorded,bytes,true);
        if(token)break;if(!state.evict())return denied();
    }
    resources::ResourceLease lease(state.budget,*token);
    auto proof=std::make_shared<ExactHistoryProof>();proof->records=records;proof->paths.resize(count);
    proof->source=std::move(sourceCharge);proof->metadata=std::move(lease);proof->usage=state.usage;proof->bytes=bytes;
    proof->used=++state.tick;proof->identity=++state.nextHistory;state.usage->bytes+=bytes;
#if defined(AXIOM_UR2D_TESTS) || defined(AXIOM_MASK_PRIMITIVE_OBSERVATION)
    state.usage->categories[3]+=bytes;
#endif
    state.exactHistories.push_back(proof);HP_OBSERVE(HistoryPathEvent::kExactAdmit,proof.get(),nullptr,state.usage->bytes,bytes,count,state.size(),true,&state,owner.get());state.observeState();return proof;
}
std::shared_ptr<const EraseMaskPathCache::Entry> EraseMaskPathCache::exactHistoricalPath(const std::shared_ptr<ExactHistoryProof>& proof,std::size_t index){
    if(!proof||proof->usage!=impl_->usage||index>=proof->records.size())return {};
    ++impl_->stats.history.exactPathLookups;
    if(auto known=proof->paths[index].lock()){++impl_->stats.history.exactPathHits;return known;}
    HP_OBSERVE(HistoryPathEvent::kProofMiss,proof.get(),&std::as_const(proof->records)[index].geometry,impl_->usage->bytes,0,0,impl_->size(),true);
    auto path=get(std::as_const(proof->records)[index].geometry,true);
    if(path)proof->paths[index]=path;
    return path;
}

SelectionGeometryHit EraseMaskPathCache::query(const RuntimeSceneRecord& record,const semantic::EraseMaskGeometry& mask,
    std::shared_ptr<resources::ResourceBudgetManager> budget,std::size_t capacity,PreparedGeometryCache* prepared,const RenderCacheOptions* options,const SkPath* provenQuery,bool strictReady)noexcept{
    capacity=std::min(capacity,impl_->residentUpperBound);
    [[maybe_unused]]const auto historyBefore=impl_->stats.history;
    std::shared_ptr<ExactHistoryProof> historyPlan;
    try{
        // Consumer allowances do not change the same-budget ownership domain.
        // Strict confirmation uses the same binding as draw/history/import.
        if(impl_->budget!=budget||(!impl_->drawingCapacity&&impl_->capacity!=capacity))clear();
        impl_->bindCapacity(budget,capacity);
    }
    catch(const std::bad_alloc&){++impl_->stats.history.denied;}
    EraseGeometryWork pathOps;
    auto& cost=impl_->stats.exact;[[maybe_unused]]const auto before=cost;++cost.queries;cost.bodyIdentity=0;cost.fallbackReason=0;
    const auto run=[&]()->SelectionGeometryHit{
        try{
            std::shared_ptr<const PreparedNavigationGeometry> body;
            resources::ResourceLease scratch;
            const auto* compact=std::get_if<semantic::CompactStrokeContent>(&record.content.get());
            const auto sameHistory=[&](const auto& old){
                if(!old)return record.eraseMasks.empty();
                const auto& a=std::as_const(old->records);const auto& b=record.eraseMasks;
                return a.size()==b.size()&&std::equal(a.begin(),a.end(),b.begin(),[&](const auto& x,const auto& y){
                    return equalMask(x,y,impl_->stats.history);});
            };
            if(prepared&&options&&options->enabled&&compact&&record.kind==semantic::ObjectKind::kVectorStroke&&
                compact->stroke.config.algorithmVersion==4&&
                (compact->stroke.config.family==foundation::InkFamily::kRound||compact->stroke.config.family==foundation::InkFamily::kMarker)&&
                compact->stroke.config.opacity*compact->stroke.config.color[3]>0){
                // The V4 compiler consumes config and knots only. Prove the
                // complete contour and clip inputs within this sweep before
                // preparing a distinct seeded body. Reuse no source, body or
                // mask identity. Stop probing on low-repetition workloads.
                if (!strictReady && !provenQuery && record.kindVersion == 3 && impl_->cohortDepth &&
                    impl_->contourMisses < Impl::maxContourMisses) {
                    for (const auto& old : impl_->cohortQueries) {
                        if (old->version == record.kindVersion && old->transform == record.transform &&
                            old->body->matchesReseededContour(compact->stroke, cost.contentComparisonKnots) &&
                            old->query == mask && sameHistory(old->history)) {
                            ++impl_->stats.equivalentQueryHits;
                            UR2D_COUNT(equivalentHits);
                            return old->result;
                        }
                    }
                    ++impl_->contourMisses;
                }
                G5_SCOPE(g5BodyLookup,foundation::internal::g5::Tag::wa_body_lookup,foundation::internal::g5::Purpose::none);
                // The source lease is O(1), not a record/history/geometry clone.
                ReferenceTraversalEntry entry;entry.record.content=record.content;
                entry.command=CompactStrokeReferenceCommand{scene::ImmutableValue<semantic::CompactStrokeContent>::alias(record.content)};
                const auto initial=prepared->statistics();
                body=prepared->get(entry,*options,impl_->budget,true,PreparedConsumer::kExact,true,true);
                if(!body){
                    const auto valid=semantic::validCompactStroke(compact->stroke);++cost.fullValidations;
                    if(valid)cost.validationKnots+=compact->stroke.knots.size();else ++cost.invalidValidationScans;
                    if(valid)body=prepared->get(entry,*options,impl_->budget,true,PreparedConsumer::kExact);
                    else cost.fallbackReason=6;
                }
                const auto after=prepared->statistics();
                cost.preparedValidationKnots+=after.validationKnots-initial.validationKnots;
                cost.preparedCompileCalls+=after.syncCompileCalls-initial.syncCompileCalls;
                cost.preparedCompileInputs+=after.syncCompileInputs-initial.syncCompileInputs;
                cost.preparedComponents+=after.syncPathPrimitives-initial.syncPathPrimitives;
                cost.contentComparisonKnots+=after.contentComparisonKnots-initial.contentComparisonKnots;
                if(body&&!body->ready()){cost.fallbackReason=3;body.reset();}
                else if(body&&!body->exactValidated()){cost.fallbackReason=5;body.reset();}
                else if(!body&&!cost.fallbackReason)cost.fallbackReason=4;
                if(body){
                    // Bounded per-query path/callback scratch; source/replay and
                    // index capacity remain charged to the pinned prepared body.
                    auto token=impl_->reserve(resources::ResourceClass::kScratch,4096,true);
                    if(token)scratch=resources::ResourceLease(impl_->budget,*token);
                    else {cost.fallbackReason=8;body.reset();}
                }
            }else cost.fallbackReason=prepared&&options?(options->enabled?2:7):1;
            if(body){++cost.bodyUses;cost.bodyIdentity=body->identity();}
            else ++cost.fallbacks;
            // The one retained decision pins its validated complete body and
            // canonical query path/history, plus charged metadata. IDs alone
            // never qualify equality. Unknown allocations still go through
            // PreparedGeometryCache's complete body comparison above.
            // Prove a repeat before requesting any new draw/history/path
            // allocation. Otherwise the reservation itself can evict the result
            // that would have avoided all of this work under local pressure.
            const auto equivalent=[&](const auto& old){return old&&old->body==body&&old->query==mask&&
                old->transform==record.transform&&old->version==record.kindVersion&&sameHistory(old->history);};
            if(body){
                if(equivalent(impl_->lastQuery)){
                    ++impl_->stats.equivalentQueryHits;UR2D_COUNT(equivalentHits);return impl_->lastQuery->result;
                }
                for(const auto& old:impl_->cohortQueries)if(equivalent(old)){
                    impl_->lastQuery=old;++impl_->stats.equivalentQueryHits;UR2D_COUNT(equivalentHits);return old->result;
                }
            }
            // Material strokes do not have an exact vector contour. The
            // normal geometry validator determines Invalid/Unsupported before
            // consulting any paths. Do not pin their old masks on every Up.
            // Worker confirmation still requires the complete history proof.
            if (strictReady || !compact || compact->stroke.config.algorithmVersion == 4)
                historyPlan=exactHistory(record.eraseMasks);
            if(strictReady&&!record.eraseMasks.empty()&&!historyPlan)return Hit::kInvalid;
            const auto result=eraseGeometryQuery(record,mask,&pathOps,true,this,&cost,body.get(),historyPlan,&impl_->stats.history,provenQuery,strictReady);
            if(!strictReady&&body&&(record.eraseMasks.empty()||historyPlan)&&result!=Hit::kInvalid&&result!=Hit::kUnsupported){
                impl_->lastQuery.reset();
                const auto raw=std::visit([](const auto& g)->std::size_t{
                    if constexpr(requires{g.segments;})return g.segments.size()*sizeof(semantic::EraseCubicSegment);
                    else return g.path.commands.size()*sizeof(semantic::PathCommand);
                },mask);
                const auto bytes=sizeof(Impl::QueryResult)+256+raw;
                std::optional<std::uint64_t> token;
                for(;;){
                    if(impl_->size()<512&&bytes<=impl_->capacity&&impl_->usage->bytes<=impl_->capacity-bytes)
                        token=impl_->budget->reserve(resources::ResourceClass::kRecorded,bytes,true);
                    if(token||!impl_->evict(false,impl_->cohortDepth!=0))break;
                }
                if(token){
                    resources::ResourceLease lease(impl_->budget,*token);
                    impl_->lastQuery=std::make_shared<Impl::QueryResult>(body,mask,historyPlan,record.transform,record.kindVersion,result,
                        std::move(lease),impl_->usage,bytes);
                    // The per-result256-byte allowance includes the list node
                    // and shared control block, released with that result.
                    if(impl_->cohortDepth)impl_->cohortQueries.push_back(impl_->lastQuery);
                }
            }
            return result;
        }catch(const std::bad_alloc&){++cost.fallbacks;cost.fallbackReason=4;if(strictReady)return Hit::kInvalid;return eraseGeometryQuery(record,mask,nullptr,true,this,&cost,nullptr,{},nullptr,provenQuery);}
    };
    const auto result=run();
    impl_->stats.history.historicalDifferences+=pathOps.historicalDifferences;
    impl_->stats.history.componentIntersections+=pathOps.componentIntersections;
    G5_OBSERVE(foundation::internal::g5::Kind::Counter,foundation::internal::g5::Tag::wa_history_lookup,false,
        1,impl_->capacity,impl_->usage->bytes,historyPlan?1ULL:0ULL,record.eraseMasks.size(),
        impl_->stats.history.denied-historyBefore.denied,impl_->stats.history.primitiveBuilds-historyBefore.primitiveBuilds,
        impl_->stats.history.queryUnionOps-historyBefore.queryUnionOps,impl_->stats.history.historyUnionOps-historyBefore.historyUnionOps,
        impl_->stats.equivalentQueryHits,cost.fallbackReason);
    namespace g5=foundation::internal::g5;
    [[maybe_unused]]const auto historyAfter=impl_->stats.history;
    G5_OBSERVE(g5::Kind::Counter,g5::Tag::mask_history,false,2,g5::word(record.objectId,0),g5::word(record.objectId,1),
        reinterpret_cast<std::uintptr_t>(record.eraseMasks.storage().get()),historyPlan?historyPlan->identity:0,
        historyAfter.identityHits-historyBefore.identityHits,historyAfter.valueRecords-historyBefore.valueRecords,
        historyAfter.valuePrimitives-historyBefore.valuePrimitives,historyAfter.flattenedPrimitives-historyBefore.flattenedPrimitives,
        historyAfter.exactPathHits-historyBefore.exactPathHits,historyAfter.exactPathLookups-historyBefore.exactPathLookups,
        pathOps.historicalDifferences,pathOps.componentIntersections,static_cast<unsigned>(result));
    G5_OBSERVE(g5::Kind::Counter,g5::Tag::mask_history,false,4,g5::word(record.objectId,0),g5::word(record.objectId,1),
        reinterpret_cast<std::uintptr_t>(this),historyPlan?historyPlan->identity:0,
        historyAfter.queryUnionOps-historyBefore.queryUnionOps,historyAfter.historyUnionOps-historyBefore.historyUnionOps,
        historyAfter.queryPathBuilds-historyBefore.queryPathBuilds,historyAfter.historyPathBuilds-historyBefore.historyPathBuilds,
        historyAfter.differenceNanoseconds-historyBefore.differenceNanoseconds,historyAfter.intersectionNanoseconds-historyBefore.intersectionNanoseconds,
        historyAfter.queryPathNanoseconds-historyBefore.queryPathNanoseconds,historyAfter.historyPathNanoseconds-historyBefore.historyPathNanoseconds);
    G5_OBSERVE(g5::Kind::Counter,g5::Tag::exact_body,false,1,g5::word(record.objectId,0),g5::word(record.objectId,1),reinterpret_cast<std::uintptr_t>(prepared),reinterpret_cast<std::uintptr_t>(record.content.shared().get()),cost.bodyIdentity,cost.bodyUses-before.bodyUses,cost.fallbackReason,static_cast<unsigned>(result),record.eraseMasks.size(),cost.fullValidations-before.fullValidations,cost.validationKnots-before.validationKnots,cost.compileCalls-before.compileCalls,cost.compileInputs-before.compileInputs,cost.constructedComponents-before.constructedComponents);
    G5_OBSERVE(g5::Kind::Counter,g5::Tag::exact_body,false,2,cost.bodyIdentity,cost.indexNodes-before.indexNodes,cost.boundsTests-before.boundsTests,cost.componentChecks-before.componentChecks,cost.replayKnots-before.replayKnots,cost.materializedPaths-before.materializedPaths,cost.preparedValidationKnots-before.preparedValidationKnots,cost.preparedCompileCalls-before.preparedCompileCalls,cost.preparedCompileInputs-before.preparedCompileInputs,cost.preparedComponents-before.preparedComponents,cost.contentComparisonKnots-before.contentComparisonKnots);
    return result;
}
SelectionGeometryHit intersectEraseGeometryComponentOracle(const RuntimeSceneRecord& record,const semantic::EraseMaskGeometry& mask) noexcept {
    return eraseGeometryQuery(record,mask,nullptr,false);
}
SelectionGeometryHit EraseMaskPathCache::selectionQuery(const RuntimeSceneRecord& record,
    std::span<const foundation::WorldPoint> region,std::shared_ptr<resources::ResourceBudgetManager> budget,
    std::size_t capacity,PreparedGeometryCache* prepared,const RenderCacheOptions* options)noexcept {
    const auto fallback=[&]{return intersectVisibleSelectionGeometry(record,region);};
    const auto* compact=std::get_if<semantic::CompactStrokeContent>(&record.content.get());
    if(!budget||!prepared||!options||!options->enabled||record.kind!=semantic::ObjectKind::kVectorStroke||!compact||
       compact->stroke.config.algorithmVersion!=4||
       (compact->stroke.config.family!=foundation::InkFamily::kRound&&compact->stroke.config.family!=foundation::InkFamily::kMarker)||
       compact->stroke.config.opacity*compact->stroke.config.color[3]<=0)return fallback();
    try {
        const auto& t=record.transform;const double determinant=t.a*t.d-t.b*t.c;
        if(region.size()<3||!std::isfinite(determinant)||std::abs(determinant)<1e-12)return Hit::kInvalid;
        SkPathBuilder builder(SkPathFillType::kEvenOdd);
        for(std::size_t i=0;i<region.size();++i){
            const double x=region[i].x-t.tx,y=region[i].y-t.ty;
            const float lx=f((t.d*x-t.c*y)/determinant),ly=f((-t.b*x+t.a*y)/determinant);
            if(!std::isfinite(lx)||!std::isfinite(ly))return Hit::kInvalid;
            if(i)builder.lineTo(lx,ly);else builder.moveTo(lx,ly);
        }
        builder.close();auto selection=builder.detach();auto contact=stroke(selection,2e-4);
        auto plan=history(record.eraseMasks,budget,capacity);
        ReferenceTraversalEntry entry;entry.record.content=record.content;
        entry.command=CompactStrokeReferenceCommand{scene::ImmutableValue<semantic::CompactStrokeContent>::alias(record.content)};
        auto& work=impl_->stats.exact;++work.queries;
        const auto before=prepared->statistics();
        auto body=prepared->get(entry,*options,budget,true,PreparedConsumer::kExact,true,true);
        if(!body){
            ++work.fullValidations;const bool valid=semantic::validCompactStroke(compact->stroke);
            if(!valid)return fallback();work.validationKnots+=compact->stroke.knots.size();
            body=prepared->get(entry,*options,budget,true,PreparedConsumer::kExact);
        }
        const auto after=prepared->statistics();
        work.preparedCompileCalls+=after.syncCompileCalls-before.syncCompileCalls;
        work.preparedCompileInputs+=after.syncCompileInputs-before.syncCompileInputs;
        work.preparedValidationKnots+=after.validationKnots-before.validationKnots;
        work.contentComparisonKnots+=after.contentComparisonKnots-before.contentComparisonKnots;
        if(!body||!body->ready()||!body->exactValidated())return fallback();
        auto token=reserveWithSourcePressure(budget,impl_->validationPressure,resources::ResourceClass::kScratch,4096,true);
        if(!token)return fallback();resources::ResourceLease scratch(budget,*token);
        ++work.bodyUses;work.bodyIdentity=body->identity();
        // Validate every historical path before an empty/disjoint shortcut.
        // The old selection evaluates the entire source/history, unlike erase.
        std::vector<std::shared_ptr<const Entry>> pins;pins.reserve(record.eraseMasks.size());
        std::vector<SkPath> paths;paths.reserve(record.eraseMasks.size());
        for(std::size_t i=0;i<record.eraseMasks.size();++i){
            auto path=plan?historicalPath(plan,i):get(record.eraseMasks[i].geometry,true);
            if(!path||!path->path.isFinite())return fallback();
            paths.push_back(path->path);pins.push_back(std::move(path));
        }
        // Preserve both original tests separately. The contact outline is a
        // stroke of the original selection, never a stroke of query-minus-mask.
        for(const auto& path:paths){
            auto remaining=Op(selection,path,kDifference_SkPathOp);
            auto remainingContact=Op(contact,path,kDifference_SkPathOp);
            impl_->stats.history.historicalDifferences+=2;
            if(!remaining||!remainingContact)return fallback();
            selection=*remaining;contact=*remainingContact;
        }
        bool invalid=false,hit=false;SkRect demand=selection.getBounds();demand.join(contact.getBounds());
        if(selection.isEmpty()&&contact.isEmpty())return Hit::kMiss;
        ExactComponentWork local;
        body->visitExact(demand,[&](const SkPath& part){
            for(const auto* query:{&selection,&contact}){
                if(part.isEmpty()||query->isEmpty()||!SkRect::Intersects(part.getBounds(),query->getBounds()))continue;
                ++impl_->stats.history.componentIntersections;
                const auto overlap=Op(part,*query,kIntersect_SkPathOp);
                if(!overlap){invalid=true;return false;}
                if(!overlap->isEmpty()){hit=true;return false;}
            }return true;
        },local);
        work.indexNodes+=local.groups;work.boundsTests+=local.boundsTests;work.componentChecks+=local.components;
        work.replayKnots+=local.replayKnots;work.materializedPaths+=local.materializedPaths;
        return invalid?fallback():hit?Hit::kHit:Hit::kMiss;
    }catch(const std::bad_alloc&){return fallback();}
}
}
SelectionGeometryHit intersectVisibleSelectionGeometry(const RuntimeSceneRecord& record,std::span<const foundation::WorldPoint> region,
                                                      SelectionGeometryUse use) noexcept {
    try {
        const auto& t=record.transform;
        const double determinant=t.a*t.d-t.b*t.c;
        if(region.size()<3||!std::isfinite(determinant)||std::abs(determinant)<1e-12)return Hit::kInvalid;
        SkPathBuilder regionPath(SkPathFillType::kEvenOdd);
        for(std::size_t i=0;i<region.size();++i) {
            const double x=region[i].x-t.tx,y=region[i].y-t.ty;
            const float lx=f((t.d*x-t.c*y)/determinant),ly=f((-t.b*x+t.a*y)/determinant);
            if(!std::isfinite(lx)||!std::isfinite(ly))return Hit::kInvalid;
            if(i==0)regionPath.moveTo(lx,ly);else regionPath.lineTo(lx,ly);
        }
        regionPath.close();auto selection=regionPath.detach();SkPath visible;
        std::vector<SkPath> decorations;decorations.reserve(2);
        const auto status=geometry(record,visible,decorations,true,nullptr,use);if(status!=Hit::kHit)return status;
        const auto intersects=[&](const SkPath& part){
            if(part.isEmpty())return Hit::kMiss;
            const auto overlap=Op(part,selection,kIntersect_SkPathOp);
            if(!overlap)return Hit::kInvalid;
            if(!overlap->isEmpty())return Hit::kHit;
            // Preserve the existing narrow local contact tolerance, independently
            // of each part's winding/fill rule. No AABB hit fallback.
            const auto contact=Op(part,stroke(selection,2e-4),kIntersect_SkPathOp);
            if(!contact)return Hit::kInvalid;
            return contact->isEmpty()?Hit::kMiss:Hit::kHit;
        };
        // A proven intersection with any visible component proves intersection
        // with their union. Do not ask a complex irrelevant outline to invalidate
        // a filled-body hit. Unsupported/missing layout was rejected by geometry.
        const auto hit=intersects(visible);if(hit==Hit::kHit)return hit;
        bool invalid=hit==Hit::kInvalid;
        for(const auto& part:decorations){const auto next=intersects(part);if(next==Hit::kHit)return next;invalid=invalid||next==Hit::kInvalid;}
        return invalid?Hit::kInvalid:Hit::kMiss;
    } catch(const std::bad_alloc&){return Hit::kInvalid;}
}
}
#else
namespace canvas::render {
namespace internal {
std::shared_ptr<const TemporaryNativeOutline> makeTemporaryNativeOutline(const RuntimeSceneRecord&) noexcept { return {}; }
}
SelectionGeometryHit intersectEraseGeometry(const RuntimeSceneRecord&,const semantic::EraseMaskGeometry&,EraseGeometryWork*) noexcept {return SelectionGeometryHit::kUnsupported;}
SelectionGeometryHit intersectVisibleSelectionGeometry(const RuntimeSceneRecord&,std::span<const foundation::WorldPoint>,SelectionGeometryUse) noexcept {return SelectionGeometryHit::kUnsupported;}
}
#endif
