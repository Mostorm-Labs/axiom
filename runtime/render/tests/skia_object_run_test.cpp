#include "canvas/ink/brush_package_catalog.hpp"
#include "canvas/render/direct_reference_source.hpp"
#include "canvas/render/image_resource.hpp"
#include "canvas/render/skia_renderer.hpp"
#include "canvas/render/skia_scene_renderer.hpp"
#include "canvas/render/skia_text_resources.hpp"
#include "canvas/text/text_layout.hpp"
#include "../src/skia_render_cache_internal.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>

namespace {
using namespace canvas;
using namespace canvas::render;
using Kind = semantic::ObjectKind;
using Objects = std::vector<semantic::ObjectRecord>;

void require(bool ok, const char* reason) {
    if (!ok) {
        std::fprintf(stderr, "%s\n", reason);
        std::exit(1);
    }
}
ObjectId id(unsigned n) { return ObjectId::fromUint64(n); }

std::vector<std::uint8_t> load(const char* path) {
    std::ifstream file(path, std::ios::binary);
    require(bool(file), "resource fixture missing");
    return {std::istreambuf_iterator<char>(file), {}};
}

semantic::RichTextContent label(unsigned n, const std::string& value) {
    const semantic::TextStyle style{semantic::ResourceId{id(87000)}, 13, 400, false, false, {.1F,.2F,.3F,1}};
    return {{{semantic::Paragraph{id(n), {semantic::ParagraphAlignment::kLeft,1,0,0}, {{value,style}}}}}};
}
semantic::ObjectRecord object(unsigned n, Kind kind, semantic::ObjectContent content, double x, double y) {
    semantic::ObjectRecord o;
    o.id = id(n);
    o.kind = kind;
    o.kind_version = kind == Kind::kVectorStroke ? 3 : 1;
    o.content = std::move(content);
    o.transform.tx = x;
    o.transform.ty = y;
    return o;
}
semantic::TableContent table(unsigned rows, unsigned cols, double width = 46, double height = 24) {
    semantic::TableContent data;
    for (unsigned i = 0; i < rows; ++i) data.rows.push_back({id(12000 + i), height});
    for (unsigned i = 0; i < cols; ++i) data.columns.push_back({id(13000 + i), width});
    for (unsigned i = 0; i < rows * cols; ++i)
        data.cells.push_back({label(14000 + i, std::to_string(i + 1)), {.84F,.94F,.99F,1}});
    for (auto& cell : data.cells) cell.text.layout = semantic::RichTextLayout{width - 12};
    return data;
}
semantic::ObjectRecord inkLine(unsigned n) {
    semantic::CompactStrokeContent content;
    auto& stroke = content.stroke;
    stroke.config = *ink::BrushPackageCatalog{}.loadDefault("round-handdrawn", 4).package.compactConfig;
    stroke.config.size = 12;
    stroke.config.color = {.9, .15, .27, 1};
    stroke.seed = 49;
    stroke.knots = {{12,44,40000},{180,68,56000},{368,100,30000}};
    return object(n, Kind::kVectorStroke, content, 0, 0);
}
Objects shapes(unsigned count) {
    Objects out;
    for (unsigned i = 0; i < count; ++i) {
        auto o = object(100 + i, Kind::kShape, semantic::ShapeContent{1, 38, 24},
                        16 + i % 8 * 44, 12 + i / 8 * 28);
        o.properties.entries = {{0x100U,semantic::FillStyleValue{semantic::SolidFill{{.2F,.6F,.92F,1}}}}};
        out.push_back(o);
    }
    return out;
}

struct Fixture {
    runtime::MemoryResourceProvider resources;
    text::RichTextLayoutService layout{resources, {100,1}};
    SkiaTextResources text;
    ImageResourceResolver images{resources};
    internal::SkiaRenderCache cache;
    sk_sp<SkSurface> surface;
    unsigned width = 384, height = 256;
    Fixture() {
        resources.publish(id(87000), load(G47_LATIN_FONT));
        resources.publish(id(87001), load(G47_IMAGE_FIXTURE));
        layout.registerFont({semantic::ResourceId{id(87000)},std::string(text::kRobotoSha256),0});
        cache.budget = std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{});
        resize(1);
    }
    void resize(unsigned dpr) {
        surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(width * dpr, height * dpr));
    }
    FramePlan plan(const Objects& objects, WorldToViewAffine camera = {}, bool dark = false,
                   bool editingTable = false) {
        const float dpr = float(surface->width()) / width;
        FrameState frame{.metrics={float(width),float(height),unsigned(surface->width()),
                                   unsigned(surface->height()),dpr,1}};
        ReferenceDrawList list{frame};
        list.worldToView = camera;
        list.viewportClip = {0,0,float(width),float(height)};
        auto scene = projectRuntimeScene(objects, semantic::SemanticGeneration{1}, &layout);
        for (auto& record : scene.records) {
            if (record.kind == Kind::kSticky)
                record.textLayout = layout.resolveStickyLabel(record.objectId, label(19000,"Note"),
                    std::get<semantic::StickyContent>(record.content.get()));
            auto command = DirectReferenceSource::presentationCommand(record);
            require(bool(command), "reference command");
            list.entries.push_back({record, true, command.value()});
            if (editingTable)
                if (auto* table = std::get_if<TableReferenceCommand>(&list.entries.back().command))
                    table->activeCell = 2;
            if (dark) list.entries.back().colorMode = foundation::BoardColorMode::kDark;
        }
        return FramePlan{frame, std::move(list), {foundation::BackgroundMode::kPlain,
            dark ? std::array{.13F,.17F,.19F,1.F} : std::array{.94F,.97F,.99F,1.F}, {}}, false, false,
            dark ? foundation::BoardColorMode::kDark : foundation::BoardColorMode::kLight};
    }
    void draw(const FramePlan& plan, ObjectId active = {}) {
        cache.begin(plan, this, *surface, 1, active);
        auto& c = *surface->getCanvas();
        internal::drawReferenceBackgroundToSkCanvas(c, plan);
        internal::drawValidatedReferenceRangeToSkCanvas(c, plan, 0, plan.referenceDrawList.entries.size(),
                                                        &images, &text, true, &cache);
    }
    void check(const FramePlan& plan, const char* why, ObjectId active = {}) {
        draw(plan, active);
        auto other = SkSurfaces::Raster(surface->imageInfo());
        internal::drawReferenceBackgroundToSkCanvas(*other->getCanvas(), plan);
        internal::drawValidatedReferenceRangeToSkCanvas(*other->getCanvas(), plan, 0,
            plan.referenceDrawList.entries.size(), &images, &text);
        SkPixmap actual, expected;
        require(surface->peekPixels(&actual) && other->peekPixels(&expected), "raster read");
        int peak = 0;
        double total = 0;
        for (int y = 0; y < actual.height(); ++y) {
            auto* a = static_cast<const std::uint8_t*>(actual.addr(0, y));
            auto* b = static_cast<const std::uint8_t*>(expected.addr(0, y));
            for (int x = 0; x < actual.width() * 4; ++x) {
                const auto diff = std::abs(int(a[x]) - int(b[x]));
                total += diff;
                peak = std::max(peak, diff);
            }
        }
        const double mean = total / (actual.width() * actual.height() * 4);
        if (peak > 3 || mean > .15) std::fprintf(stderr, "%s peak %d mean %.5f\n", why, peak, mean);
        require(peak <= 3 && mean <= .15, why);
    }
};

