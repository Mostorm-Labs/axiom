#include "canvas/render/skia_text_resources.hpp"
#include "canvas/text/section_title.hpp"
#include <cmath>
#include "../../text/src/skia_font_materialization.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkPaint.h"
#include <algorithm>
#include "skia_lru.hpp"
#include "include/core/SkTextBlob.h"
#include <bit>
#include <limits>
#include <tuple>

namespace canvas::render {
struct SkiaTextResources::Impl {
    using FaceKey = std::tuple<std::string, int, std::uint32_t, bool, bool, std::uint64_t>;
    static constexpr std::size_t faceLimit = 64 * 1024 * 1024;
    internal::SkiaLru<FaceKey, sk_sp<SkTypeface>, 32, faceLimit> faces;
    struct Run {
        std::vector<std::uint16_t> glyphs;
        std::vector<text::GlyphPosition> positions;
        sk_sp<SkTextBlob> blob;
    };
    using RunKey = std::tuple<std::uint32_t, std::uint32_t, bool, float, std::uint64_t, std::uint64_t>;
    internal::SkiaLru<RunKey, Run, 512, 2 * 1024 * 1024> runs;

    sk_sp<SkTypeface> typeface(const text::FontObservation& f) {
        FaceKey key{f.sha256, f.collectionIndex, f.weight, f.italic, f.syntheticStyle, f.generation};
        if (!f.sha256.empty()) {
            if (auto* cached = faces.find(key)) return *cached;
        }
        auto face = text::internal::exactFace(f);
        // Blobs also retain their font. Release them on face eviction so
        // the face byte budget continues to cover every retained font.
        if (face && !f.sha256.empty() && faces.insert(std::move(key), face, f.bytes->size()))
            runs.clear();
        return face;
    }