void imageLifetimeAndPan() {
    Fixture f;
    semantic::ImageContent content;
    content.resource_id = semantic::ResourceId{id(87001)};
    content.width = 24; content.height = 24;
    content.intrinsic_width = 1; content.intrinsic_height = 1;
    auto decoded = f.images.resolve(content.resource_id);
    auto image = f.images.resolveSkImage(content.resource_id);
    SkPixmap pixels;
    require(image && image->peekPixels(&pixels) && pixels.addr() == decoded->rgba.data(),
            "raster should borrow immutable decoded pixels");
    std::weak_ptr<const DecodedImage> held = decoded;
    decoded.reset();
    f.resources.markMissing(id(87001));
    require(!f.images.resolveSkImage(content.resource_id) && !held.expired(),
            "an in-flight raster must retain its previous generation");
    image.reset();
    require(held.expired(), "missing resource pinned the previous raster");
    f.resources.publish(id(87001), load(G47_IMAGE_FIXTURE));
    Objects entries;
    for (unsigned i = 0; i < 10; ++i)
        entries.push_back(object(150+i, Kind::kImage, content, 24+32*i, 32));
    f.check(f.plan(entries), "image cold");
    const auto cold = f.cache.objectPixels;
    require(cold.builds == entries.size(), "expected independent image rasters");
    entries.erase(entries.begin());
    WorldToViewAffine camera{};
    camera.tx = -12;
    f.check(f.plan(entries, camera), "pan after culling one neighbouring image");
    require(f.cache.objectPixels.hits == cold.hits + entries.size() &&
            f.cache.objectPixels.builds == cold.builds, "pan discarded reusable image rasters");
    camera.tx += .5;
    f.check(f.plan(entries, camera), "fractional image pan");
    require(f.cache.objectPixels.builds > cold.builds, "fractional translation reused stale sampling");
    f.resources.markMissing(id(87001));
    f.check(f.plan(entries, camera), "image generation change after pan");
}