    sk_sp<SkTextBlob> blob(const text::ShapedRun& run, const SkFont& font,
                             const text::FontObservation& face) {
        // Snapshot addresses are reusable. Recheck every glyph and position
        // after lookup, even when a host supplies an empty layout digest.
        std::uint64_t hash = 14695981039346656037ULL;
        for (auto glyph : run.glyphs) hash = (hash ^ glyph) * 1099511628211ULL;
        for (auto p : run.positions) {
            hash = (hash ^ std::bit_cast<std::uint32_t>(p.x)) * 1099511628211ULL;
            hash = (hash ^ std::bit_cast<std::uint32_t>(p.y)) * 1099511628211ULL;
        }
        RunKey key{font.getTypeface()->uniqueID(), std::bit_cast<std::uint32_t>(run.fontSize),
                   font.isEmbolden(), font.getSkewX(), face.generation, hash};
        if (auto* hit = runs.find(key); hit && hit->glyphs == run.glyphs && hit->positions == run.positions)
            return hit->blob;
        SkTextBlobBuilder builder;
        const auto& buffer = builder.allocRunPos(font, int(run.glyphs.size()));
        std::copy(run.glyphs.begin(), run.glyphs.end(), buffer.glyphs);
        std::transform(run.positions.begin(), run.positions.end(), buffer.points(),
                       [](auto p) { return SkPoint{p.x, p.y}; });
        auto result = builder.make();
        const auto bytes = 256 + 2 * run.glyphs.size() * (sizeof(SkGlyphID) + sizeof(SkPoint));
        if (!face.sha256.empty() && face.bytes->size() <= faceLimit && result && bytes <= 2 * 1024 * 1024)
            runs.insert(key, {run.glyphs, run.positions, result}, bytes);
        return result;
    }
};
SkiaTextResources::SkiaTextResources() : impl_(std::make_unique<Impl>()) {}
SkiaTextResources::~SkiaTextResources()=default;
void SkiaTextResources::drawSectionTitle(SkCanvas& canvas,const text::TextLayoutSnapshot& layout,
                                         float width,float height,foundation::BoardColorMode mode) {
    using namespace canvas::text;
    if (width<=0 || height<=0 || (layout.runs.empty() && !layout.overflow)) return;
    // With ellipsis, the last whole glyph may leave unused space. The caption
    // still shares the Section's right edge as it is resized.
    const float w=layout.overflow ? width : std::min(width,std::ceil(layout.localBounds.right)+2*kSectionTitleInsetX);
    const float h=std::min(height,std::ceil(layout.localBounds.bottom)+2*kSectionTitleInsetY);
    canvas.save();
    canvas.clipRect(SkRect::MakeWH(w,h));
    SkPaint paint;
    paint.setAntiAlias(true);
    const auto captionPaint = [mode](SkColor color) {
        const auto c = SkColor4f::FromColor(color);
        const auto rgba = foundation::boardColor(mode, std::array{c.fR, c.fG, c.fB, c.fA});
        return SkColor4f{rgba[0], rgba[1], rgba[2], rgba[3]};
    };
    paint.setColor4f(captionPaint(0xfff3f5fa));
    canvas.drawRoundRect(SkRect::MakeWH(w,h),kSectionTitleRadius,kSectionTitleRadius,paint);
    if (w>1 && h>1) {
        paint.setColor4f(captionPaint(0xffd9dfe9));
        paint.setStyle(SkPaint::kStroke_Style);
        paint.setStrokeWidth(1);
        canvas.drawRoundRect(SkRect::MakeWH(w,h).makeInset(.5F,.5F),kSectionTitleRadius-.5F,kSectionTitleRadius-.5F,paint);
    }
    canvas.clipRect(SkRect::MakeLTRB(kSectionTitleInsetX,0,w-kSectionTitleInsetX,h));
    canvas.translate(kSectionTitleInsetX,kSectionTitleInsetY);
    draw(canvas,layout,mode);
    canvas.restore();
}
void SkiaTextResources::draw(SkCanvas& canvas,const text::TextLayoutSnapshot& snapshot,
                             foundation::BoardColorMode mode) {
    const auto paintColor = [mode](const auto& color) {
        const auto rgba = foundation::boardColor(mode, std::array{color.r, color.g, color.b, color.a});
        return SkColor4f{rgba[0], rgba[1], rgba[2], rgba[3]};
    };
    for(const auto& run:snapshot.runs) {
        if(run.font>=snapshot.fonts.size() || run.glyphs.size()!=run.positions.size()) continue;
        const auto& f=snapshot.fonts[run.font];
        if(!f.bytes) continue;
        if (run.glyphs.empty() || run.glyphs.size() > std::numeric_limits<int>::max()) continue;
        auto face = impl_->typeface(f);
        if(!face) continue;
        SkFont font(face,run.fontSize); font.setHinting(SkFontHinting::kNone);
        // The blob retains the SkFont. Carry the admitted synthetic style
        // into that font instead of relying on the cloned typeface metadata.
        if (f.syntheticStyle) {
            font.setEmbolden(f.weight >= 700 && face->fontStyle().weight() < 700);
            font.setSkewX(f.italic && face->fontStyle().slant() == SkFontStyle::kUpright_Slant
                              ? -0.25F : 0.0F);
        }
        font.setSubpixel(true); font.setEdging(SkFont::Edging::kAntiAlias);
        SkPaint paint; paint.setAntiAlias(true);
        paint.setColor4f(paintColor(run.color));
        if (auto blob = impl_->blob(run, font, f)) canvas.drawTextBlob(blob, 0, 0, paint);
    }
    for(const auto& p:snapshot.paragraphs) if(p.bulleted) {
        SkPaint bullet;bullet.setAntiAlias(true);bullet.setColor(mode == foundation::BoardColorMode::kDark ? SK_ColorWHITE : SK_ColorBLACK);bullet.setStyle(SkPaint::kFill_Style);
        const auto line=std::find_if(snapshot.lines.begin(),snapshot.lines.end(),[&](const auto& l){return l.paragraphId==p.paragraphId;});
        const auto y=line==snapshot.lines.end()?(p.bounds.top+p.bounds.bottom)*0.5F:(line->bounds.top+line->bounds.bottom)*0.5F;
        canvas.drawCircle(p.indent/3.0F,y,2.5F,bullet);
    }
    for(const auto& decoration:snapshot.decorations) {
        const auto& c=decoration.color; const auto& r=decoration.bounds;
        SkPaint paint; paint.setAntiAlias(true); paint.setColor4f(paintColor(c));
        canvas.drawRect(SkRect::MakeLTRB(r.left,r.top,r.right,r.bottom),paint);
    }
}
}