void edits() {
    Fixture f;
    auto entries = shapes(64);
    auto before = f.plan(entries);
    f.check(before, "cold");
    const auto cold = f.cache.objectPixels;
    require(cold.builds == 2 && cold.bytes > 0, "bounded cold groups");
    f.check(before, "warm");
    require(f.cache.objectPixels.hits == 2 && f.cache.objectPixels.reusedObjects == 64 &&
            f.cache.work.directGroups == 0, "64 objects should require two composites");
    entries[2].transform.tx += 15;
    entries[2].transform.ty += 17;
    f.check(f.plan(entries), "move");
    require(f.cache.objectPixels.builds == 3 && f.cache.objectPixels.hits == 3, "one affected group");
    entries[2].transform.a = .83;
    entries[2].transform.b = .3;
    entries[2].transform.c = -.3;
    entries[2].transform.d = .83;
    entries[2].properties.entries.insert(entries[2].properties.entries.begin(), {0x3U,.41F});
    f.check(f.plan(entries), "rotated opacity");
    entries[2].properties.entries.push_back({0x102U,semantic::SketchStyleV1{1,157,1.5,true}});
    f.check(f.plan(entries), "sketch");
    std::swap(entries[2], entries[11]);
    f.check(f.plan(entries), "order");
    entries.erase(entries.begin() + 6);
    f.check(f.plan(entries), "remove");
    entries.insert(entries.begin() + 12, inkLine(700));
    f.check(f.plan(entries), "mixed");
    f.check(f.plan(entries), "mixed hit");
    semantic::SweptCircleMask mask;
    mask.segments.push_back({{{112,40},9},{{112,105},9},{112,61},{112,83}});
    entries[12].erase_masks.push_back({id(721), mask});
    f.check(f.plan(entries), "partial erase between groups");
    f.check(f.plan(entries), "masked ink hit");
    entries[12].erase_masks.clear();
    f.check(f.plan(entries), "undo partial erase");
    std::swap(entries[12], entries[21]);
    f.check(f.plan(entries), "ink order");
    f.check(f.plan(entries), "active selection", entries[15].id);
    f.check(f.plan(entries, {}, true), "dark background and paint");
}
void content() {
    Fixture f;
    auto entries = shapes(8);
    entries[1] = object(101, Kind::kRichText, label(2011, "One"), 27, 55);
    entries[2] = object(102, Kind::kSticky, semantic::StickyContent{68,53}, 120, 46);
    entries[3] = object(103, Kind::kConnector, semantic::ConnectorContent{
        {semantic::FreePointEndpoint{{20,112}}},{semantic::FreePointEndpoint{{311,132}}}}, 0, 0);
    entries[3].properties.entries = {{0x201U,semantic::ConnectorDecorationValue::kArrow}};
    semantic::ImageContent image;
    image.resource_id = semantic::ResourceId{id(87001)};
    image.width = 90; image.height = 33; image.intrinsic_width = 1; image.intrinsic_height = 1;
    entries[4] = object(104, Kind::kImage, image, 205, 53);
    entries[5] = object(105, Kind::kSection, semantic::SectionContent{{0,0,180,130},"",4,16}, 165, 91);
    entries.push_back(object(108, Kind::kTable, table(4,6), 16, 146));
    const auto initial = f.plan(entries);
    f.check(initial, "content");
    f.check(initial, "content hit");
    require(f.cache.objectPixels.hits == 2, "table and mixed object hit");
    entries[1].content = label(2011, "Changed");
    f.check(f.plan(entries), "text edit");
    std::get<semantic::ConnectorContent>(entries[3].content).end = {semantic::FreePointEndpoint{{265,70}}};
    f.check(f.plan(entries), "route edit");
    auto& route = std::get<semantic::ConnectorContent>(entries[3].content);
    route.start = {semantic::AttachedEndpoint{entries[0].id, semantic::StablePortAnchor{2}}};
    f.check(f.plan(entries), "bind endpoint");
    entries[0].transform.ty += 47;
    f.check(f.plan(entries), "bound endpoint moved");
    f.check(f.plan(entries), "editing text", entries[1].id);
    f.check(f.plan(entries), "editing finished");
    f.resources.markMissing(id(87001));
    f.check(f.plan(entries), "missing image");
    f.resources.publish(id(87001), load(G47_IMAGE_FIXTURE));
    f.check(f.plan(entries), "resolved image");
    auto& data = std::get<semantic::TableContent>(entries.back().content);
    data.cells[8].text = label(15555, "AAA");
    data.cells[8].text.layout = semantic::RichTextLayout{34};
    data.cells[4].fill = {.1F,.7F,.2F,.9F};
    f.check(f.plan(entries), "cell edit");
    const auto direct = f.cache.work.directGroups;
    f.check(f.plan(entries, {}, false, true), "editing cell");
    require(f.cache.work.directGroups > direct, "active cell must bypass retained pixels");
    f.check(f.plan(entries), "cell edit finished");
    data = table(3,5);
    f.check(f.plan(entries), "remove row and column");
    f.check(f.plan(entries), "table hit after edit");
}

void deviceAndBudget() {
    Fixture f;
    auto entries = shapes(32);
    f.check(f.plan(entries), "initial");
    auto builds = f.cache.objectPixels.builds;
    f.check(f.plan(entries, {1,0,0,1,5,7}), "integer pan");
    require(f.cache.objectPixels.builds == builds, "integer pan should hit");
    f.check(f.plan(entries, {1,0,0,1,5.5,7}), "fractional pan");
    require(f.cache.objectPixels.builds > builds, "fractional pan must refresh");
    builds = f.cache.objectPixels.builds;
    f.check(f.plan(entries, {1.25,0,0,1.25,-40,-15}), "zoom and crop");
    require(f.cache.objectPixels.builds == builds, "moving zoom should draw directly");
    f.check(f.plan(entries, {1.25,0,0,1.25,-40,-15}), "settled zoom");
    require(f.cache.objectPixels.builds > builds, "settled zoom must refresh");
    f.check(f.plan(entries, {1.25,0,0,1.25,-20,-15}), "newly exposed edge");
    f.resize(3);
    const auto high = f.plan(entries);
    f.check(high, "DPR 3");
    f.check(high, "DPR 3 hit");
    for (auto& o : entries) o.transform.tx += 120000;
    f.check(f.plan(entries, {1,0,0,1,-120000,0}), "DPR 3 distant origin");
    entries = shapes(32);
    f.cache.clear();
    require(f.cache.objectPixels.bytes == 0 && f.cache.budget->used() == 0, "clear leases");
    f.resize(1);
    f.cache.options.maxEntries = 1;
    const auto full = f.plan(shapes(64));
    const auto range = [&](std::size_t begin) {
        f.cache.begin(full, &f, *f.surface, 1);
        internal::drawValidatedReferenceRangeToSkCanvas(*f.surface->getCanvas(), full, begin,
            begin + 32, &f.images, &f.text, true, &f.cache);
    };
    range(0);
    const auto evictions = f.cache.objectPixels.evictions;
    const auto hits = f.cache.objectPixels.hits;
    range(32);
    range(32);
    require(f.cache.objectPixels.evictions == evictions + 1 && f.cache.objectPixels.hits == hits + 1 &&
            f.cache.objectPixels.bytes <= f.cache.options.maxBytes, "LRU eviction and reuse");
    f.cache.clear();
    const auto epoch = f.cache.budget->beginGpuEpoch();
    require(bool(epoch), "epoch");
    f.check(f.plan(entries), "leased");
    require(f.cache.budget->endGpuEpoch(*epoch), "end epoch");
    f.cache.clear();
    require(f.cache.budget->snapshot(resources::ResourceClass::kRaster).pendingRelease > 0, "early release");
    require(f.cache.budget->completeGpuEpoch(*epoch) && !f.cache.budget->used(), "completion leaked");
    f.cache.budget = std::make_shared<resources::ResourceBudgetManager>(resources::BudgetLimits{4096,512*1024});
    f.check(f.plan(entries), "optional denial");
    require(!f.cache.objectPixels.bytes && f.cache.objectPixels.denials, "optional soft limit bypassed");
}
} // namespace
int main() {
    imageLifetimeAndPan();
    edits();
    content();
    deviceAndBudget();
}
