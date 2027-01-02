#include "canvas/runtime/internal/runtime_composition_core.hpp"
#include "canvas/interaction/sibling_order.hpp"
#include "../../interaction/src/undoable_command.hpp"
#include "canvas/semantic/reference_object_store.hpp"
#include "canvas/semantic/applied_operation_ledger.hpp"
#include "canvas/text/text_layout.hpp"
#include "canvas/scene/hierarchy_geometry.hpp"
#include "host_font_resources.hpp"
#include "../../semantic/src/g1_08_indexed_access_probe_internal.hpp"

#include <filesystem>
#include <fstream>
#include <cmath>
#include <limits>
#include <gtest/gtest.h>
#include <iterator>
#include <chrono>
#include <thread>
namespace canvas::ink_playground {
class InkPlaygroundHistoryTestAccess {
 public:
    static auto& layout(interaction::CanvasEditingRuntime& runtime) { return *runtime.textLayoutService_; }
};
}

using namespace canvas;
namespace {
struct Host {
    runtime::RuntimeCompositionCore runtime;
    runtime::RuntimeFacade& facade = runtime.controlFacade();
    std::uint64_t request = 0;
    explicit Host(bool hostFont = false, const std::filesystem::path& catalogRoot = FC02_FONT_CATALOG_ROOT,
                  const std::filesystem::path& notoPath = FC02_HOST_FONT) {
        if (!runtime.open() || !runtime.bindSurface(256, 256))
            throw std::runtime_error("bind");
        if (hostFont) {
            if (!platform::bindHostTextFonts(runtime, notoPath, catalogRoot))
                throw std::runtime_error("host font");
            return;
        }
        semantic::ResourceManifest manifest;
        semantic::ResourceManifestEntry font;
        font.resource_id = semantic::ResourceId{foundation::ObjectId::fromUint64(500)};
        font.resource_kind = semantic::ResourceKind::kFont;
        font.resource_revision = 1;
        font.content_hash = "sha256:" + std::string(text::kRobotoSha256);
        font.decode_version = 1;
        font.layout_version = 1;
        font.metadata = {8, 1, 16, 0, 24, 1};
        std::ifstream file(FC02_LATIN_FONT, std::ios::binary);
        std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(file), {}};
        font.byte_length = bytes.size();
        manifest.entries = {font};
        if (!runtime.bindManifest(manifest, 1) ||
            !runtime.publishResource(font.resource_id.value, std::move(bytes)) ||
            !runtime.ownerPump())
            throw std::runtime_error("font");
    }
    runtime::TextReceipt intent(runtime::TextIntentKind kind) {
        runtime::TextIntent event;
        event.kind = kind;
        event.clientId = 15;
        event.requestId = ++request;
        event.target = facade.mountedCanvasTargets().front();
        event.token = facade.readTextEditor().token;
        event.viewX = 20;
        event.viewY = 30;
        auto r = facade.submitTextIntent(event);
        if (r.status != runtime::TextStatus::kQueued)
            return r;
        (void)runtime.ownerPump();
        return *facade.textIntentReceipt(15, request);
    }
    runtime::TextReceipt input(runtime::TextInputKind kind, std::u16string text = {}) {
        const auto s = facade.readTextEditor();
        runtime::TextInputEvent event;
        event.token = s.token;
        event.sequence = s.nextInputSequence;
        event.kind = kind;
        event.text = std::move(text);
        event.range = s.composition ? s.replacement : s.selection;
        event.composition = kind == runtime::TextInputKind::kBegin ? 1 : s.composition;
        event.finishEffect =
            kind == runtime::TextInputKind::kCommit || kind == runtime::TextInputKind::kFinishFailed
                ? s.finishEffect
                : 0;
        auto r = facade.submitTextInput(event);
        if (r.status != runtime::TextStatus::kQueued)
            return r;
        (void)runtime.ownerPump();
        return *facade.textInputReceipt(event.token, event.sequence);
    }
};
TEST(FC02TextResources, ImportPreservesLayoutAndFontRebindingRetiresIt) {
    Host h;
    auto& service = ink_playground::InkPlaygroundHistoryTestAccess::layout(h.runtime.qualificationRuntime());
    const auto object = foundation::ObjectId::fromUint64(510);
    semantic::TextStyle style;
    style.font_resource_id = semantic::ResourceId{foundation::ObjectId::fromUint64(500)};
    style.font_size = 16;
    style.weight = 400;
    style.color = {0, 0, 0, 1};
    semantic::Paragraph paragraph;
    paragraph.id = foundation::ObjectId::fromUint64(511);
    paragraph.style.alignment = semantic::ParagraphAlignment::kLeft;
    paragraph.style.line_height = 1.2;
    paragraph.runs = {{"cached image caption", style}};
    semantic::RichTextContent caption;
    caption.document.paragraphs = {paragraph};
    const auto initial = service.resolve(object, caption);
    ASSERT_TRUE(initial && !initial->fonts.empty());
    const auto before = service.metrics();
    runtime::ImageImportRequest request;
    request.bytes = {137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,1,0,0,0,1,
        8,4,0,0,0,181,28,12,2,0,0,0,11,73,68,65,84,120,218,99,100,248,15,
        0,1,5,1,1,39,24,227,102,0,0,0,0,73,69,78,68,174,66,96,130};
    ASSERT_EQ(h.facade.importImage(request).state, runtime::ImageCommandState::kApplied);
    ASSERT_EQ(h.facade.importImage(request).state, runtime::ImageCommandState::kApplied);
    EXPECT_EQ(service.resolve(object, caption), initial);
    EXPECT_EQ(service.metrics().fontClears, before.fontClears);
    EXPECT_EQ(service.metrics().fontMaterializations, before.fontMaterializations);
    EXPECT_EQ(service.metrics().objectLayouts, before.objectLayouts);
    auto manifest = h.runtime.resources().manifest;
    std::erase_if(manifest.entries, [](const auto& entry) {
        return entry.resource_kind == semantic::ResourceKind::kFont;
    });
    ++manifest.manifest_revision;
    ASSERT_TRUE(h.runtime.bindManifest(manifest, 2));
    EXPECT_NE(service.resolve(object, caption), initial);
    EXPECT_GT(service.metrics().fontClears, before.fontClears);
}

semantic::ObjectRecord labelShape(unsigned kind = 1) {
    semantic::ObjectRecord record;
    record.id = foundation::ObjectId::fromUint64(811);
    record.kind = semantic::ObjectKind::kShape;
    record.kind_version = kind == 3 ? 2 : 1;
    record.content = semantic::ShapeContent{kind, 200, 120};
    record.placement.order_key = semantic::OrderKey({1});
    record.transform.tx = 20;
    record.transform.ty = 30;
    return record;
}
void seedShape(Host& h, const semantic::ObjectRecord& shape) {
    const semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(812)},
        semantic::DocumentId{foundation::ObjectId::fromUint64(1)}, 1, 1,
        semantic::InsertObjectsOp{{shape}}};
    ASSERT_EQ(h.runtime.applyExternalOperation(seed, semantic::ApplySource::kRemoteSync).disposition,
              semantic::ApplyDisposition::kApplied);
    runtime::CanvasControlRequest tool;
    tool.clientId = 86; tool.requestId = 1;
    tool.target = h.facade.mountedCanvasTargets().front();
    tool.payload.kind = runtime::CanvasControlPayloadKind::kSelectTool;
    tool.payload.tool = runtime::CanvasToolKind::kText;
    ASSERT_EQ(h.facade.submitCanvasControl(tool).state, runtime::ProductControlState::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
}
void seedSticky(Host& h, const semantic::ObjectRecord& sticky) {
    const semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(812)} ,
        semantic::DocumentId{foundation::ObjectId::fromUint64(1)}, 1, 1,
        semantic::InsertObjectsOp{{sticky}}};
    ASSERT_EQ(h.runtime.applyExternalOperation(seed, semantic::ApplySource::kRemoteSync).disposition,
              semantic::ApplyDisposition::kApplied);
    runtime::CanvasControlRequest tool;
    tool.clientId = 86; tool.requestId = 1;
    tool.target = h.facade.mountedCanvasTargets().front();
    tool.payload.kind = runtime::CanvasControlPayloadKind::kSelectTool;
    tool.payload.tool = runtime::CanvasToolKind::kText;
    ASSERT_EQ(h.facade.submitCanvasControl(tool).state, runtime::ProductControlState::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
}
TEST(FC02ShapeLabel, EmptyCaretStartsInsideAllThreeShapeCenters) {
    for (unsigned kind : {1U, 2U, 3U}) {
        SCOPED_TRACE(kind);
        Host h(true); seedShape(h, labelShape(kind));
        runtime::TextIntent edit;
        edit.clientId = 15; edit.requestId = ++h.request;
        edit.target = h.facade.mountedCanvasTargets().front();
        edit.kind = runtime::TextIntentKind::kEditAtPoint;
        edit.viewX = 120; edit.viewY = 90;
        ASSERT_EQ(h.facade.submitTextIntent(edit).status, runtime::TextStatus::kQueued);
        ASSERT_TRUE(h.runtime.ownerPump());
        ASSERT_EQ(h.facade.textIntentReceipt(15, h.request)->status, runtime::TextStatus::kApplied);
        const auto caret = h.facade.readTextGeometry();
        ASSERT_TRUE(caret.available);
        EXPECT_NEAR(caret.caret[0], 120, 2);
        EXPECT_GT(caret.caret[1], 65);
        if (kind == 3U) {
            EXPECT_GT(caret.caret[1], 100);
            EXPECT_LT(caret.caret[5], 142);
        } else EXPECT_LT(caret.caret[5], 125);
        for (unsigned line = 0; line < 7; ++line)
            ASSERT_EQ(h.intent(runtime::TextIntentKind::kInsertParagraph).status, runtime::TextStatus::kObserved);
        const auto lastBlank = h.facade.readTextGeometry();
        ASSERT_TRUE(lastBlank.available);
        EXPECT_NEAR(lastBlank.caret[0], 120, 0.5F);
        EXPECT_LE(lastBlank.caret[5], 150.0F);
        EXPECT_EQ(h.runtime.semanticObjectCount(), 1U);
        EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(), 0U);
    }
}
TEST(FC02StickyLabel, TypingKeepsSizeUntilSelectedExpand) {
    Host h(true);
    semantic::ObjectRecord record;
    record.id = foundation::ObjectId::fromUint64(901);
    record.kind = semantic::ObjectKind::kSticky;
    record.kind_version = 1;
    record.placement.order_key = semantic::OrderKey({1});
    record.transform.tx = 20;
    record.transform.ty = 100;
    record.content = semantic::StickyContent{48, 48};
    seedSticky(h, record);
    runtime::TextIntent edit;
    edit.clientId = 15; edit.requestId = ++h.request;
    edit.target = h.facade.mountedCanvasTargets().front();
    edit.kind = runtime::TextIntentKind::kEditAtPoint;
    edit.object = record.id; edit.viewX = 32; edit.viewY = 112;
    ASSERT_EQ(h.facade.submitTextIntent(edit).status, runtime::TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_EQ(h.facade.textIntentReceipt(15, h.request)->status, runtime::TextStatus::kApplied);
    const auto before = *h.runtime.qualificationRuntime().qualificationObjectRecord(record.id);
    ASSERT_EQ(h.input(runtime::TextInputKind::kReplace, u"A\nB\nC\nD\nE\nF").status,
              runtime::TextStatus::kApplied);
    const auto* after = h.runtime.qualificationRuntime().qualificationObjectRecord(record.id);
    ASSERT_NE(after, nullptr);
    const auto& grown = std::get<semantic::StickyContent>(after->content);
    const auto& original = std::get<semantic::StickyContent>(before.content);
    EXPECT_EQ(grown.width, grown.height);
    EXPECT_EQ(grown.width, original.width);
    EXPECT_EQ(after->transform.ty, before.transform.ty);
    EXPECT_DOUBLE_EQ(after->transform.ty, before.transform.ty);
    const auto geometry = h.facade.readTextGeometry();
    ASSERT_TRUE(geometry.available);
    EXPECT_GE(geometry.caret[1], after->transform.ty);
    EXPECT_LE(geometry.caret[5], after->transform.ty + grown.height);
}
TEST(FC02TemplateDefaults, NewTextAndStickyColorAreIndependent) {
    Host h(true);
    auto defaults=h.facade.readTextCreationDefaults();
    defaults.color={1,1,1,1}; defaults.fontSize=24;
    defaults.stickyColor=std::array<float,4>{0.1F,0.2F,0.3F,1};
    ASSERT_EQ(h.facade.setTextCreationDefaults(defaults),runtime::TextStatus::kObserved);
    auto invalid=defaults; invalid.fontSize=-1;
    EXPECT_NE(h.facade.setTextCreationDefaults(invalid),runtime::TextStatus::kObserved);
    EXPECT_EQ(h.facade.readTextCreationDefaults(),defaults);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kCreate).status,runtime::TextStatus::kApplied);
    auto text=h.facade.readTextEditor(); ASSERT_TRUE(text.format.fontSize); EXPECT_DOUBLE_EQ(*text.format.fontSize,24);
    ASSERT_TRUE(text.format.color); EXPECT_EQ(*text.format.color,defaults.color); EXPECT_DOUBLE_EQ(text.width,320);
    ASSERT_EQ(h.input(runtime::TextInputKind::kReplace,u"Text").status,runtime::TextStatus::kApplied);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kFinish).status,runtime::TextStatus::kApplied);
    semantic::ObjectRecord sticky; sticky.id=foundation::ObjectId::fromUint64(1901);
    sticky.kind=semantic::ObjectKind::kSticky; sticky.kind_version=1;
    sticky.placement.order_key=semantic::OrderKey({1}); sticky.transform.tx=20; sticky.transform.ty=100;
    sticky.content=semantic::StickyContent{200,200}; seedSticky(h,sticky);
    runtime::TextIntent edit; edit.clientId=15; edit.requestId=++h.request;
    edit.target=h.facade.mountedCanvasTargets().front(); edit.kind=runtime::TextIntentKind::kEditAtPoint;
    edit.object=sticky.id; edit.viewX=32; edit.viewY=112;
    ASSERT_EQ(h.facade.submitTextIntent(edit).status,runtime::TextStatus::kQueued); ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_EQ(h.facade.textIntentReceipt(15,h.request)->status,runtime::TextStatus::kApplied);
    text=h.facade.readTextEditor(); ASSERT_TRUE(text.format.color); EXPECT_EQ(*text.format.color,*defaults.stickyColor);
}
TEST(FC02TemplateDefaults, InitialBackgroundKeepsFirstEditAsFirstUndo) {
    Host h(true); auto& editor=h.runtime.qualificationRuntime();
    foundation::DocumentBackground background; background.mode=foundation::BackgroundMode::kGrid;
    background.color={0.9F,0.95F,1,1}; background.patternColor={0.5F,0.6F,0.7F,1};
    ASSERT_TRUE(editor.initializeDocumentBackground(background));
    EXPECT_EQ(h.facade.readBackground(),background);
    EXPECT_FALSE(h.facade.readRuntimeState().history.canUndo);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kCreate).status,runtime::TextStatus::kApplied);
    ASSERT_EQ(h.input(runtime::TextInputKind::kReplace,u"Test").status,runtime::TextStatus::kApplied);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kFinish).status,runtime::TextStatus::kApplied);
    runtime::CanvasControlRequest undo; undo.clientId=1902;undo.requestId=1;
    undo.target=h.facade.mountedCanvasTargets().front(); undo.payload.kind=runtime::CanvasControlPayloadKind::kUndo;
    ASSERT_EQ(h.facade.submitCanvasControl(undo).state,runtime::ProductControlState::kQueued); ASSERT_TRUE(h.runtime.ownerPump());
    EXPECT_EQ(h.runtime.semanticObjectCount(),0U); EXPECT_EQ(h.facade.readBackground(),background);
    EXPECT_FALSE(editor.initializeDocumentBackground(background));
}
TEST(FC02StickyLabel, LongUnbrokenTextWrapsBeforeSquareExpansion) {
    Host h(true);
    semantic::ObjectRecord record;
    record.id = foundation::ObjectId::fromUint64(902);
    record.kind = semantic::ObjectKind::kSticky;
    record.kind_version = 1;
    record.placement.order_key = semantic::OrderKey({1});
    record.transform.tx = 20;
    record.transform.ty = 100;
    record.content = semantic::StickyContent{96, 96};
    seedSticky(h, record);
    runtime::TextIntent edit;
    edit.clientId = 15; edit.requestId = ++h.request;
    edit.target = h.facade.mountedCanvasTargets().front();
    edit.kind = runtime::TextIntentKind::kEditAtPoint;
    edit.object = record.id; edit.viewX = 32; edit.viewY = 112;
    ASSERT_EQ(h.facade.submitTextIntent(edit).status, runtime::TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_EQ(h.facade.textIntentReceipt(15, h.request)->status, runtime::TextStatus::kApplied);
    std::u16string digits(160, u'2');
    ASSERT_EQ(h.input(runtime::TextInputKind::kReplace, digits).status,
              runtime::TextStatus::kApplied);
    const auto* after = h.runtime.qualificationRuntime().qualificationObjectRecord(record.id);
    ASSERT_NE(after, nullptr);
    const auto& sticky = std::get<semantic::StickyContent>(after->content);
    EXPECT_EQ(sticky.width, sticky.height);
    EXPECT_EQ(sticky.height, 96.0);
    EXPECT_LT(sticky.height, 4096.0);
    EXPECT_TRUE(h.facade.readTextGeometry().available);
    const auto geometry = h.facade.readTextGeometry();
    ASSERT_TRUE(geometry.available);
    EXPECT_LE(geometry.caret[2], after->transform.tx + sticky.width);
    EXPECT_LE(geometry.caret[5], after->transform.ty + sticky.height);
}
TEST(FC02StickyLabel, SelectedExpandButtonCommitsSquareGrowth) {
    Host h(true);
    semantic::ObjectRecord record;
    record.id = foundation::ObjectId::fromUint64(903);
    record.kind = semantic::ObjectKind::kSticky;
    record.kind_version = 1;
    record.placement.order_key = semantic::OrderKey({1});
    record.transform.tx = 20;
    record.transform.ty = 40;
    record.content = semantic::StickyContent{48, 48};
    seedSticky(h, record);
    runtime::TextIntent edit;
    edit.clientId = 15; edit.requestId = ++h.request;
    edit.target = h.facade.mountedCanvasTargets().front();
    edit.kind = runtime::TextIntentKind::kEditAtPoint;
    edit.object = record.id; edit.viewX = 32; edit.viewY = 52;
    ASSERT_EQ(h.facade.submitTextIntent(edit).status, runtime::TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_EQ(h.facade.textIntentReceipt(15, h.request)->status, runtime::TextStatus::kApplied);
    ASSERT_EQ(h.input(runtime::TextInputKind::kReplace, u"A\nB\nC\nD\nE\nF").status,
              runtime::TextStatus::kApplied);
    ASSERT_TRUE(h.runtime.qualificationRuntime().setSelectionMode(true));
    ASSERT_TRUE(h.runtime.qualificationRuntime().selectAtViewPoint(32, 52));
    ASSERT_EQ(h.runtime.qualificationRuntime().selectedPrimaryObject(), record.id);
    ASSERT_TRUE(h.runtime.registerSource(86));
    input::PlatformPointerBatch batch;
    // Sticky is at (20,40) with a 48x48 local box.  The rendered affordance
    // occupies the inset bottom-left corner; click its center rather than
    // relying on the inclusive outer edge of the hit rectangle.
    batch.samples.push_back({86, 1, 1, 1000, 40, 68, 0, 0, 0, {}, {},
        input::SampleProvenance::kConfirmedCurrent, input::PointerPhase::kDown});
    ASSERT_TRUE(h.runtime.submit(batch));
    const auto* after = h.runtime.qualificationRuntime().qualificationObjectRecord(record.id);
    ASSERT_NE(after, nullptr);
    const auto& sticky = std::get<semantic::StickyContent>(after->content);
    EXPECT_GT(sticky.width, 48.0);
    EXPECT_EQ(sticky.width, sticky.height);
    // First input inserts the lazy child with its text in one operation;
    // the explicit square expansion is the second operation.
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(), 2U);
}
TEST(FC02StickyLabel, SelectedExpandButtonGrowsForHorizontalOverflow) {
    Host h(true);
    semantic::ObjectRecord record;
    record.id = foundation::ObjectId::fromUint64(904);
    record.kind = semantic::ObjectKind::kSticky;
    record.kind_version = 1;
    record.placement.order_key = semantic::OrderKey({1});
    record.transform.tx = 20;
    record.transform.ty = 40;
    record.content = semantic::StickyContent{200, 200};
    seedSticky(h, record);
    runtime::TextIntent edit;
    edit.clientId = 15; edit.requestId = ++h.request;
    edit.target = h.facade.mountedCanvasTargets().front();
    edit.kind = runtime::TextIntentKind::kEditAtPoint;
    edit.object = record.id; edit.viewX = 32; edit.viewY = 52;
    ASSERT_EQ(h.facade.submitTextIntent(edit).status, runtime::TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_EQ(h.facade.textIntentReceipt(15, h.request)->status, runtime::TextStatus::kApplied);
    ASSERT_EQ(h.input(runtime::TextInputKind::kReplace,
                      std::u16string(300, u'W')).status,
              runtime::TextStatus::kApplied);
    ASSERT_TRUE(h.runtime.qualificationRuntime().setSelectionMode(true));
    ASSERT_TRUE(h.runtime.qualificationRuntime().selectAtViewPoint(32, 52));
    ASSERT_EQ(h.runtime.qualificationRuntime().selectedPrimaryObject(), record.id);
    ASSERT_TRUE(h.runtime.registerSource(86));
    input::PlatformPointerBatch batch;
    batch.samples.push_back({86, 1, 1, 1000, 40, 220, 0, 0, 0, {}, {},
        input::SampleProvenance::kConfirmedCurrent, input::PointerPhase::kDown});
    ASSERT_TRUE(h.runtime.submit(batch));
    const auto* after = h.runtime.qualificationRuntime().qualificationObjectRecord(record.id);
    ASSERT_NE(after, nullptr);
    const auto& sticky = std::get<semantic::StickyContent>(after->content);
    EXPECT_GT(sticky.width, 200.0);
    EXPECT_EQ(sticky.width, sticky.height);
}
TEST(FC02StickyLabel, WrappedTextThatFitsDoesNotShowExpand) {
    runtime::MemoryResourceProvider resources;
    const semantic::ResourceId font{foundation::ObjectId::fromUint64(0xFC0202)};
    std::ifstream file(FC02_HOST_FONT, std::ios::binary);
    resources.publish(font.value, {std::istreambuf_iterator<char>(file), {}});
    text::RichTextLayoutService service(resources, {300, 1});
    service.registerFont({font, std::string(platform::kHostTextFontSha256), 0});
    semantic::TextStyle style{font, 16, 400, false, false, {0, 0, 0, 1}};
    semantic::RichTextContent label;
    label.document.paragraphs = {{foundation::ObjectId::fromUint64(905),
        {semantic::ParagraphAlignment::kLeft, 1, 0, 0},
        {{"878787878787878787878787878787 878787878787", style}}}};
    const semantic::StickyContent sticky{200, 200};
    const auto layout = service.resolveStickyLabel(
        foundation::ObjectId::fromUint64(905), label, sticky, false);
    ASSERT_TRUE(layout->diagnostics.empty());
    EXPECT_FALSE(layout->overflow);
    EXPECT_GT(layout->lines.size(), 1U);
    EXPECT_LE(layout->localBounds.bottom, 188.0F);
}
TEST(FC02StickyLabel, SelectedExpandAfterManualScaleUsesVisibleButton) {
    Host h(true);
    semantic::ObjectRecord record;
    record.id = foundation::ObjectId::fromUint64(906);
    record.kind = semantic::ObjectKind::kSticky;
    record.kind_version = 1;
    record.placement.order_key = semantic::OrderKey({1});
    record.transform.tx = 20;
    record.transform.ty = 40;
    // Equivalent to manually shrinking a 200x200 Sticky to half size: the
    // canonical content size stays fixed while the transform carries the
    // visible scale.
    record.transform.a = 0.5;
    record.transform.d = 0.5;
    record.content = semantic::StickyContent{200, 200};
    seedSticky(h, record);
    runtime::TextIntent edit;
    edit.clientId = 15; edit.requestId = ++h.request;
    edit.target = h.facade.mountedCanvasTargets().front();
    edit.kind = runtime::TextIntentKind::kEditAtPoint;
    edit.object = record.id; edit.viewX = 35; edit.viewY = 55;
    ASSERT_EQ(h.facade.submitTextIntent(edit).status, runtime::TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_EQ(h.facade.textIntentReceipt(15, h.request)->status, runtime::TextStatus::kApplied);
    ASSERT_EQ(h.input(runtime::TextInputKind::kReplace, std::u16string(300, u'W')).status,
              runtime::TextStatus::kApplied);
    ASSERT_TRUE(h.runtime.qualificationRuntime().setSelectionMode(true));
    ASSERT_TRUE(h.runtime.qualificationRuntime().selectAtViewPoint(35, 55));
    ASSERT_EQ(h.runtime.qualificationRuntime().selectedPrimaryObject(), record.id);
    ASSERT_TRUE(h.runtime.registerSource(86));
    input::PlatformPointerBatch batch;
    // The renderer applies the inverse label scale inside the Sticky
    // transform. The visible button therefore lands at world center (40,120)
    // for this 0.5-scaled 200px Sticky, not at the canonical local midpoint.
    batch.samples.push_back({86, 1, 1, 1000, 40, 120, 0, 0, 0, {}, {},
        input::SampleProvenance::kConfirmedCurrent, input::PointerPhase::kDown});
    ASSERT_TRUE(h.runtime.submit(batch));
    const auto* after = h.runtime.qualificationRuntime().qualificationObjectRecord(record.id);
    ASSERT_NE(after, nullptr);
    const auto& sticky = std::get<semantic::StickyContent>(after->content);
    EXPECT_GT(sticky.width, 200.0);
    EXPECT_EQ(sticky.width, sticky.height);
}
TEST(FC02ShapeLabel, PointerEntryKeepsItsSessionAndExplicitReentryRemainsBusy) {
    Host h(true); seedShape(h, labelShape());
    runtime::TextIntent edit;
    edit.clientId = 15; edit.requestId = ++h.request;
    edit.target = h.facade.mountedCanvasTargets().front();
    edit.kind = runtime::TextIntentKind::kEditAtPoint; edit.viewX = 120; edit.viewY = 90;
    ASSERT_EQ(h.facade.submitTextIntent(edit).status, runtime::TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_EQ(h.input(runtime::TextInputKind::kReplace, u"existing label").status, runtime::TextStatus::kApplied);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kFinish).status, runtime::TextStatus::kApplied);
    const auto operations = h.runtime.qualificationRuntime().submittedOperationCount();
    ASSERT_TRUE(h.runtime.registerSource(86));
    for (auto phase : {input::PointerPhase::kDown, input::PointerPhase::kUp}) {
        input::PlatformPointerBatch batch;
        const auto seq = phase == input::PointerPhase::kDown ? 1U : 2U;
        batch.samples.push_back({86, 1, seq, seq * 1000, 120, 90, 0, 0, 0, {}, {},
            input::SampleProvenance::kConfirmedCurrent, phase});
        ASSERT_TRUE(h.runtime.submit(batch));
    }
    ASSERT_EQ(h.facade.readTextEditor().phase,runtime::TextPhase::kEditing);
    const auto session=h.facade.readTextEditor().token.session;
    edit.requestId = ++h.request;
    ASSERT_EQ(h.facade.submitTextIntent(edit).status, runtime::TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    EXPECT_EQ(h.facade.textIntentReceipt(15, h.request)->status, runtime::TextStatus::kBusy);
    EXPECT_EQ(h.facade.readTextEditor().token.session,session);
    EXPECT_EQ(h.facade.readTextEditor().token.object, labelShape().id);
    EXPECT_EQ(h.facade.readTextEditor().projection, u"existing label");
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(), operations);
}
TEST(FC02ShapeLabel, ReenterUsesTheClickedGlyphAndPointerCanMoveCaret) {
    Host h(true); seedShape(h, labelShape());
    runtime::TextIntent edit;
    edit.clientId=15; edit.requestId=++h.request;
    edit.target=h.facade.mountedCanvasTargets().front();
    edit.kind=runtime::TextIntentKind::kEditAtPoint; edit.viewX=120; edit.viewY=90;
    ASSERT_EQ(h.facade.submitTextIntent(edit).status,runtime::TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_EQ(h.input(runtime::TextInputKind::kReplace,u"Hello Axiom").status,runtime::TextStatus::kApplied);
    const auto end=h.facade.readTextGeometry(); ASSERT_TRUE(end.available);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kFinish).status,runtime::TextStatus::kApplied);
    edit.requestId=++h.request; edit.viewX=end.caret[0]+2; edit.viewY=(end.caret[1]+end.caret[5])*0.5F;
    ASSERT_EQ(h.facade.submitTextIntent(edit).status,runtime::TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    EXPECT_EQ(h.facade.readTextEditor().selection,(runtime::TextRange{11,0}));
    ASSERT_TRUE(h.runtime.registerSource(86));
    const auto click=[&](std::uint64_t seq,float x) {
        for(auto phase:{input::PointerPhase::kDown,input::PointerPhase::kUp}) {
            input::PlatformPointerBatch batch;
            batch.samples.push_back({86,1,seq,seq*1000,x,edit.viewY,0,0,0,{},{},
                input::SampleProvenance::kConfirmedCurrent,phase});
            EXPECT_TRUE(h.runtime.submit(batch)); ++seq;
        }
    };
    click(1,70); EXPECT_EQ(h.facade.readTextEditor().selection,(runtime::TextRange{0,0}));
    click(3,edit.viewX); EXPECT_EQ(h.facade.readTextEditor().selection,(runtime::TextRange{11,0}));
    EXPECT_EQ(h.facade.readTextEditor().phase,runtime::TextPhase::kEditing);
}
TEST(FC02ShapeLabel, OutsideDownFinishesWithoutCreatingAnotherDraft) {
    for(bool composing:{false,true}) {
        SCOPED_TRACE(composing);
        Host h(true); seedShape(h,labelShape());
        runtime::TextIntent edit;
        edit.clientId=15;edit.requestId=++h.request;edit.target=h.facade.mountedCanvasTargets().front();
        edit.kind=runtime::TextIntentKind::kEditAtPoint;edit.viewX=120;edit.viewY=90;
        ASSERT_EQ(h.facade.submitTextIntent(edit).status,runtime::TextStatus::kQueued);
        ASSERT_TRUE(h.runtime.ownerPump());
        ASSERT_EQ(h.input(runtime::TextInputKind::kReplace,u"Confirmed").status,runtime::TextStatus::kApplied);
        if(composing) {
            ASSERT_EQ(h.input(runtime::TextInputKind::kBegin).status,runtime::TextStatus::kObserved);
            ASSERT_EQ(h.input(runtime::TextInputKind::kUpdate,u"preedit").status,runtime::TextStatus::kObserved);
        }
        const auto operations=h.runtime.qualificationRuntime().submittedOperationCount();
        ASSERT_TRUE(h.runtime.registerSource(86));
        for(auto phase:{input::PointerPhase::kDown,input::PointerPhase::kUp}) {
            const auto seq=phase==input::PointerPhase::kDown?1U:2U;
            input::PlatformPointerBatch batch;
            batch.samples.push_back({86,1,seq,seq*1000,250,240,0,0,0,{},{},
                input::SampleProvenance::kConfirmedCurrent,phase});
            ASSERT_TRUE(h.runtime.submit(batch));
        }
        const auto state=h.facade.readTextEditor();
        if(composing) {
            EXPECT_EQ(state.phase,runtime::TextPhase::kFinishing);
            EXPECT_NE(state.finishEffect,0U);
            EXPECT_EQ(state.projection,u"Confirmed");
            EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(),operations);
            ASSERT_EQ(h.input(runtime::TextInputKind::kCommit,u"native result").status,runtime::TextStatus::kApplied);
        }
        EXPECT_EQ(h.facade.readTextEditor().phase,runtime::TextPhase::kClosed);
        EXPECT_EQ(h.runtime.semanticObjectCount(),1U);
        EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(),operations+(composing?1:0));
    }
}
TEST(FC02ShapeLabel, FirstShapeLabelTextDefaultsToCenteredParagraph) {
    Host h(true); seedShape(h, labelShape());
    runtime::TextIntent edit;
    edit.clientId = 15; edit.requestId = ++h.request;
    edit.target = h.facade.mountedCanvasTargets().front();
    edit.kind = runtime::TextIntentKind::kEditAtPoint; edit.viewX = 120; edit.viewY = 90;
    ASSERT_EQ(h.facade.submitTextIntent(edit).status, runtime::TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_EQ(h.input(runtime::TextInputKind::kReplace, u"AB").status,
              runtime::TextStatus::kApplied);
    const auto* object = h.runtime.qualificationRuntime().qualificationObjectRecord(labelShape().id);
    ASSERT_NE(object, nullptr);
    const auto* shape = std::get_if<semantic::ShapeContent>(&object->content);
    ASSERT_NE(shape, nullptr); ASSERT_TRUE(shape->label.has_value());
    ASSERT_FALSE(shape->label->document.paragraphs.empty());
    EXPECT_EQ(shape->label->document.paragraphs.front().style.alignment,
              semantic::ParagraphAlignment::kCenter);
    const auto geometry = h.facade.readTextGeometry();
    ASSERT_TRUE(geometry.available);
    EXPECT_GT(geometry.caret[0], 120.0F);
    EXPECT_LT(geometry.caret[0], 145.0F);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kInsertParagraph).status, runtime::TextStatus::kApplied);
    const auto newline = h.facade.readTextGeometry();
    ASSERT_TRUE(newline.available);
    EXPECT_NEAR(newline.caret[0], 120.0F, 0.5F);
    EXPECT_GT(newline.caret[1], geometry.caret[1]);
}

TEST(FC02ShapeLabel, TriangleAndEllipseUseInteriorLayoutGeometry) {
    runtime::MemoryResourceProvider resources;
    const semantic::ResourceId font{foundation::ObjectId::fromUint64(0xFC0202)};
    std::ifstream file(FC02_HOST_FONT, std::ios::binary);
    resources.publish(font.value, {std::istreambuf_iterator<char>(file), {}});
    text::RichTextLayoutService service(resources, {300, 1});
    service.registerFont({font, std::string(platform::kHostTextFontSha256), 0});
    semantic::TextStyle style{font, 16, 400, false, false, {0, 0, 0, 1}};
    semantic::RichTextContent label;
    label.document.paragraphs = {{foundation::ObjectId::fromUint64(818),
        {semantic::ParagraphAlignment::kCenter, 1, 0, 0},
        {{"A long label that wraps inside the shape", style}}}};
    for (const auto kind : {2U, 3U}) {
        auto record = labelShape(kind); auto& shape = std::get<semantic::ShapeContent>(record.content);
        shape.width = 200; shape.height = 120; shape.label = label; record.kind_version = 3;
        const auto layout = service.resolveShape(record.id, shape, record.transform);
        ASSERT_FALSE(layout->runs.empty());
        EXPECT_LT(layout->context.width, 0.8F * static_cast<float>(shape.width));
        EXPECT_GT(layout->labelOffsetY, kind == 3U ? 0.30F * static_cast<float>(shape.height) : 0.0F);
        // Check line corners, rather than only their centers: text clipped by
        // the sloping boundary must wrap before it reaches that boundary.
        for (const auto& line : layout->lines)
            for (const auto x : {line.bounds.left, line.bounds.right})
                for (const auto y : {line.bounds.top, line.bounds.bottom}) {
                    if (kind == 2U) {
                        const auto dx = (x - 100.0F) / 100.0F;
                        const auto dy = (y - 60.0F) / 60.0F;
                        EXPECT_LT(dx * dx + dy * dy, 1.0F);
                    } else {
                        EXPECT_GT(y, 60.0F);
                        EXPECT_LT(y, 120.0F);
                        EXPECT_LT(std::abs(x - 100.0F), y * (100.0F / 120.0F));
                    }
                }
        EXPECT_EQ(*shape.label, label) << "Derived wrapping must preserve canonical content";
        shape.label->document.paragraphs.front().runs.front().text = "AB";
        const auto shortLabel = service.resolveShape(record.id, shape, record.transform);
        ASSERT_EQ(shortLabel->lines.size(), 1U);
        const auto& line = shortLabel->lines.front().bounds;
        EXPECT_NEAR((line.left + line.right) * 0.5F, 100, 1);
        EXPECT_NEAR((line.top + line.bottom) * 0.5F, kind == 3U ? 90 : 60, 2);
        const auto caret = service.shapeEditingGeometry(record, 2, 0);
        ASSERT_TRUE(caret.available);
        EXPECT_NEAR(caret.caret.right - 1, line.right, 2);
        EXPECT_NEAR(caret.caret.top, line.top, 2);
        const auto hit = service.shapeEditingGeometry(record, 2, 0,
            foundation::WorldPoint{caret.caret.left, (caret.caret.top + caret.caret.bottom) * 0.5F});
        EXPECT_EQ(hit.hit, 2U);
        // Multiple paragraphs share the same interior height budget.
        auto& paragraphs = shape.label->document.paragraphs;
        const auto first = paragraphs.front();
        for (unsigned i = 0; i < 8; ++i) {
            auto next = first;
            next.id = foundation::ObjectId::fromUint64(820 + i);
            paragraphs.push_back(next);
        }
        const auto multi = service.resolveShape(record.id, shape, record.transform);
        EXPECT_TRUE(multi->overflow);
        EXPECT_LE(multi->localBounds.bottom, multi->labelViewport.bottom + 0.1F);
    }
}
TEST(FC02ShapeLabel, FixedTypographyPaddingEllipsisAndPlaceholderAreDerived) {
    runtime::MemoryResourceProvider resources;
    const semantic::ResourceId font{foundation::ObjectId::fromUint64(0xFC0202)};
    std::ifstream file(FC02_HOST_FONT, std::ios::binary);
    resources.publish(font.value, {std::istreambuf_iterator<char>(file), {}});
    text::RichTextLayoutService service(resources, {300, 1});
    service.registerFont({font, std::string(platform::kHostTextFontSha256), 0});
    auto record = labelShape();
    auto& shape = std::get<semantic::ShapeContent>(record.content);
    auto unselected = service.resolveShape(record.id, shape, record.transform);
    EXPECT_FALSE(unselected->placeholder);
    EXPECT_TRUE(unselected->runs.empty());
    auto placeholder = service.resolveShape(record.id, shape, record.transform, true);
    ASSERT_TRUE(placeholder->placeholder);
    EXPECT_FALSE(placeholder->runs.empty());
    EXPECT_FALSE(shape.label.has_value());
    semantic::TextStyle style{font, 16, 400, false, false, {0, 0, 0, 1}};
    semantic::RichTextContent label;
    label.layout = semantic::RichTextLayout{200};
    label.document.paragraphs = {{foundation::ObjectId::fromUint64(813),
        {semantic::ParagraphAlignment::kCenter, 1, 0, 0},
        {{"Axiom label has much more content than this small shape can display", style}}}};
    shape.label = label; shape.width = 80; shape.height = 40;
    const auto small = service.resolveShape(record.id, shape, record.transform);
    EXPECT_TRUE(small->overflow);
    EXPECT_GT(small->labelViewport.left, 0);
    EXPECT_LT(small->labelViewport.right, 80);
    EXPECT_LE(small->localBounds.bottom, 32.01F);
    ASSERT_FALSE(small->runs.empty());
    EXPECT_EQ(small->runs.front().fontSize, 16);
    record.transform.a = 2; record.transform.d = 3;
    const auto large = service.resolveShape(record.id, shape, record.transform);
    ASSERT_FALSE(large->runs.empty());
    EXPECT_FLOAT_EQ(large->runs.front().fontSize, 16);
    EXPECT_FLOAT_EQ(large->labelScaleX, 0.5F);
    EXPECT_FLOAT_EQ(large->labelScaleY, 1.0F / 3);
    EXPECT_EQ(*shape.label, label) << "Display truncation must preserve full canonical text";
    EXPECT_NE(small->digest, large->digest);
    record.transform.a = 0.5;
    record.transform.d = 0.5;
    const auto compact = service.resolveShape(record.id, shape, record.transform);
    EXPECT_TRUE(compact->overflow);
    EXPECT_FLOAT_EQ(compact->labelScaleX, 2.0F);
    EXPECT_FLOAT_EQ(compact->labelScaleY, 2.0F);
}
TEST(FC02ShapeLabel, TypingLongLabelExpandsUpwardFromTheBottomEdge) {
    runtime::MemoryResourceProvider resources;
    const semantic::ResourceId font{foundation::ObjectId::fromUint64(0xFC0202)};
    std::ifstream file(FC02_HOST_FONT, std::ios::binary);
    resources.publish(font.value, {std::istreambuf_iterator<char>(file), {}});
    text::RichTextLayoutService service(resources, {300, 1});
    service.registerFont({font, std::string(platform::kHostTextFontSha256), 0});
    for (const auto kind : {1U, 2U, 3U}) {
      for (const bool existingLabel : {false, true}) {
        SCOPED_TRACE(kind);
        SCOPED_TRACE(existingLabel);
        Host h(true);
        auto record = labelShape(kind);
        auto& shape = std::get<semantic::ShapeContent>(record.content);
        shape.width = 80; shape.height = 40;
        semantic::TextStyle style{semantic::ResourceId{foundation::ObjectId::fromUint64(0xFC0202)},
                                  16, 400, false, false, {0, 0, 0, 1}};
        semantic::RichTextContent emptyLabel;
        emptyLabel.layout = semantic::RichTextLayout{80};
        emptyLabel.document.paragraphs = {{foundation::ObjectId::fromUint64(814),
            {semantic::ParagraphAlignment::kCenter, 1, 0, 0}, {{"", style}}}};
        if (existingLabel) {
            record.kind_version = 3;
            shape.label = emptyLabel;
        }
        seedShape(h, record);
        runtime::TextIntent edit;
        edit.clientId = 15; edit.requestId = ++h.request;
        edit.target = h.facade.mountedCanvasTargets().front();
        edit.kind = runtime::TextIntentKind::kEditAtPoint; edit.object = record.id;
        edit.viewX = 60; edit.viewY = 50;
        ASSERT_EQ(h.facade.submitTextIntent(edit).status, runtime::TextStatus::kQueued);
        ASSERT_TRUE(h.runtime.ownerPump());
        ASSERT_EQ(h.facade.textIntentReceipt(15, h.request)->status,
                  runtime::TextStatus::kApplied);
        const auto before = *h.runtime.qualificationRuntime().qualificationObjectRecord(record.id);
        const auto& beforeShape = std::get<semantic::ShapeContent>(before.content);
        const auto beforeBottom = before.transform.ty + before.transform.b * beforeShape.width * 0.5 +
                                  before.transform.d * beforeShape.height;
        ASSERT_EQ(h.input(runtime::TextInputKind::kReplace,
                          u"A\nB\nC\nD\nE\nF").status,
                  runtime::TextStatus::kApplied);
        const auto* after = h.runtime.qualificationRuntime().qualificationObjectRecord(record.id);
        ASSERT_NE(after, nullptr);
        const auto& afterShape = std::get<semantic::ShapeContent>(after->content);
        EXPECT_GT(after->transform.d * afterShape.height,
                  before.transform.d * beforeShape.height);
        EXPECT_NEAR(after->transform.ty + after->transform.b * afterShape.width * 0.5 +
                        after->transform.d * afterShape.height,
                    beforeBottom, 0.01);
        const auto layout = service.resolveShape(after->id, afterShape, after->transform);
        EXPECT_FALSE(layout->overflow) << "Expansion must reveal the complete label";
        EXPECT_EQ(layout->lines.size(), 6U);
        EXPECT_DOUBLE_EQ(afterShape.label->document.paragraphs.front().runs.front().style.font_size, 16);
        EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(), 2U);
        const auto grownHeight = after->transform.d * afterShape.height;
        ASSERT_EQ(h.input(runtime::TextInputKind::kReplace, u"\nG").status,
                  runtime::TextStatus::kApplied);
        const auto* continued = h.runtime.qualificationRuntime().qualificationObjectRecord(record.id);
        ASSERT_NE(continued, nullptr);
        const auto& continuedShape = std::get<semantic::ShapeContent>(continued->content);
        EXPECT_GT(continued->transform.d * continuedShape.height, grownHeight);
        EXPECT_NEAR(continued->transform.ty + continued->transform.b * continuedShape.width * 0.5 +
                        continued->transform.d * continuedShape.height,
                    beforeBottom, 0.01);
        EXPECT_TRUE(h.facade.readTextGeometry().available);
      }
    }
}
TEST(FC02ShapeLabel, EmptyPromptAppearsOnlyWhileShapeIsSelected) {
    Host h(true);
    const auto shape = labelShape();
    seedShape(h, shape);
    runtime::RuntimeFrameOpportunity frame;
    ASSERT_TRUE(h.runtime.serviceFrameOpportunity(false, frame));
    std::vector<std::uint8_t> pixels(256 * 256 * 4);
    ASSERT_TRUE(h.runtime.readCanonicalRgba(pixels));
    const auto promptPixels = [&] {
        std::size_t dark = 0;
        for (std::size_t y = 65; y < 115; ++y)
            for (std::size_t x = 60; x < 180; ++x) {
                const auto i = (y * 256 + x) * 4;
                if (pixels[i] < 160 && pixels[i + 1] < 160 && pixels[i + 2] < 160) ++dark;
            }
        return dark;
    };
    EXPECT_EQ(promptPixels(), 0U) << "Unselected empty shapes must not show input guidance";

    ASSERT_TRUE(h.runtime.qualificationRuntime().setSelectionMode(true));
    ASSERT_TRUE(h.runtime.qualificationRuntime().selectAtViewPoint(120, 90));
    ASSERT_TRUE(h.runtime.serviceFrameOpportunity(false, frame));
    ASSERT_TRUE(h.runtime.readCanonicalRgba(pixels));
    EXPECT_GT(promptPixels(), 0U) << "Selecting an empty shape must reveal its input guidance";
    h.runtime.qualificationRuntime().clearSelection();
    ASSERT_TRUE(h.runtime.serviceFrameOpportunity(false, frame));
    ASSERT_TRUE(h.runtime.readCanonicalRgba(pixels));
    EXPECT_EQ(promptPixels(), 0U) << "Clearing selection must hide the derived input guidance";
    EXPECT_EQ(h.runtime.semanticObjectCount(), 1U);
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(), 0U);
}
TEST(FC02ShapeLabel, ExistingTextCaretFollowsTheRenderedLabelLine) {
    Host h(true);
    auto record = labelShape();
    auto& shape = std::get<semantic::ShapeContent>(record.content);
    shape.width = 200; shape.height = 120;
    const semantic::ResourceId font{foundation::ObjectId::fromUint64(0xFC0202)};
    semantic::TextStyle style{font, 16, 400, false, false, {0, 0, 0, 1}};
    semantic::RichTextContent label;
    label.layout = semantic::RichTextLayout{200};
    label.document.paragraphs = {{foundation::ObjectId::fromUint64(815),
        {semantic::ParagraphAlignment::kLeft, 1, 0, 0}, {{"1234", style}}}};
    shape.label = label; record.kind_version = 3;
    seedShape(h, record);
    runtime::TextIntent edit;
    edit.clientId = 15; edit.requestId = ++h.request;
    edit.target = h.facade.mountedCanvasTargets().front();
    edit.kind = runtime::TextIntentKind::kEditAtPoint;
    edit.viewX = 120; edit.viewY = 90;
    ASSERT_EQ(h.facade.submitTextIntent(edit).status, runtime::TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_EQ(h.facade.textIntentReceipt(15, h.request)->status, runtime::TextStatus::kApplied);
    auto editor = h.facade.readTextEditor();
    runtime::TextInputEvent select;
    select.token = editor.token; select.sequence = editor.nextInputSequence;
    select.kind = runtime::TextInputKind::kSelection; select.range = {4, 0};
    ASSERT_EQ(h.facade.submitTextInput(select).status, runtime::TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    const auto caret = h.facade.readTextGeometry();
    ASSERT_TRUE(caret.available);
    EXPECT_GT(caret.caret[0], 55.0F) << "Caret must follow the four rendered characters";
    EXPECT_GT(caret.caret[1], 60.0F) << "Caret must share the vertically centered label line";
    EXPECT_LT(caret.caret[5], 140.0F);
}
TEST(FC02ShapeLabel, CompositionPreeditChangesRenderedShapePixelsBeforeCommit) {
    Host h(true);
    auto record = labelShape();
    auto& shape = std::get<semantic::ShapeContent>(record.content);
    shape.width = 200; shape.height = 120;
    const semantic::ResourceId font{foundation::ObjectId::fromUint64(0xFC0202)};
    semantic::TextStyle style{font, 16, 400, false, false, {0, 0, 0, 1}};
    semantic::RichTextContent label;
    label.layout = semantic::RichTextLayout{200};
    label.document.paragraphs = {{foundation::ObjectId::fromUint64(816),
        {semantic::ParagraphAlignment::kLeft, 1, 0, 0}, {{"1234", style}}}};
    shape.label = label; record.kind_version = 3;
    seedShape(h, record);
    runtime::RuntimeFrameOpportunity frame;
    ASSERT_TRUE(h.runtime.serviceFrameOpportunity(false, frame));
    std::vector<std::uint8_t> before(256 * 256 * 4), during(256 * 256 * 4);
    ASSERT_TRUE(h.runtime.readCanonicalRgba(before));
    runtime::TextIntent edit;
    edit.clientId = 15; edit.requestId = ++h.request;
    edit.target = h.facade.mountedCanvasTargets().front();
    edit.kind = runtime::TextIntentKind::kEditAtPoint;
    edit.viewX = 120; edit.viewY = 90;
    ASSERT_EQ(h.facade.submitTextIntent(edit).status, runtime::TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_EQ(h.input(runtime::TextInputKind::kBegin).status, runtime::TextStatus::kObserved);
    ASSERT_EQ(h.input(runtime::TextInputKind::kUpdate, u"MMMM").status,
              runtime::TextStatus::kObserved);
    ASSERT_TRUE(h.runtime.serviceFrameOpportunity(false, frame));
    ASSERT_TRUE(h.runtime.readCanonicalRgba(during));
    const auto darkLabelPixels = [](const auto& pixels) {
        std::size_t count = 0;
        for (std::size_t y = 35; y < 145; ++y)
            for (std::size_t x = 25; x < 215; ++x) {
                const auto i = (y * 256 + x) * 4;
                if (pixels[i] < 120 && pixels[i + 1] < 120 && pixels[i + 2] < 120) ++count;
            }
        return count;
    };
    EXPECT_GT(darkLabelPixels(during), darkLabelPixels(before) + 30U)
        << "IME preedit must be painted into the current Shape label before commit";
    EXPECT_EQ(h.facade.readTextEditor().projection, u"1234");
    EXPECT_EQ(h.facade.readTextEditor().preedit, u"MMMM");
}
TEST(FC02ShapeLabel, PreeditOverflowGrowsThePresentationWithoutCommittingTheShape) {
    Host h(true);
    auto record = labelShape(2);
    // This pixel test measures a red fill; canonical missing fill is transparent.
    record.properties.entries = {{0x100U, semantic::FillStyleValue{semantic::SolidFill{{1, 0, 0, 1}}}}};
    auto& shape = std::get<semantic::ShapeContent>(record.content);
    shape.width = 80; shape.height = 40;
    seedShape(h, record);
    runtime::TextIntent edit;
    edit.clientId = 15; edit.requestId = ++h.request;
    edit.target = h.facade.mountedCanvasTargets().front();
    edit.kind = runtime::TextIntentKind::kEditAtPoint; edit.viewX = 60; edit.viewY = 50;
    ASSERT_EQ(h.facade.submitTextIntent(edit).status, runtime::TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_EQ(h.input(runtime::TextInputKind::kBegin).status, runtime::TextStatus::kObserved);
    ASSERT_EQ(h.input(runtime::TextInputKind::kUpdate, u"A\nB\nC\nD\nE\nF").status,
              runtime::TextStatus::kObserved);
    runtime::RuntimeFrameOpportunity frame;
    ASSERT_TRUE(h.runtime.serviceFrameOpportunity(false, frame));
    std::vector<std::uint8_t> during(256 * 256 * 4), cancelled(during.size());
    ASSERT_TRUE(h.runtime.readCanonicalRgba(during));
    const auto redAboveOriginalShape = [](const auto& pixels) {
        std::size_t count = 0;
        for (std::size_t y = 5; y < 20; ++y)
            for (std::size_t x = 50; x < 70; ++x) {
                const auto i = (y * 256 + x) * 4;
                if (pixels[i] > 200 && pixels[i + 1] < 60 && pixels[i + 2] < 60) ++count;
            }
        return count;
    };
    EXPECT_GT(redAboveOriginalShape(during), 100U);
    const auto* canonical = h.runtime.qualificationRuntime().qualificationObjectRecord(record.id);
    ASSERT_NE(canonical, nullptr);
    EXPECT_EQ(canonical->transform, record.transform);
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(), 0U);
    ASSERT_EQ(h.input(runtime::TextInputKind::kCancel).status, runtime::TextStatus::kObserved);
    ASSERT_TRUE(h.runtime.serviceFrameOpportunity(false, frame));
    ASSERT_TRUE(h.runtime.readCanonicalRgba(cancelled));
    EXPECT_EQ(redAboveOriginalShape(cancelled), 0U);
}
TEST(FC02ShapeLabel, UnselectedOverflowHasNoExpandPixelsOrExpandHit) {
    Host h(true);
    auto record=labelShape();
    // White affordance pixels must be measured over a known non-white fill.
    record.properties.entries = {{0x100U, semantic::FillStyleValue{semantic::SolidFill{{1, 0, 0, 1}}}}};
    auto& shape=std::get<semantic::ShapeContent>(record.content);
    shape.width=80;shape.height=40;record.kind_version=3;
    semantic::TextStyle style{semantic::ResourceId{foundation::ObjectId::fromUint64(0xFC0202)},
        16,400,false,false,{0,0,0,1}};
    semantic::RichTextContent label;label.layout=semantic::RichTextLayout{80};
    label.document.paragraphs={{foundation::ObjectId::fromUint64(841),
        {semantic::ParagraphAlignment::kCenter,1,0,0},{{std::string(100,'M'),style}}}};
    shape.label=label;seedShape(h,record);
    runtime::CanvasControlRequest tool;
    tool.clientId=86;tool.requestId=2;tool.target=h.facade.mountedCanvasTargets().front();
    tool.payload.kind=runtime::CanvasControlPayloadKind::kSelectTool;
    tool.payload.tool=runtime::CanvasToolKind::kSelect;
    ASSERT_EQ(h.facade.submitCanvasControl(tool).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    runtime::RuntimeFrameOpportunity frame;std::vector<std::uint8_t> pixels(256*256*4);
    const auto whiteInButton=[&] {
        EXPECT_TRUE(h.runtime.serviceFrameOpportunity(false,frame));
        EXPECT_TRUE(h.runtime.readCanonicalRgba(pixels));std::size_t count=0;
        for(unsigned y=48;y<61;++y)for(unsigned x=78;x<91;++x) {
            const auto i=(y*256+x)*4;
            if(pixels[i]>240&&pixels[i+1]>240&&pixels[i+2]>240)++count;
        }
        return count;
    };
    EXPECT_EQ(whiteInButton(),0U) << "Hidden affordance must not paint";
    ASSERT_TRUE(h.runtime.registerSource(86));
    for(auto phase:{input::PointerPhase::kDown,input::PointerPhase::kUp}) {
        const auto seq=phase==input::PointerPhase::kDown?1U:2U;
        input::PlatformPointerBatch batch;
        batch.samples.push_back({86,1,seq,seq*1000,84,54,0,0,0,{},{},
            input::SampleProvenance::kConfirmedCurrent,phase});
        ASSERT_TRUE(h.runtime.submit(batch));
        if(phase==input::PointerPhase::kDown) {
            ASSERT_TRUE(h.runtime.readPreviewRgba(pixels));std::size_t white=0;
            for(unsigned y=48;y<61;++y)for(unsigned x=78;x<91;++x) {
                const auto i=(y*256+x)*4;
                if(pixels[i]>240&&pixels[i+1]>240&&pixels[i+2]>240&&pixels[i+3]>240)++white;
            }
            EXPECT_GT(white,20U) << "The selected affordance must also appear in the transient frame";
        }
    }
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(),0U)
        << "First click selects the shape; a hidden affordance cannot expand it";
    EXPECT_GT(whiteInButton(),20U);
    h.runtime.qualificationRuntime().clearSelection();
    EXPECT_EQ(whiteInButton(),0U);
}
TEST(FC02ShapeLabel, ExpandAffordanceUsesUndoableRuntimeSizeOperation) {
    Host h(true);
    auto shapeRecord = labelShape();
    auto& shape = std::get<semantic::ShapeContent>(shapeRecord.content);
    shape.width = 80; shape.height = 40;
    semantic::TextStyle style{semantic::ResourceId{foundation::ObjectId::fromUint64(0xFC0202)},
                              16, 400, false, false, {0, 0, 0, 1}};
    semantic::RichTextContent label;
    label.layout = semantic::RichTextLayout{80};
    label.document.paragraphs = {{foundation::ObjectId::fromUint64(814),
        {semantic::ParagraphAlignment::kLeft, 1, 0, 0},
        {{"A long shape label that needs the expand affordance", style}}}};
    shape.label = label; shapeRecord.kind_version = 3;
    seedShape(h, shapeRecord);
    ASSERT_TRUE(h.runtime.qualificationRuntime().setSelectionMode(true));
    ASSERT_TRUE(h.runtime.qualificationRuntime().selectAtViewPoint(60,50));
    ASSERT_TRUE(h.runtime.registerSource(86));
    input::PlatformPointerBatch batch;
    batch.samples.push_back({86, 1, 1, 1000, 84, 54, 0, 0, 0, {}, {},
        input::SampleProvenance::kConfirmedCurrent, input::PointerPhase::kDown});
    ASSERT_TRUE(h.runtime.submit(batch));
    EXPECT_EQ(h.facade.readTextEditor().phase, runtime::TextPhase::kClosed);
    const auto* expanded = h.runtime.qualificationRuntime().qualificationObjectRecord(shapeRecord.id);
    ASSERT_NE(expanded, nullptr);
    const auto& expandedShape = std::get<semantic::ShapeContent>(expanded->content);
    EXPECT_DOUBLE_EQ(expandedShape.width, 80);
    EXPECT_GT(expandedShape.height * expanded->transform.d, 40);
    EXPECT_NEAR(expanded->transform.tx + expanded->transform.a * expandedShape.width * 0.5 +
                    expanded->transform.c * expandedShape.height,
                60, 0.01);
    EXPECT_NEAR(expanded->transform.ty + expanded->transform.b * expandedShape.width * 0.5 +
                    expanded->transform.d * expandedShape.height,
                70, 0.01);
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(), 1U);
    batch.samples.front().phase = input::PointerPhase::kUp;
    batch.samples.front().sequence = 2;
    batch.samples.front().timestampNs = 2000;
    ASSERT_TRUE(h.runtime.submit(batch));
    EXPECT_FALSE(h.runtime.qualificationRuntime().selectionTransformActive());
    const auto target = h.facade.mountedCanvasTargets().front();
    ASSERT_EQ(h.facade.undo(2, target.runtimeEpoch, 86).state, runtime::ProductControlState::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    const auto* restored = h.runtime.qualificationRuntime().qualificationObjectRecord(shapeRecord.id);
    ASSERT_NE(restored, nullptr);
    EXPECT_EQ(std::get<semantic::ShapeContent>(restored->content).width, 80);
    EXPECT_EQ(std::get<semantic::ShapeContent>(restored->content).height, 40);
    EXPECT_EQ(restored->transform, shapeRecord.transform);
}
TEST(FC02ShapeLabel, SeparatedFingerSelectedTapEditsAndPreservesBrush) {
    Host h(true);const auto shape=labelShape();seedShape(h,shape);
    runtime::CanvasControlRequest tool;tool.clientId=86;tool.requestId=2;
    tool.target=h.facade.mountedCanvasTargets().front();tool.payload.kind=runtime::CanvasControlPayloadKind::kSelectTool;
    tool.payload.tool=runtime::CanvasToolKind::kInk;
    ASSERT_EQ(h.facade.submitCanvasControl(tool).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());auto& editor=h.runtime.qualificationRuntime();
    ASSERT_TRUE(h.facade.setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kLocalSingleUser));
    interaction::TouchPolicy policy;policy.penFingerMode=interaction::PenFingerMode::kSeparated;
    ASSERT_TRUE(editor.setTouchPolicy(policy));ASSERT_TRUE(h.runtime.registerSource(86));
    input::PlatformPointerSample sample{};sample.source=86;sample.sequence=0;sample.x=120;sample.y=90;sample.pressure=.5F;
    sample.contact={8,8,0,true};sample.capabilities.tool=input::PointerTool::kFinger;sample.capabilities.contactGeometry=true;
    const auto tap=[&](std::uint64_t pointer){sample.pointer=pointer;sample.phase=input::PointerPhase::kDown;sample.timestampNs=(++sample.sequence)*8000000;EXPECT_TRUE(h.runtime.submit({{sample}}));sample.phase=input::PointerPhase::kUp;sample.timestampNs=(++sample.sequence)*8000000;EXPECT_TRUE(h.runtime.submit({{sample}}));};
    tap(1);ASSERT_EQ(editor.selectedPrimaryObject(),shape.id);ASSERT_EQ(h.facade.readTextEditor().phase,runtime::TextPhase::kClosed);
    tap(2);ASSERT_EQ(h.facade.readTextEditor().phase,runtime::TextPhase::kEditing);
    ASSERT_EQ(h.input(runtime::TextInputKind::kReplace,u"中文").status,runtime::TextStatus::kApplied);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kFinish).status,runtime::TextStatus::kApplied);
    EXPECT_FALSE(editor.selectionMode());EXPECT_FALSE(editor.textTool());EXPECT_EQ(editor.selectedPrimaryObject(),shape.id);
    tap(4);ASSERT_EQ(h.facade.readTextEditor().phase,runtime::TextPhase::kEditing);
    const auto generation=h.runtime.readback().semanticGeneration;
    ASSERT_TRUE(h.facade.setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kContextUnavailable));
    EXPECT_EQ(h.facade.readTextEditor().phase,runtime::TextPhase::kClosed);
    EXPECT_EQ(h.runtime.readback().semanticGeneration,generation);
    ASSERT_TRUE(h.facade.setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kLocalSingleUser));
    sample.pointer=3;sample.capabilities.tool=input::PointerTool::kPen;sample.contact={};sample.phase=input::PointerPhase::kDown;sample.x=30;sample.y=220;sample.timestampNs=(++sample.sequence)*8000000;ASSERT_TRUE(h.runtime.submit({{sample}}));
    sample.phase=input::PointerPhase::kMove;sample.x=120;sample.timestampNs=(++sample.sequence)*8000000;ASSERT_TRUE(h.runtime.submit({{sample}}));
    sample.phase=input::PointerPhase::kUp;sample.timestampNs=(++sample.sequence)*8000000;ASSERT_TRUE(h.runtime.submit({{sample}}));
    EXPECT_EQ(h.runtime.semanticObjectCount(),2U);
}
TEST(FC02ShapeLabel, MouseExpandStillWorksAfterSeparatedFingerSelection) {
    Host h(true);
    auto shapeRecord = labelShape();
    auto& shape = std::get<semantic::ShapeContent>(shapeRecord.content);
    shape.width = 80; shape.height = 40;
    semantic::TextStyle style{semantic::ResourceId{foundation::ObjectId::fromUint64(0xFC0202)},
                              16, 400, false, false, {0, 0, 0, 1}};
    semantic::RichTextContent label;label.layout = semantic::RichTextLayout{80};
    label.document.paragraphs = {{foundation::ObjectId::fromUint64(814),
        {semantic::ParagraphAlignment::kLeft, 1, 0, 0},
        {{"A long shape label that needs the expand affordance", style}}}};
    shape.label = label;shapeRecord.kind_version = 3;seedShape(h, shapeRecord);
    runtime::CanvasControlRequest tool;tool.clientId=86;tool.requestId=2;
    tool.target=h.facade.mountedCanvasTargets().front();tool.payload.kind=runtime::CanvasControlPayloadKind::kSelectTool;
    tool.payload.tool=runtime::CanvasToolKind::kInk;
    ASSERT_EQ(h.facade.submitCanvasControl(tool).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    auto& editor=h.runtime.qualificationRuntime();interaction::TouchPolicy policy;
    policy.penFingerMode=interaction::PenFingerMode::kSeparated;ASSERT_TRUE(editor.setTouchPolicy(policy));
    ASSERT_TRUE(h.runtime.registerSource(86));
    input::PlatformPointerSample sample{};sample.source=86;sample.pointer=1;sample.sequence=1;
    sample.timestampNs=8000000;sample.x=60;sample.y=50;sample.pressure=.5F;
    sample.contact={8,8,0,true};sample.capabilities.tool=input::PointerTool::kFinger;
    sample.capabilities.contactGeometry=true;sample.phase=input::PointerPhase::kDown;
    ASSERT_TRUE(h.runtime.submit({{sample}}));sample.sequence=2;sample.timestampNs=16000000;
    sample.phase=input::PointerPhase::kUp;ASSERT_TRUE(h.runtime.submit({{sample}}));
    ASSERT_EQ(editor.selectedPrimaryObject(),shapeRecord.id);
    sample.pointer=2;sample.sequence=3;sample.timestampNs=24000000;sample.x=84;sample.y=54;
    sample.contact={};sample.capabilities={};sample.phase=input::PointerPhase::kDown;
    ASSERT_TRUE(h.runtime.submit({{sample}}));
    const auto* expanded=editor.qualificationObjectRecord(shapeRecord.id);ASSERT_NE(expanded,nullptr);
    EXPECT_GT(std::get<semantic::ShapeContent>(expanded->content).height * expanded->transform.d,40);
}
TEST(FC02ShapeLabel, ExpandButtonRemainsClickableOutsideTheEllipseContour) {
    Host h(true);
    auto record = labelShape(2);
    auto& shape = std::get<semantic::ShapeContent>(record.content);
    semantic::TextStyle style{semantic::ResourceId{foundation::ObjectId::fromUint64(0xFC0202)},
                              16, 400, false, false, {0, 0, 0, 1}};
    semantic::RichTextContent label;
    label.layout = semantic::RichTextLayout{200};
    label.document.paragraphs = {{foundation::ObjectId::fromUint64(825),
        {semantic::ParagraphAlignment::kCenter, 1, 0, 0},
        {{std::string(500, 'M'), style}}}};
    shape.label = label; record.kind_version = 3;
    seedShape(h, record);
    ASSERT_TRUE(h.runtime.qualificationRuntime().setSelectionMode(true));
    ASSERT_TRUE(h.runtime.qualificationRuntime().selectAtViewPoint(120,90));
    runtime::MemoryResourceProvider resources;
    const semantic::ResourceId font{foundation::ObjectId::fromUint64(0xFC0202)};
    std::ifstream fontFile(FC02_HOST_FONT, std::ios::binary);
    resources.publish(font.value, {std::istreambuf_iterator<char>(fontFile), {}});
    text::RichTextLayoutService layoutService(resources, {300, 1});
    layoutService.registerFont({font, std::string(platform::kHostTextFontSha256), 0});
    const auto derived = layoutService.resolveShape(record.id, shape, record.transform);
    ASSERT_TRUE(derived->overflow);
    ASSERT_LE(derived->expandButton.left, 184);
    ASSERT_GE(derived->expandButton.right, 184);
    ASSERT_LE(derived->expandButton.top, 104);
    ASSERT_GE(derived->expandButton.bottom, 104);
    ASSERT_TRUE(h.runtime.registerSource(86));
    input::PlatformPointerBatch batch;
    // The Shape itself is 200x120 at (20,30); its expand affordance is
    // derived in displayed world coordinates, including the 8px inset.
    batch.samples.push_back({86, 1, 1, 1000, 204, 134, 0, 0, 0, {}, {},
        input::SampleProvenance::kConfirmedCurrent, input::PointerPhase::kDown});
    ASSERT_TRUE(h.runtime.submit(batch));
    const auto* after = h.runtime.qualificationRuntime().qualificationObjectRecord(record.id);
    ASSERT_NE(after, nullptr);
    EXPECT_GT(after->transform.d, 1);
    EXPECT_DOUBLE_EQ(after->transform.a, 1);
}
TEST(FC02ShapeLabel, ShrinkPreviewAndCommittedLabelKeepTheSameFontPixels) {
    Host h(true);
    auto record = labelShape();
    auto& shape = std::get<semantic::ShapeContent>(record.content);
    semantic::TextStyle style{semantic::ResourceId{foundation::ObjectId::fromUint64(0xFC0202)},
                              16, 400, false, false, {0, 0, 1, 1}};
    semantic::RichTextContent label;
    label.layout = semantic::RichTextLayout{200};
    label.document.paragraphs = {{foundation::ObjectId::fromUint64(819),
        {semantic::ParagraphAlignment::kCenter, 1, 0, 0},
        {{"A long label that must become an ellipsis when the shape shrinks", style}}}};
    shape.label = label; record.kind_version = 3;
    seedShape(h, record);
    auto& editor = h.runtime.qualificationRuntime();
    ASSERT_TRUE(editor.setSelectionMode(true));
    ASSERT_TRUE(editor.selectAtViewPoint(120, 90));
    ASSERT_TRUE(editor.renderSelectionOverlay());
    const auto corner = editor.selectionOverlay()->handle(render::HandleKind::kBottomRight).center;
    ASSERT_TRUE(editor.selectionPointer(18, input::PointerPhase::kDown, corner.x, corner.y));
    ASSERT_TRUE(editor.selectionPointer(18, input::PointerPhase::kMove, corner.x - 100, corner.y - 60));
    ASSERT_TRUE(editor.selectionTransformActive());
    runtime::RuntimeFrameOpportunity frame;
    ASSERT_TRUE(h.runtime.serviceFrameOpportunity(false, frame));
    std::vector<std::uint8_t> preview(256 * 256 * 4), committed(preview.size()),
                              overlay(preview.size());
    ASSERT_TRUE(h.runtime.readCanonicalRgba(preview));
    ASSERT_TRUE(h.runtime.readPreviewRgba(overlay));
    ASSERT_TRUE(editor.selectionPointer(18, input::PointerPhase::kUp, corner.x - 100, corner.y - 60));
    ASSERT_TRUE(h.runtime.serviceFrameOpportunity(false, frame));
    ASSERT_TRUE(h.runtime.readCanonicalRgba(committed));
    const auto blueMask = [](const auto& pixels) {
        std::vector<bool> mask;
        for (std::size_t y = 40; y < 80; ++y)
            for (std::size_t x = 35; x < 105; ++x) {
                const auto i = (y * 256 + x) * 4;
                mask.push_back(pixels[i] < 100 && pixels[i + 1] < 100 && pixels[i + 2] > 150);
            }
        return mask;
    };
    const auto expected = blueMask(committed);
    ASSERT_GT(std::count(expected.begin(), expected.end(), true), 20);
    EXPECT_EQ(blueMask(preview), expected)
        << "Live resize must re-layout at the new boundary without scaling the glyphs";
    EXPECT_EQ(blueMask(overlay), expected);
    const auto* after = editor.qualificationObjectRecord(record.id);
    ASSERT_NE(after, nullptr);
    EXPECT_LT(after->transform.a, 1);
    EXPECT_LT(after->transform.d, 1);
    EXPECT_EQ(std::get<semantic::ShapeContent>(after->content).label, shape.label);
}
TEST(FC02ShapeLabel, SelectedShapeEditorRetiresItsPreviousOpaqueSelectionPreview) {
    Host h(true);
    seedShape(h, labelShape());
    ASSERT_TRUE(h.runtime.setPlatformPresentationDeferred(true));
    ASSERT_TRUE(h.runtime.qualificationRuntime().setTextTool(false));
    ASSERT_TRUE(h.runtime.qualificationRuntime().setSelectionMode(true));
    ASSERT_TRUE(h.runtime.registerSource(86));
    for (const auto seq : {1U, 2U, 3U, 4U}) {
        const auto phase = seq % 2 ? input::PointerPhase::kDown : input::PointerPhase::kUp;
        input::PlatformPointerBatch batch;
        batch.samples.push_back({86, 1, seq, seq * 1000, 120, 90, 0, 0, 0, {}, {},
            input::SampleProvenance::kConfirmedCurrent, phase});
        ASSERT_TRUE(h.runtime.submit(batch));
    }
    // The second point click has already entered the shared editor.
    ASSERT_EQ(h.facade.readTextEditor().phase,runtime::TextPhase::kEditing);
    ASSERT_EQ(h.facade.readTextEditor().token.object,labelShape().id);
    ASSERT_EQ(h.input(runtime::TextInputKind::kBegin).status,runtime::TextStatus::kObserved);
    ASSERT_EQ(h.input(runtime::TextInputKind::kUpdate,u"MMMM").status,runtime::TextStatus::kObserved);
    runtime::RuntimeFrameOpportunity frame;
    ASSERT_TRUE(h.runtime.serviceFrameOpportunity(false,frame));
    std::vector<std::uint8_t> pixels(256*256*4);
    ASSERT_TRUE(h.runtime.readPreviewRgba(pixels));
    std::size_t opaque=0;
    for(std::size_t y=50;y<130;++y)for(std::size_t x=40;x<200;++x)
        if(pixels[(y*256+x)*4+3])++opaque;
    EXPECT_EQ(opaque,0U) << "An old opaque selection preview must not obscure live text";
}
TEST(FC02ShapeLabel, RuntimeFacadeFormatsSelectedShapeLabelWithoutAnEditorSession) {
    Host h(true);
    auto record = labelShape();
    auto& shape = std::get<semantic::ShapeContent>(record.content);
    shape.width = 200; shape.height = 120;
    const semantic::ResourceId font{foundation::ObjectId::fromUint64(0xFC0202)};
    semantic::TextStyle style{font, 16, 400, false, false, {0, 0, 0, 1}};
    semantic::RichTextContent label;
    label.layout = semantic::RichTextLayout{200};
    label.document.paragraphs = {{foundation::ObjectId::fromUint64(817),
        {semantic::ParagraphAlignment::kLeft, 1, 0, 0}, {{"Shape label", style}}}};
    shape.label = label; record.kind_version = 3;
    seedShape(h, record);
    ASSERT_EQ(h.facade.readTextEditor().phase, runtime::TextPhase::kClosed);
    ASSERT_TRUE(h.runtime.qualificationRuntime().setSelectionMode(true));
    ASSERT_TRUE(h.runtime.qualificationRuntime().selectAtViewPoint(120, 90));
    runtime::TextIntent format;
    format.clientId = 15; format.requestId = ++h.request;
    format.target = h.facade.mountedCanvasTargets().front();
    format.kind = runtime::TextIntentKind::kFormat;
    format.object = record.id;
    format.format.bold = true;
    format.format.italic = true;
    const auto catalog = h.facade.readFontCatalog();
    ASSERT_GT(catalog.entries.size(), 1U);
    const auto nextFont = std::find_if(catalog.entries.begin(), catalog.entries.end(),
        [&](const auto& f) { return f.id != font.value; });
    ASSERT_NE(nextFont, catalog.entries.end());
    format.format.font = nextFont->id;
    format.format.fontSize = 24.0;
    ASSERT_EQ(h.facade.submitTextIntent(format).status, runtime::TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    const auto receipt = h.facade.textIntentReceipt(15, h.request);
    ASSERT_NE(receipt, std::nullopt);
    EXPECT_EQ(receipt->status, runtime::TextStatus::kApplied);
    const auto* updated = h.runtime.qualificationRuntime().qualificationObjectRecord(record.id);
    ASSERT_NE(updated, nullptr);
    const auto* updatedShape = std::get_if<semantic::ShapeContent>(&updated->content);
    ASSERT_NE(updatedShape, nullptr);
    ASSERT_TRUE(updatedShape->label.has_value());
    ASSERT_FALSE(updatedShape->label->document.paragraphs.front().runs.empty());
    const auto& updatedStyle = updatedShape->label->document.paragraphs.front().runs.front().style;
    EXPECT_EQ(updatedStyle.weight, 700);
    EXPECT_DOUBLE_EQ(updatedStyle.font_size, 24.0);
    EXPECT_TRUE(updatedStyle.italic);
    EXPECT_EQ(updatedStyle.font_resource_id->value, nextFont->id);
    EXPECT_EQ(h.facade.readTextEditor().formatObject, record.id);
    EXPECT_TRUE(h.facade.readTextEditor().format.bold.value_or(false));
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(), 1U);
    EXPECT_EQ(h.facade.readTextEditor().phase, runtime::TextPhase::kClosed);
    const auto target = h.facade.mountedCanvasTargets().front();
    ASSERT_EQ(h.facade.undo(2, target.runtimeEpoch, 86).state, runtime::ProductControlState::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    EXPECT_EQ(*h.runtime.qualificationRuntime().qualificationObjectRecord(record.id), record);
    ASSERT_EQ(h.facade.redo(3, target.runtimeEpoch, 86).state, runtime::ProductControlState::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    EXPECT_TRUE(h.facade.readTextEditor().format.bold.value_or(false));
}
TEST(FC02ShapeLabel, WholeLabelFormattingPreservesEditorAndRejectsStaleTargets) {
    Host h(true); seedShape(h, labelShape());
    runtime::TextIntent edit;
    edit.clientId=15; edit.requestId=++h.request;
    edit.target=h.facade.mountedCanvasTargets().front();
    edit.kind=runtime::TextIntentKind::kEditAtPoint; edit.viewX=120; edit.viewY=90;
    ASSERT_EQ(h.facade.submitTextIntent(edit).status,runtime::TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_EQ(h.input(runtime::TextInputKind::kReplace,u"label").status,runtime::TextStatus::kApplied);
    const auto before=h.facade.readTextEditor();
    ASSERT_EQ(before.formatObject,labelShape().id);
    const auto operations=h.runtime.qualificationRuntime().submittedOperationCount();
    runtime::TextIntent f;
    f.clientId=15; f.requestId=++h.request; f.target=edit.target;
    f.kind=runtime::TextIntentKind::kFormat; f.token=before.token; f.object=before.formatObject;
    f.format.bold=true; f.format.italic=true;
    ASSERT_EQ(h.facade.submitTextIntent(f).status,runtime::TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    EXPECT_EQ(h.facade.textIntentReceipt(15,h.request)->status,runtime::TextStatus::kApplied);
    auto after=h.facade.readTextEditor();
    EXPECT_EQ(after.phase,runtime::TextPhase::kEditing);
    EXPECT_EQ(after.selection,before.selection);
    EXPECT_EQ(after.projection,before.projection);
    EXPECT_EQ(after.token.session,before.token.session);
    EXPECT_TRUE(after.format.bold.value_or(false)); EXPECT_TRUE(after.format.italic.value_or(false));
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(),operations+1);
    // A captured request from the old projection cannot mutate the new one.
    f.requestId=++h.request; f.format.bold=false;
    ASSERT_EQ(h.facade.submitTextIntent(f).status,runtime::TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    EXPECT_EQ(h.facade.textIntentReceipt(15,h.request)->status,runtime::TextStatus::kStale);
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(),operations+1);
    // An actual character selection retains range formatting and readback.
    runtime::TextInputEvent selection;
    selection.token=after.token; selection.sequence=after.nextInputSequence;
    selection.kind=runtime::TextInputKind::kSelection; selection.range={1,2};
    ASSERT_EQ(h.facade.submitTextInput(selection).status,runtime::TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    after=h.facade.readTextEditor(); EXPECT_TRUE(after.formatObject.isZero());
    f.requestId=++h.request; f.object={}; f.token=after.token; f.format.italic=false;
    ASSERT_EQ(h.facade.submitTextIntent(f).status,runtime::TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    EXPECT_EQ(h.facade.textIntentReceipt(15,h.request)->status,runtime::TextStatus::kApplied);
    const auto* object=h.runtime.qualificationRuntime().qualificationObjectRecord(before.token.object);
    ASSERT_NE(object,nullptr);
    const auto& runs=std::get<semantic::ShapeContent>(object->content).label->document.paragraphs.front().runs;
    ASSERT_EQ(runs.size(),3U); EXPECT_TRUE(runs.front().style.italic); EXPECT_FALSE(runs[1].style.italic);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kFinish).status,runtime::TextStatus::kApplied);
    ASSERT_TRUE(h.runtime.qualificationRuntime().setSelectionMode(true));
    ASSERT_TRUE(h.runtime.qualificationRuntime().selectAtViewPoint(120,90));
    f.token={}; f.object=before.token.object; f.requestId=++h.request;
    ASSERT_EQ(h.facade.submitTextIntent(f).status,runtime::TextStatus::kQueued);
    h.runtime.qualificationRuntime().clearSelection();
    ASSERT_TRUE(h.runtime.ownerPump());
    EXPECT_EQ(h.facade.textIntentReceipt(15,h.request)->status,runtime::TextStatus::kStale);
}
TEST(FC02ShapeLabel, EmptyLabelCanBeFormattedAndLostWritesAreRejected) {
    Host h(true); seedShape(h,labelShape());
    ASSERT_TRUE(h.runtime.qualificationRuntime().setSelectionMode(true));
    ASSERT_TRUE(h.runtime.qualificationRuntime().selectAtViewPoint(120,90));
    runtime::TextIntent f;
    f.clientId=15; f.requestId=++h.request; f.target=h.facade.mountedCanvasTargets().front();
    f.kind=runtime::TextIntentKind::kFormat; f.object=labelShape().id;
    f.format.fontSize=24; f.format.bold=true;
    ASSERT_EQ(h.facade.submitTextIntent(f).status,runtime::TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_EQ(h.facade.textIntentReceipt(15,h.request)->status,runtime::TextStatus::kApplied);
    EXPECT_EQ(h.runtime.semanticObjectCount(),1U);
    EXPECT_TRUE(h.facade.readTextEditor().format.bold.value_or(false));
    const auto count=h.runtime.qualificationRuntime().submittedOperationCount();
    ASSERT_TRUE(h.runtime.loseSurface());
    f.requestId=++h.request; f.format.bold=false;
    const auto queued=h.facade.submitTextIntent(f);
    if(queued.status==runtime::TextStatus::kQueued){
        (void)h.runtime.ownerPump();
        EXPECT_NE(h.facade.textIntentReceipt(15,h.request)->status,runtime::TextStatus::kApplied);
    } else EXPECT_NE(queued.status,runtime::TextStatus::kApplied);
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(),count);
}
TEST(FC02Geometry, RealFontCaretPreeditFrameAndStaleGeometry) {
    Host h;
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kCreate).status, runtime::TextStatus::kApplied);
    const auto empty = h.facade.readTextGeometry();
    ASSERT_TRUE(empty.available);
    ASSERT_EQ(h.input(runtime::TextInputKind::kBegin).status, runtime::TextStatus::kObserved);
    ASSERT_EQ(h.input(runtime::TextInputKind::kUpdate, u"preview").status,
              runtime::TextStatus::kObserved);
    const auto composed = h.facade.readTextGeometry();
    ASSERT_TRUE(composed.available);
    EXPECT_GT(composed.caret[0], empty.caret[0]);
    runtime::RuntimeFrameOpportunity frame;
    ASSERT_TRUE(h.runtime.serviceFrameOpportunity(false, frame));
    EXPECT_TRUE(frame.canonicalRequested);
    EXPECT_EQ(h.runtime.semanticObjectCount(), 0U);
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(), 0U);
    std::vector<std::uint8_t> pixels(256 * 256 * 4);
    ASSERT_TRUE(h.runtime.readCanonicalRgba(pixels));
    bool ink = false;
    for (std::size_t i = 0; i < pixels.size(); i += 4)
        if (pixels[i] < 200 && pixels[i + 1] < 200 && pixels[i + 2] < 200)
            ink = true;
    EXPECT_TRUE(ink);
    ASSERT_TRUE(h.runtime.resizeSurface(300, 220));
    EXPECT_FALSE(h.facade.readTextGeometry(composed.token).available);
    EXPECT_TRUE(h.facade.readTextGeometry().available);
    EXPECT_EQ(h.facade.readTextEditor().token, composed.token.session);
    EXPECT_EQ(h.intent(runtime::TextIntentKind::kEscape).status, runtime::TextStatus::kObserved);
    EXPECT_EQ(h.runtime.semanticObjectCount(), 0U);
}

TEST(FC02Geometry, DrawnShapeFirstLabelHasRealCaretPreeditAndCanonicalPixels) {
    using namespace runtime;
    Host h(true);
    ASSERT_TRUE(h.runtime.registerSource(39));
    CanvasControlRequest control;
    control.clientId = 39;
    control.requestId = 1;
    control.target = h.facade.mountedCanvasTargets().front();
    control.payload.kind = CanvasControlPayloadKind::kSelectCreationPreset;
    control.payload.creationPreset = CanvasCreationPreset::kRectangle;
    ASSERT_EQ(h.facade.submitCanvasControl(control).state, ProductControlState::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    const auto pointer = [&](std::uint64_t seq, input::PointerPhase phase, float x, float y) {
        input::PlatformPointerBatch batch;
        batch.samples.push_back({39, 1, seq, seq * 1000, x, y, 0, 0, 0, {}, {},
                                 input::SampleProvenance::kConfirmedCurrent, phase});
        return h.runtime.submit(batch);
    };
    ASSERT_TRUE(pointer(1, input::PointerPhase::kDown, 20, 30));
    ASSERT_TRUE(pointer(2, input::PointerPhase::kMove, 220, 130));
    ASSERT_TRUE(pointer(3, input::PointerPhase::kUp, 220, 130));
    ASSERT_EQ(h.runtime.semanticObjectCount(), 1U);
    const auto operations = h.runtime.qualificationRuntime().submittedOperationCount();
    control.requestId++;
    control.payload.kind = CanvasControlPayloadKind::kSelectTool;
    control.payload.tool = CanvasToolKind::kText;
    ASSERT_EQ(h.facade.submitCanvasControl(control).state, ProductControlState::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_EQ(h.intent(TextIntentKind::kEditAtPoint).status, TextStatus::kApplied);
    const auto token = h.facade.readTextEditor().token;
    EXPECT_TRUE(h.facade.readTextGeometry().available);
    EXPECT_EQ(h.facade.readTextEditor().width, 200);
    ASSERT_EQ(h.input(TextInputKind::kBegin).status, TextStatus::kObserved);
    ASSERT_EQ(h.input(TextInputKind::kUpdate, u"\u4f60\u597d").status, TextStatus::kObserved);
    EXPECT_TRUE(h.facade.readTextGeometry().available);
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(), operations);
    ASSERT_EQ(h.input(TextInputKind::kCommit, u"\u4f60\u597d").status, TextStatus::kApplied);
    EXPECT_EQ(h.runtime.semanticObjectCount(), 1U);
    EXPECT_EQ(h.facade.readTextEditor().token.object, token.object);
    ASSERT_EQ(h.intent(TextIntentKind::kFinish).status, TextStatus::kApplied);
    const auto* committed = h.runtime.qualificationRuntime().qualificationObjectRecord(token.object);
    ASSERT_NE(committed, nullptr);
    const auto* committedShape = std::get_if<semantic::ShapeContent>(&committed->content);
    ASSERT_NE(committedShape, nullptr);
    ASSERT_TRUE(committedShape->label.has_value());
    ASSERT_FALSE(committedShape->label->document.paragraphs.empty());
    ASSERT_FALSE(committedShape->label->document.paragraphs.front().runs.empty());
    EXPECT_EQ(committedShape->label->document.paragraphs.front().runs.front().text,
              std::string("\xE4\xBD\xA0\xE5\xA5\xBD", 6));
    RuntimeFrameOpportunity frame;
    ASSERT_TRUE(h.runtime.serviceFrameOpportunity(false, frame));
    std::vector<std::uint8_t> pixels(256 * 256 * 4);
    ASSERT_TRUE(h.runtime.readCanonicalRgba(pixels));
    std::size_t dark = 0;
    // The first Shape paragraph is centered within its padded label viewport.
    for (unsigned y = 35; y < 85; ++y)
        for (unsigned x = 75; x < 165; ++x) {
            const auto i = (y * 256U + x) * 4U;
            if (pixels[i] < 100 && pixels[i + 1] < 100 && pixels[i + 2] < 100) ++dark;
        }
    EXPECT_GT(dark, 30U);
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(), operations + 1U);
}
TEST(FC02Geometry, IdleCaretBlinksWithoutEditingOrContinuousRedraw) {
    Host h(true);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kCreate).status, runtime::TextStatus::kApplied);
    const auto token = h.facade.readTextEditor().token;
    const auto geometry = h.facade.readTextGeometry();
    ASSERT_TRUE(geometry.available);
    runtime::RuntimeFrameOpportunity frame;
    ASSERT_TRUE(h.runtime.serviceFrameOpportunity(false, frame));
    std::vector<std::uint8_t> pixels(256 * 256 * 4);
    const auto darkPixels = [&] {
        EXPECT_TRUE(h.runtime.readCanonicalRgba(pixels));
        // Sample only the caret's center column and interior rows.  The
        // persisted editor frame must not count as a visible caret.
        const auto x = static_cast<int>(std::floor((geometry.caret[0] + geometry.caret[2]) * 0.5F));
        const auto top = static_cast<int>(std::ceil(geometry.caret[1])) + 1;
        const auto bottom = static_cast<int>(std::floor(geometry.caret[5])) - 1;
        std::size_t count = 0;
        for (int y = top; y <= bottom; ++y)
            if (x >= 0 && y >= 0 && x < 256 && y < 256) {
                const auto i = (static_cast<std::size_t>(y) * 256 + static_cast<std::size_t>(x)) * 4;
                // The caret is blue-black. The achromatic frame may cover
                // half of the same pixel, but cannot satisfy this signature.
                if (pixels[i] < 200 && pixels[i + 1] > pixels[i] + 5 &&
                    pixels[i + 2] > pixels[i + 1] + 5) ++count;
            }
        return count;
    };
    ASSERT_GT(darkPixels(), 0U) << "The empty editor must initially show its actual shaped caret";
    bool hidden = false, restored = false;
    std::size_t redraws = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (std::chrono::steady_clock::now() < deadline && !restored) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        ASSERT_TRUE(h.runtime.serviceFrameOpportunity(false, frame));
        if (!frame.canonicalRequested) continue;
        ++redraws;
        const auto count = darkPixels();
        if (count == 0) hidden = true;
        if (hidden && count > 0) restored = true;
    }
    EXPECT_TRUE(hidden) << "Idle caret never disappeared; Runtime must schedule its blink frame";
    EXPECT_TRUE(restored) << "Caret must reappear without input";
    EXPECT_LE(redraws, 6U) << "Caret animation must not redraw the canvas every owner pump";
    EXPECT_EQ(h.facade.readTextEditor().token, token);
    EXPECT_EQ(h.facade.readTextEditor().phase, runtime::TextPhase::kEditing);
    EXPECT_EQ(h.runtime.semanticObjectCount(), 0U);
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(), 0U);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kFinish).status, runtime::TextStatus::kApplied);
    ASSERT_TRUE(h.runtime.serviceFrameOpportunity(false, frame));
    EXPECT_EQ(darkPixels(), 0U);
}
TEST(FC02Geometry, SharedGraphemeDeletionAndNativeCompletionFailure) {
    Host h;
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kCreate).status, runtime::TextStatus::kApplied);
    ASSERT_EQ(h.input(runtime::TextInputKind::kReplace, u"A\u0301").status,
              runtime::TextStatus::kApplied);
    EXPECT_EQ(h.intent(runtime::TextIntentKind::kBackspace).status, runtime::TextStatus::kApplied);
    EXPECT_TRUE(h.facade.readTextEditor().projection.empty());
    EXPECT_EQ(h.runtime.semanticObjectCount(), 1U);
    ASSERT_EQ(h.input(runtime::TextInputKind::kBegin).status, runtime::TextStatus::kObserved);
    ASSERT_EQ(h.input(runtime::TextInputKind::kUpdate, u"preedit").status,
              runtime::TextStatus::kObserved);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kFinish).status, runtime::TextStatus::kQueued);
    const auto effect = h.facade.readTextEditor().finishEffect;
    const auto before = h.runtime.qualificationRuntime().submittedOperationCount();
    EXPECT_EQ(h.input(runtime::TextInputKind::kFinishFailed).status,
              runtime::TextStatus::kRejected);
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(), before);
    EXPECT_EQ(h.facade.readTextEditor().preedit, u"preedit");
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kFinish).status, runtime::TextStatus::kQueued);
    EXPECT_NE(h.facade.readTextEditor().finishEffect, effect);
    EXPECT_EQ(h.input(runtime::TextInputKind::kCommit, u"confirmed").status,
              runtime::TextStatus::kApplied);
    EXPECT_EQ(h.facade.readTextEditor().phase, runtime::TextPhase::kClosed);
}
TEST(FC02Geometry, CompleteCompositionKeepsEditorAndFinalizesReceipt) {
    Host h;
    using namespace runtime;
    ASSERT_EQ(h.intent(TextIntentKind::kCreate).status, TextStatus::kApplied);
    ASSERT_EQ(h.input(TextInputKind::kBegin).status, TextStatus::kObserved);
    ASSERT_EQ(h.input(TextInputKind::kUpdate, u"format").status, TextStatus::kObserved);
    ASSERT_EQ(h.intent(TextIntentKind::kCompleteComposition).status, TextStatus::kQueued);
    const auto request = h.request;
    ASSERT_EQ(h.input(TextInputKind::kCommit, u"format").status, TextStatus::kApplied);
    EXPECT_EQ(h.facade.readTextEditor().phase, TextPhase::kEditing);
    EXPECT_EQ(h.facade.textIntentReceipt(15, request)->status, TextStatus::kApplied);
    EXPECT_FALSE(h.facade.textIntentReceipt(15, request)->operation.isZero());
    const auto geometry = h.facade.readTextGeometry();
    ASSERT_TRUE(geometry.available);
    EXPECT_EQ(h.intent(TextIntentKind::kSelectAll).status, TextStatus::kObserved);
    EXPECT_FALSE(h.facade.readTextGeometry(geometry.token).available);
    EXPECT_FALSE(h.facade.readTextGeometry().selection.empty());
    EXPECT_EQ(h.intent(TextIntentKind::kSetWidth).status, TextStatus::kApplied);
    EXPECT_EQ(h.facade.readTextEditor().phase, TextPhase::kEditing);
    EXPECT_EQ(h.intent(TextIntentKind::kFinish).status, TextStatus::kApplied);
}
TEST(FC02Geometry, TextToolCreatesAndSelectsWithoutInkAndMissingGlyphIsExplicit) {
    Host h;
    using namespace runtime;
    CanvasControlRequest tool;
    tool.clientId = 19;
    tool.requestId = 1;
    tool.target = h.facade.mountedCanvasTargets().front();
    tool.payload.kind = CanvasControlPayloadKind::kSelectTool;
    tool.payload.tool = CanvasToolKind::kText;
    ASSERT_EQ(h.facade.submitCanvasControl(tool).state, ProductControlState::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    const auto pointer = [&](std::uint64_t seq, input::PointerPhase phase, float x) {
        input::PlatformPointerBatch b;
        b.samples.push_back({17,
                             9,
                             seq,
                             seq * 1000,
                             x,
                             30,
                             0,
                             0,
                             0,
                             {},
                             {},
                             input::SampleProvenance::kConfirmedCurrent,
                             phase});
        return h.runtime.submit(b);
    };
    ASSERT_TRUE(pointer(1, input::PointerPhase::kDown, 20));
    ASSERT_TRUE(pointer(2, input::PointerPhase::kUp, 20));
    EXPECT_EQ(h.facade.readTextEditor().phase, TextPhase::kEditing);
    EXPECT_EQ(h.runtime.semanticObjectCount(), 0U);
    ASSERT_EQ(h.input(TextInputKind::kReplace, u"Canvas").status, TextStatus::kApplied);
    ASSERT_TRUE(pointer(3, input::PointerPhase::kDown, 20));
    ASSERT_TRUE(pointer(4, input::PointerPhase::kMove, 65));
    ASSERT_TRUE(pointer(5, input::PointerPhase::kUp, 65));
    EXPECT_GT(h.facade.readTextEditor().selection.length, 0U);
    EXPECT_EQ(h.runtime.semanticObjectCount(), 1U);
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(), 1U);
    ASSERT_EQ(h.input(TextInputKind::kReplace, u"\u4f60\u597d").status, TextStatus::kApplied);
    const auto g = h.facade.readTextGeometry();
    EXPECT_FALSE(g.available);
    ASSERT_FALSE(g.diagnostics.empty());
    EXPECT_EQ(g.diagnostics.front(), "font-glyph-unavailable");
    EXPECT_EQ(h.facade.readTextEditor().projection.substr(0, 2), u"\u4f60\u597d");
}

TEST(FC02Geometry, HostFontChinesePreeditAndCanonicalUseActualGlyphs) {
    Host h(true);
    using namespace runtime;
    const std::u16string sample = u"\u4f60\u597d\uff0c\u4e16\u754c\uff01 Axiom "
                                  u"\u4e2d\u6587\u8f93\u5165\u6d4b\u8bd5 123 \u7e41\u9ad4\u9f8d";
    ASSERT_EQ(h.intent(TextIntentKind::kCreate).status, TextStatus::kApplied);
    ASSERT_EQ(h.input(TextInputKind::kBegin).status, TextStatus::kObserved);
    ASSERT_EQ(h.input(TextInputKind::kUpdate, sample).status, TextStatus::kObserved);
    const auto preedit = h.facade.readTextGeometry();
    ASSERT_TRUE(preedit.available) << "Host font must shape full Chinese/Latin preedit";
    EXPECT_TRUE(preedit.diagnostics.empty());
    EXPECT_EQ(h.runtime.semanticObjectCount(), 0U);
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(), 0U);
    ASSERT_EQ(h.input(TextInputKind::kCommit, sample).status, TextStatus::kApplied);
    EXPECT_EQ(h.facade.readTextEditor().projection, sample);
    EXPECT_TRUE(h.facade.readTextGeometry().available);
    EXPECT_EQ(h.runtime.semanticObjectCount(), 1U);
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(), 1U);
    runtime::RuntimeFrameOpportunity frame;
    ASSERT_TRUE(h.runtime.serviceFrameOpportunity(false, frame));
    std::vector<std::uint8_t> pixels(256 * 256 * 4);
    ASSERT_TRUE(h.runtime.readCanonicalRgba(pixels));
    std::size_t dark = 0;
    for (std::size_t i = 0; i < pixels.size(); i += 4)
        if (pixels[i] < 200 && pixels[i + 1] < 200 && pixels[i + 2] < 200)
            ++dark;
    EXPECT_GT(dark, 100U);
    EXPECT_EQ(h.intent(TextIntentKind::kFinish).status, TextStatus::kApplied);
}
TEST(FC02Geometry, TextFrameShowsWrapExtentAfterEditingEnds) {
    Host h(true);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kCreate).status, runtime::TextStatus::kApplied);
    ASSERT_EQ(h.input(runtime::TextInputKind::kReplace, u"A").status, runtime::TextStatus::kApplied);
    runtime::TextIntent width;
    width.clientId = 15;
    width.requestId = ++h.request;
    width.target = h.facade.mountedCanvasTargets().front();
    width.token = h.facade.readTextEditor().token;
    width.kind = runtime::TextIntentKind::kSetWidth;
    width.width = 180;
    ASSERT_EQ(h.facade.submitTextIntent(width).status, runtime::TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kFinish).status, runtime::TextStatus::kApplied);
    const auto operations = h.runtime.qualificationRuntime().submittedOperationCount();
    runtime::RuntimeFrameOpportunity frame;
    ASSERT_TRUE(h.runtime.serviceFrameOpportunity(false, frame));
    std::vector<std::uint8_t> pixels(256 * 256 * 4);
    ASSERT_TRUE(h.runtime.readCanonicalRgba(pixels));
    std::size_t outline = 0;
    // Text starts at x=20 with width=180. Its right border is far from glyph A.
    for (std::size_t y = 30; y < 50; ++y)
        for (std::size_t x = 199; x <= 201; ++x) {
            const auto i = (y * 256 + x) * 4;
            if (pixels[i+2] > pixels[i]+30 && pixels[i+2] > pixels[i+1]+30 && pixels[i] < 200) ++outline;
        }
    EXPECT_GT(outline, 8U) << "The selected text outline must show the persisted wrap width";
    EXPECT_EQ(h.runtime.semanticObjectCount(), 1U);
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(), operations);
}

TEST(FC02Geometry, CjkCaretStaysInsideItsLineAndTextFrame) {
    runtime::MemoryResourceProvider resources;
    const semantic::ResourceId font{foundation::ObjectId::fromUint64(0xFC0202)};
    std::ifstream file(FC02_HOST_FONT, std::ios::binary);
    resources.publish(font.value, {std::istreambuf_iterator<char>(file), {}});
    text::RichTextLayoutService service(resources, {300, 1});
    service.registerFont({font, std::string(platform::kHostTextFontSha256), 0});
    const auto object = foundation::ObjectId::fromUint64(701);
    for (const double size : {16.0, 32.0}) {
        for (const bool bulleted : {false, true}) {
            semantic::TextStyle style{font, size, 400, false, false, {0, 0, 0, 1}};
            semantic::RichTextContent content;
            content.layout = semantic::RichTextLayout{300};
            content.document.paragraphs = {
                {foundation::ObjectId::fromUint64(702),
                 {semantic::ParagraphAlignment::kLeft, 1, 0, 0, bulleted},
                 {{"232323123", style}}},
                {foundation::ObjectId::fromUint64(703),
                 {semantic::ParagraphAlignment::kLeft, 1, 7, 0, bulleted},
                 {{"\xe4\xbd\xa0\xe5\xa5\xbd", style}}}};
            const auto layout = service.resolve(object, content);
            ASSERT_TRUE(layout->diagnostics.empty());
            ASSERT_EQ(layout->lines.size(), 2U);
            for (const std::uint32_t offset : {0U, 9U, 10U, 12U}) {
                const auto geometry = service.editingGeometry(object, content, offset, 0);
                ASSERT_TRUE(geometry.available);
                const auto& line = layout->lines[offset < 10 ? 0 : 1];
                SCOPED_TRACE(::testing::Message() << "size=" << size << " list=" << bulleted
                    << " offset=" << offset << " caret=" << geometry.caret.top << ","
                    << geometry.caret.bottom << " line=" << line.bounds.top << ","
                    << line.bounds.bottom << " frame=" << layout->localBounds.top << ","
                    << layout->localBounds.bottom);
                EXPECT_GE(geometry.caret.top, line.bounds.top - 0.01F);
                EXPECT_LE(geometry.caret.bottom, line.bounds.bottom + 0.01F);
                EXPECT_GT(geometry.caret.bottom - geometry.caret.top, 0);
            }
        }
    }
}


TEST(FC02Formatting, LeafPatchPreservesSelectionStylesAndUndo) {
    Host h; using namespace runtime;
    ASSERT_EQ(h.intent(TextIntentKind::kCreate).status,TextStatus::kApplied);
    ASSERT_EQ(h.input(TextInputKind::kReplace,u"ABC").status,TextStatus::kApplied);
    ASSERT_EQ(h.intent(TextIntentKind::kSelectAll).status,TextStatus::kObserved);
    TextIntent format; format.kind=TextIntentKind::kFormat;format.clientId=15;
    format.requestId=++h.request;format.target=h.facade.mountedCanvasTargets().front();
    format.token=h.facade.readTextEditor().token;format.format.color=std::array<float,4>{0.2F,0.6F,0.8F,0.7F};
    ASSERT_EQ(h.facade.submitTextIntent(format).status,TextStatus::kQueued);ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_EQ(h.facade.textIntentReceipt(15,h.request)->status,TextStatus::kApplied);
    EXPECT_FLOAT_EQ((*h.facade.readTextEditor().format.color)[1],0.6F);
    EXPECT_DOUBLE_EQ(*h.facade.readTextEditor().format.fontSize,16);
    format.requestId=++h.request;format.token=h.facade.readTextEditor().token;format.format={};
    format.format.strikethrough=true;format.format.bulleted=true;
    ASSERT_EQ(h.facade.submitTextIntent(format).status,TextStatus::kQueued);ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_EQ(h.facade.textIntentReceipt(15,h.request)->status,TextStatus::kApplied);
    EXPECT_EQ(h.facade.readTextEditor().format.strikethrough,true);
    EXPECT_EQ(h.facade.readTextEditor().format.bulleted,true);
    EXPECT_EQ(h.facade.readTextEditor().projection,u"ABC");
    EXPECT_EQ(h.facade.readTextEditor().selection.length,3U);
    ASSERT_TRUE(h.runtime.qualificationRuntime().undo());
    EXPECT_EQ(h.facade.readTextEditor().format.strikethrough,false);
    EXPECT_EQ(h.facade.readTextEditor().format.bulleted,false);
    EXPECT_FLOAT_EQ((*h.facade.readTextEditor().format.color)[1],0.6F);
}

TEST(FC02Formatting, ListAndStrikeChangeSharedLayoutAndCaret) {
    Host h;using namespace runtime;
    ASSERT_EQ(h.intent(TextIntentKind::kCreate).status,TextStatus::kApplied);
    ASSERT_EQ(h.input(TextInputKind::kReplace,u"ABC").status,TextStatus::kApplied);
    ASSERT_EQ(h.intent(TextIntentKind::kSelectAll).status,TextStatus::kObserved);
    const auto before=h.facade.readTextGeometry();ASSERT_TRUE(before.available);
    TextIntent f;f.kind=TextIntentKind::kFormat;f.clientId=15;f.requestId=++h.request;
    f.target=h.facade.mountedCanvasTargets().front();f.token=h.facade.readTextEditor().token;
    f.format.strikethrough=true;f.format.bulleted=true;
    ASSERT_EQ(h.facade.submitTextIntent(f).status,TextStatus::kQueued);ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_EQ(h.facade.textIntentReceipt(15,h.request)->status,TextStatus::kApplied);
    const auto after=h.facade.readTextGeometry();ASSERT_TRUE(after.available);
    EXPECT_GT(after.caret[0],before.caret[0]+8);
    EXPECT_NE(after.token.layout,before.token.layout);
    RuntimeFrameOpportunity frame;ASSERT_TRUE(h.runtime.serviceFrameOpportunity(false,frame));
    std::vector<std::uint8_t> pixels(256*256*4);ASSERT_TRUE(h.runtime.readCanonicalRgba(pixels));
    std::size_t marker=0;
    for(std::size_t y=35;y<48;++y)for(std::size_t x=24;x<32;++x){const auto j=(y*256+x)*4;if(pixels[j]<128 && pixels[j+1]<128 && pixels[j+2]<128)++marker;}
    EXPECT_GT(marker,3U);
}

TEST(FC02Formatting, CjkBoldItalicKeepsVisibleGlyphsAndCaret) {
    Host h(true);using namespace runtime;
    ASSERT_EQ(h.intent(TextIntentKind::kCreate).status,TextStatus::kApplied);
    ASSERT_EQ(h.input(TextInputKind::kReplace,u"\u4f60\u597d Axiom").status,TextStatus::kApplied);
    ASSERT_EQ(h.intent(TextIntentKind::kSelectAll).status,TextStatus::kObserved);
    TextIntent f;f.kind=TextIntentKind::kFormat;f.clientId=15;f.requestId=++h.request;f.target=h.facade.mountedCanvasTargets().front();f.token=h.facade.readTextEditor().token;f.format.bold=true;f.format.italic=true;
    ASSERT_EQ(h.facade.submitTextIntent(f).status,TextStatus::kQueued);ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_EQ(h.facade.textIntentReceipt(15,h.request)->status,TextStatus::kApplied);
    const auto g=h.facade.readTextGeometry();EXPECT_TRUE(g.available);EXPECT_TRUE(g.diagnostics.empty());
}

TEST(FC02Formatting, MixedSelectionReportsAnySelectedEffectAndClearsItAtomically) {
    Host h(true);
    using namespace runtime;
    ASSERT_EQ(h.intent(TextIntentKind::kCreate).status, TextStatus::kApplied);
    ASSERT_EQ(h.input(TextInputKind::kReplace, u"ABCD").status, TextStatus::kApplied);
    const auto select = [&](TextRange range) {
        const auto editor = h.facade.readTextEditor();
        TextInputEvent e;
        e.token = editor.token;
        e.sequence = editor.nextInputSequence;
        e.kind = TextInputKind::kSelection;
        e.range = range;
        EXPECT_EQ(h.facade.submitTextInput(e).status, TextStatus::kQueued);
        EXPECT_TRUE(h.runtime.ownerPump());
        EXPECT_EQ(h.facade.textInputReceipt(e.token, e.sequence)->status, TextStatus::kObserved);
    };
    const auto format = [&](bool enabled) {
        TextIntent f;
        f.kind = TextIntentKind::kFormat;
        f.clientId = 15;
        f.requestId = ++h.request;
        f.target = h.facade.mountedCanvasTargets().front();
        f.token = h.facade.readTextEditor().token;
        f.format.bold = enabled;
        f.format.italic = enabled;
        f.format.underline = enabled;
        f.format.strikethrough = enabled;
        EXPECT_EQ(h.facade.submitTextIntent(f).status, TextStatus::kQueued);
        EXPECT_TRUE(h.runtime.ownerPump());
        EXPECT_EQ(h.facade.textIntentReceipt(15, f.requestId)->status, TextStatus::kApplied);
    };
    select({1, 2});
    format(true);
    select({0, 4}); // Plain first run; effects are only in the middle.
    for (int read = 0; read < 3; ++read) {
        const auto editor = h.facade.readTextEditor();
        EXPECT_EQ(editor.format.bold, true);
        EXPECT_EQ(editor.format.italic, true);
        EXPECT_EQ(editor.format.underline, true);
        EXPECT_EQ(editor.format.strikethrough, true);
        EXPECT_EQ(editor.selection, (TextRange{0, 4}));
    }
    // End-exclusive boundaries must not inspect the adjacent styled run.
    select({0, 1});
    EXPECT_EQ(h.facade.readTextEditor().format.bold, false);
    select({3, 1});
    EXPECT_EQ(h.facade.readTextEditor().format.italic, false);
    select({1, 1}); // Start exactly on the styled run, not its plain predecessor.
    EXPECT_EQ(h.facade.readTextEditor().format.bold, true);
    select({0, 4});
    format(false);
    EXPECT_EQ(h.facade.readTextEditor().format.bold, false);
    EXPECT_EQ(h.facade.readTextEditor().format.italic, false);
    EXPECT_EQ(h.facade.readTextEditor().format.underline, false);
    EXPECT_EQ(h.facade.readTextEditor().format.strikethrough, false);
    EXPECT_TRUE(h.runtime.qualificationRuntime().undo());
    EXPECT_EQ(h.facade.readTextEditor().projection, u"ABCD");
    select({0, 4});
    EXPECT_EQ(h.facade.readTextEditor().format.bold, true);
}

TEST(FC02Formatting, MixedParagraphSelectionReportsAnyBulletAndExcludesEndParagraph) {
    Host h(true);
    using namespace runtime;
    ASSERT_EQ(h.intent(TextIntentKind::kCreate).status, TextStatus::kApplied);
    ASSERT_EQ(h.input(TextInputKind::kReplace, u"plain\nlist").status, TextStatus::kApplied);
    TextIntent f;
    f.kind = TextIntentKind::kFormat;
    f.clientId = 15;
    f.requestId = ++h.request;
    f.target = h.facade.mountedCanvasTargets().front();
    f.token = h.facade.readTextEditor().token;
    f.format.bulleted = true;
    ASSERT_EQ(h.facade.submitTextIntent(f).status, TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_EQ(h.facade.textIntentReceipt(15, f.requestId)->status, TextStatus::kApplied);
    ASSERT_EQ(h.intent(TextIntentKind::kSelectAll).status, TextStatus::kObserved);
    EXPECT_EQ(h.facade.readTextEditor().format.bulleted, true);
    const auto editor = h.facade.readTextEditor();
    TextInputEvent e;
    e.token = editor.token;
    e.sequence = editor.nextInputSequence;
    e.kind = TextInputKind::kSelection;
    e.range = {0, 6}; // Newline selected; next paragraph starts at exclusive end.
    ASSERT_EQ(h.facade.submitTextInput(e).status, TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    EXPECT_EQ(h.facade.readTextEditor().format.bulleted, false);
}

TEST(FC02Formatting, BoldAndItalicChangeRealCanonicalPixels) {
    using namespace runtime;
    const auto draw = [](bool bold, bool italic) {
        Host h(true);
        EXPECT_EQ(h.intent(TextIntentKind::kCreate).status, TextStatus::kApplied);
        EXPECT_EQ(h.input(TextInputKind::kReplace, u"Axiom \u4f60\u597d").status, TextStatus::kApplied);
        EXPECT_EQ(h.intent(TextIntentKind::kSelectAll).status, TextStatus::kObserved);
        TextIntent f;
        f.kind = TextIntentKind::kFormat;
        f.clientId = 15;
        f.requestId = ++h.request;
        f.target = h.facade.mountedCanvasTargets().front();
        f.token = h.facade.readTextEditor().token;
        f.format.bold = bold;
        f.format.italic = italic;
        EXPECT_EQ(h.facade.submitTextIntent(f).status, TextStatus::kQueued);
        EXPECT_TRUE(h.runtime.ownerPump());
        EXPECT_TRUE(h.facade.readTextGeometry().available);
        EXPECT_EQ(h.intent(TextIntentKind::kFinish).status, TextStatus::kApplied);
        RuntimeFrameOpportunity frame;
        EXPECT_TRUE(h.runtime.serviceFrameOpportunity(false, frame));
        std::vector<std::uint8_t> pixels(256 * 256 * 4);
        EXPECT_TRUE(h.runtime.readCanonicalRgba(pixels));
        return pixels;
    };
    const auto plain = draw(false, false);
    const auto bold = draw(true, false);
    const auto italic = draw(false, true);
    const auto both = draw(true, true);
    EXPECT_NE(plain, bold) << "Bold must change glyph pixels, not only stored metadata";
    EXPECT_NE(plain, italic) << "Italic must change glyph pixels";
    EXPECT_NE(bold, both);
    EXPECT_NE(italic, both);
}

TEST(FC02Formatting, HostHandwritingShapesMixedTextAndPreservesLegacyFontIdentity) {
    Host h(true);
    using namespace runtime;
    const auto sc = foundation::ObjectId::fromUint64(0xFC0202);
    const auto legacy = foundation::ObjectId::fromUint64(0xFC0310);
    const auto fallback = foundation::ObjectId::fromUint64(0xFC0311);
    const auto handwriting = foundation::ObjectId::fromUint64(0xFC0312);
    const auto* legacyEntry = h.runtime.resources().find(legacy);
    const auto* handwritingEntry = h.runtime.resources().find(handwriting);
    ASSERT_NE(legacyEntry, nullptr);
    EXPECT_EQ(legacyEntry->resource_revision, 1U);
    EXPECT_EQ(legacyEntry->layout_version, 1U);
    EXPECT_FALSE(semantic::fontFallbackResource(legacyEntry->metadata));
    ASSERT_NE(handwritingEntry, nullptr);
    EXPECT_EQ(handwritingEntry->content_hash, legacyEntry->content_hash);
    EXPECT_EQ(semantic::fontFallbackResource(handwritingEntry->metadata), semantic::ResourceId{fallback});
    ASSERT_TRUE(h.facade.readFontResourceStatus(fallback).has_value());

    ASSERT_EQ(h.intent(TextIntentKind::kCreate).status, TextStatus::kApplied);
    const auto options = h.facade.readTextEditor().fonts;
    ASSERT_EQ(options.size(), 5U);
    ASSERT_EQ(options.front().name, "Noto Sans CJK SC");
    EXPECT_EQ(h.facade.readTextEditor().format.font, sc);
    ASSERT_EQ(h.input(TextInputKind::kReplace,
                      u"Canvas 123 \u7b80\u4f53\u7e41\u9ad4 \u65e5\u672c\u8a9e\u304b\u306a \u00dcbergr\u00f6\u00dfe").status,
              TextStatus::kApplied);
    ASSERT_EQ(h.intent(TextIntentKind::kSelectAll).status, TextStatus::kObserved);
    TextIntent format;
    format.kind = TextIntentKind::kFormat;
    format.clientId = 15;
    format.requestId = ++h.request;
    format.target = h.facade.mountedCanvasTargets().front();
    format.token = h.facade.readTextEditor().token;
    format.format.font = handwriting;
    ASSERT_EQ(h.facade.submitTextIntent(format).status, TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    EXPECT_EQ(h.facade.readTextEditor().format.font, handwriting);
    const auto geometry = h.facade.readTextGeometry();
    EXPECT_TRUE(geometry.available);
    EXPECT_TRUE(geometry.diagnostics.empty());
    ASSERT_EQ(h.intent(TextIntentKind::kFinish).status, TextStatus::kApplied);
}

TEST(FC02Formatting, HostHandwritingUsesNotoWhenXiaolaiIsMissing) {
    namespace fs = std::filesystem;
    using namespace runtime;
    const auto root = fs::temp_directory_path() / ("axiom-font-catalog-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(fs::create_directories(root / "Excalifont"));
    struct TempCatalog {
        fs::path path;
        ~TempCatalog() { std::error_code error; fs::remove_all(path, error); }
    } catalog{root};
    const fs::path fontFile = "Excalifont/Excalifont-Regular.ttf";
    ASSERT_TRUE(fs::copy_file(fs::path(FC02_FONT_CATALOG_ROOT) / fontFile, root / fontFile));

    Host h(true, root, root / "axiom-font.otf");
    const auto noto = foundation::ObjectId::fromUint64(0xFC0202);
    const auto handwriting = foundation::ObjectId::fromUint64(0xFC0313);
    const auto resource = h.facade.readFontResourceStatus(handwriting);
    ASSERT_TRUE(resource);
    EXPECT_EQ(resource->family, "Excalifont");
    EXPECT_EQ(resource->fallback, noto);
    ASSERT_EQ(h.facade.readFontResourceStatus(noto)->status, FontResourceStatus::kMissing);
    EXPECT_EQ(h.facade.readTextCreationDefaults().font, handwriting);
    ASSERT_EQ(h.intent(TextIntentKind::kCreate).status, TextStatus::kApplied);
    ASSERT_EQ(h.input(TextInputKind::kReplace, u"Canvas 123").status, TextStatus::kApplied);
    ASSERT_TRUE(h.facade.readTextGeometry().available);
    ASSERT_EQ(h.intent(TextIntentKind::kFinish).status, TextStatus::kApplied);

    std::ifstream file(FC02_HOST_FONT, std::ios::binary);
    ASSERT_TRUE(file);
    ASSERT_TRUE(h.runtime.publishResource(noto, {std::istreambuf_iterator<char>(file), {}}));
    ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_EQ(h.intent(TextIntentKind::kCreate).status, TextStatus::kApplied);
    ASSERT_EQ(h.input(TextInputKind::kReplace, u"Canvas 123 \u4e2d\u6587").status, TextStatus::kApplied);
    EXPECT_EQ(h.facade.readTextEditor().format.font, handwriting);
    const auto geometry = h.facade.readTextGeometry();
    EXPECT_TRUE(geometry.available);
    EXPECT_TRUE(geometry.diagnostics.empty());
    ASSERT_EQ(h.intent(TextIntentKind::kFinish).status, TextStatus::kApplied);
}

TEST(FC08SectionTextGeometry, DoubleClickGroupedShapeEntersScopeBeforeTextEditing) {
    Host h(true);auto a=labelShape();a.content=semantic::ShapeContent{1,80,60};
    auto b=a;b.id=foundation::ObjectId::fromUint64(8812);b.placement.order_key=semantic::OrderKey({2});b.transform.tx=150;
    seedShape(h,a);
    const semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(8813)},
        semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,semantic::InsertObjectsOp{{b}}};
    ASSERT_EQ(h.runtime.applyExternalOperation(seed,semantic::ApplySource::kRemoteSync).disposition,semantic::ApplyDisposition::kApplied);
    const auto group=foundation::ObjectId::fromUint64(8814);
    ASSERT_EQ(h.facade.groupObjects({a.id,b.id},group,1,8815).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_EQ(h.facade.setSelectionMode(true,2,h.facade.readRuntimeState().identity.runtimeGeneration,8815).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    runtime::TextIntent edit;edit.clientId=8815;edit.target=h.facade.mountedCanvasTargets().front();
    edit.kind=runtime::TextIntentKind::kEditAtPoint;edit.viewX=40;edit.viewY=50;edit.requestId=3;
    ASSERT_EQ(h.facade.submitTextIntent(edit).status,runtime::TextStatus::kQueued);ASSERT_TRUE(h.runtime.ownerPump());
    EXPECT_EQ(h.facade.readSelectionSummary().groupScope,group);EXPECT_EQ(h.facade.readSelectionSummary().primary,a.id);
    EXPECT_EQ(h.facade.readTextEditor().phase,runtime::TextPhase::kClosed);
    edit.requestId=4;ASSERT_EQ(h.facade.submitTextIntent(edit).status,runtime::TextStatus::kQueued);ASSERT_TRUE(h.runtime.ownerPump());
    EXPECT_EQ(h.facade.readTextEditor().phase,runtime::TextPhase::kEditing);
    EXPECT_EQ(h.facade.readTextEditor().token.object,a.id);
    EXPECT_TRUE(h.runtime.close());
}

TEST(FC08SectionTextGeometry, WrappedShapeEditingFollowsAncestorWorldPose) {
    Host h(true);auto record=labelShape();seedShape(h,record);
    const auto edit=[&](float x,float y) {
        runtime::TextIntent intent;intent.clientId=15;intent.requestId=++h.request;
        intent.target=h.facade.mountedCanvasTargets().front();intent.kind=runtime::TextIntentKind::kEditAtPoint;
        intent.viewX=x;intent.viewY=y;
        EXPECT_EQ(h.facade.submitTextIntent(intent).status,runtime::TextStatus::kQueued);
        EXPECT_TRUE(h.runtime.ownerPump());EXPECT_EQ(h.facade.textIntentReceipt(15,h.request)->status,runtime::TextStatus::kApplied);
    };
    edit(120,90);ASSERT_EQ(h.input(runtime::TextInputKind::kReplace,u"Section child text").status,runtime::TextStatus::kApplied);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kFinish).status,runtime::TextStatus::kApplied);
    edit(120,90);const auto before=h.facade.readTextGeometry();ASSERT_TRUE(before.available);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kFinish).status,runtime::TextStatus::kApplied);
    runtime::SectionIntent wrap;wrap.action=runtime::SectionAction::kWrap;wrap.objects={record.id};
    wrap.objectId=foundation::ObjectId::fromUint64(6001);
    ASSERT_EQ(h.facade.submitSectionIntent(wrap,1,8806).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(h.runtime.ownerPump());
    runtime::CanvasControlRequest move;move.clientId=8806;move.requestId=2;move.target=h.facade.mountedCanvasTargets()[0];
    move.payload.kind=runtime::CanvasControlPayloadKind::kSelectedTransform;move.payload.transform={1,0,0,1,30,40};
    ASSERT_EQ(h.facade.submitCanvasControl(move).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(h.runtime.ownerPump());
    edit(150,130);const auto after=h.facade.readTextGeometry();ASSERT_TRUE(after.available);
    EXPECT_NEAR(after.caret[0]-before.caret[0],30,0.01F);EXPECT_NEAR(after.caret[1]-before.caret[1],40,0.01F);
}
TEST(FC08SectionTextGeometry, MetadataTitleUsesRegisteredFontAndDrawsGlyphPixels) {
    Host h(true);
    runtime::SectionIntent intent;intent.objectId=foundation::ObjectId::fromUint64(6002);
    intent.content.title="Section title";intent.transform.tx=10;intent.transform.ty=10;
    ASSERT_EQ(h.facade.submitSectionIntent(intent,1,8807).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    const auto before=h.facade.readSection(intent.objectId);
    EXPECT_TRUE(before.titleLayoutReady);EXPECT_GT(before.titleGlyphCount,0U);EXPECT_TRUE(before.titleDiagnostics.empty());
    runtime::RuntimeFrameOpportunity frame;ASSERT_TRUE(h.runtime.serviceFrameOpportunity(false,frame));
    std::vector<std::uint8_t> titlePixels(256*256*4);ASSERT_TRUE(h.runtime.readCanonicalRgba(titlePixels));
    intent.action=runtime::SectionAction::kRename;intent.content.title="";
    ASSERT_EQ(h.facade.submitSectionIntent(intent,2,8807).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());ASSERT_TRUE(h.runtime.serviceFrameOpportunity(false,frame));
    std::vector<std::uint8_t> blankPixels(titlePixels.size());ASSERT_TRUE(h.runtime.readCanonicalRgba(blankPixels));
    EXPECT_NE(titlePixels,blankPixels)<<"Plain metadata titles must produce glyph pixels";
}
TEST(FC08SectionTextGeometry, LateFontPublicationRefreshesMetadataTitle) {
    runtime::RuntimeCompositionCore composition;ASSERT_TRUE(composition.open());ASSERT_TRUE(composition.bindSurface(256,256));
    auto& facade=composition.controlFacade();runtime::SectionIntent intent;
    intent.objectId=foundation::ObjectId::fromUint64(6003);intent.content.title="Late font";
    ASSERT_EQ(facade.submitSectionIntent(intent,1,8807).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(composition.ownerPump());EXPECT_FALSE(facade.readSection(intent.objectId).titleLayoutReady);
    const auto generation=composition.readback().semanticGeneration;
    ASSERT_TRUE(platform::bindHostTextFonts(composition,FC02_HOST_FONT,FC02_FONT_CATALOG_ROOT));
    const auto after=facade.readSection(intent.objectId);
    EXPECT_EQ(composition.readback().semanticGeneration,generation);EXPECT_TRUE(after.titleLayoutReady);
    EXPECT_GT(after.titleGlyphCount,0U);EXPECT_TRUE(after.titleDiagnostics.empty());
}

void selectTestRegion(Host& h,float x,float y,float right,float bottom) {
    ASSERT_EQ(h.facade.setSelectionAcquisitionMode(runtime::CanvasSelectionMode::kRectangle,++h.request,6001).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    const auto send=[&](input::PointerPhase phase,float px,float py) {
        input::PlatformPointerSample p;p.source=6001;p.pointer=1;p.sequence=++h.request;p.timestampNs=h.request*1000000;
        p.phase=phase;p.x=px;p.y=py;input::PlatformPointerBatch batch;batch.samples={p};return h.runtime.submit(batch);
    };
    ASSERT_TRUE(send(input::PointerPhase::kDown,x,y));ASSERT_TRUE(send(input::PointerPhase::kMove,right,bottom));
    ASSERT_TRUE(send(input::PointerPhase::kUp,right,bottom));
}
TEST(SelectionBatch2Text, RealFontTextRegionUsesPublishedLayoutNotWrapBox) {
    Host h;ASSERT_TRUE(h.runtime.registerSource(6001));
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kCreate).status,runtime::TextStatus::kApplied);
    ASSERT_EQ(h.input(runtime::TextInputKind::kReplace,u"Hello").status,runtime::TextStatus::kApplied);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kFinish).status,runtime::TextStatus::kApplied);
    const auto before=h.runtime.readback();const auto target=h.facade.mountedCanvasTargets().front();
    const auto flags=h.facade.readCanvasControlSnapshot(target);
    selectTestRegion(h,18,28,85,65);
    auto state=h.facade.readCanvasControlSnapshot(target);EXPECT_EQ(state.selectionQueryStatus,runtime::SelectionQueryStatus::kComplete);
    ASSERT_EQ(state.selectedObjectCount,1U);
    EXPECT_EQ(h.runtime.qualificationRuntime().qualificationObjectRecord(*state.selectedObject)->kind,semantic::ObjectKind::kRichText);
    selectTestRegion(h,170,35,185,45);EXPECT_EQ(h.facade.readCanvasControlSnapshot(target).selectedObjectCount,0U);
    const auto after=h.runtime.readback();EXPECT_EQ(after.semanticGeneration,before.semanticGeneration);
    const auto unchanged=h.facade.readCanvasControlSnapshot(target);EXPECT_EQ(unchanged.lastAppliedOperation,flags.lastAppliedOperation);
    EXPECT_EQ(unchanged.canUndo,flags.canUndo);EXPECT_EQ(unchanged.canRedo,flags.canRedo);
}
TEST(SelectionBatch2Text, RealStickyRichTextChildIsOneUserFacingRoot) {
    Host h;ASSERT_TRUE(h.runtime.registerSource(6001));
    semantic::ObjectRecord record;record.id=foundation::ObjectId::fromUint64(9901);record.kind=semantic::ObjectKind::kSticky;
    record.kind_version=1;record.placement.order_key=semantic::OrderKey({1});record.transform.tx=20;record.transform.ty=30;
    record.content=semantic::StickyContent{200,200};seedSticky(h,record);
    runtime::TextIntent edit;edit.kind=runtime::TextIntentKind::kEditAtPoint;edit.object=record.id;edit.viewX=40;edit.viewY=50;
    edit.clientId=15;edit.requestId=++h.request;edit.target=h.facade.mountedCanvasTargets().front();
    ASSERT_EQ(h.facade.submitTextIntent(edit).status,runtime::TextStatus::kQueued);ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_EQ(h.facade.textIntentReceipt(15,h.request)->status,runtime::TextStatus::kApplied);
    ASSERT_EQ(h.input(runtime::TextInputKind::kReplace,u"Sticky label").status,runtime::TextStatus::kApplied);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kFinish).status,runtime::TextStatus::kApplied);
    ASSERT_EQ(h.runtime.semanticObjectCount(),2U);const auto before=h.runtime.readback();
    selectTestRegion(h,10,20,230,240);
    EXPECT_EQ(h.facade.readSection().selectedRoots,std::vector{record.id});
    EXPECT_EQ(h.facade.readCanvasControlSnapshot(edit.target).selectionQueryStatus,runtime::SelectionQueryStatus::kComplete);
    EXPECT_EQ(h.runtime.readback().semanticGeneration,before.semanticGeneration);EXPECT_EQ(h.runtime.semanticObjectCount(),2U);
}

TEST(SelectionBatch2Text, UnavailableFontGeometryDoesNotBecomeAnEmptySuccessfulQuery) {
    Host h;ASSERT_TRUE(h.runtime.registerSource(6001));
    // Retain the admitted font manifest without publishing its bytes in
    // a fresh composition, rather than manufacture a layout snapshot.
    runtime::RuntimeCompositionCore cold;ASSERT_TRUE(cold.open());ASSERT_TRUE(cold.bindSurface(256,256));
    ASSERT_TRUE(cold.bindManifest(h.runtime.resources().manifest,1));ASSERT_TRUE(cold.registerSource(6002));auto& facade=cold.controlFacade();
    runtime::StickyCreateRequest sticky;sticky.objectId=foundation::ObjectId::fromUint64(9970);sticky.transform.tx=200;sticky.transform.ty=200;sticky.content={30,30};
    ASSERT_EQ(facade.createSticky(sticky).state,runtime::ConnectorCommandState::kApplied);
    ASSERT_TRUE(cold.qualificationRuntime().setSelectionMode(true));ASSERT_TRUE(cold.qualificationRuntime().selectAtViewPoint(215,215));
    semantic::TextStyle style;style.font_resource_id=semantic::ResourceId{foundation::ObjectId::fromUint64(500)};style.font_size=16;style.weight=400;style.color={0,0,0,1};
    semantic::Paragraph paragraph;paragraph.id=foundation::ObjectId::fromUint64(9972);paragraph.style.alignment=semantic::ParagraphAlignment::kLeft;paragraph.style.line_height=1.2;paragraph.runs={{"missing font geometry",style}};
    semantic::RichTextContent text;text.document.paragraphs={paragraph};
    semantic::ObjectRecord record;record.id=foundation::ObjectId::fromUint64(9971);record.kind=semantic::ObjectKind::kRichText;record.kind_version=1;
    record.content=text;record.transform.tx=100;record.transform.ty=100;record.placement.order_key=semantic::OrderKey({2});
    semantic::Operation insert{semantic::OperationId{foundation::ObjectId::fromUint64(9973)},semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,semantic::InsertObjectsOp{{record}}};
    ASSERT_EQ(cold.applyExternalOperation(insert,semantic::ApplySource::kRemoteSync).disposition,semantic::ApplyDisposition::kApplied);
    ASSERT_EQ(facade.setSelectionAcquisitionMode(runtime::CanvasSelectionMode::kRectangle,1,6002).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(cold.ownerPump());
    std::uint64_t seq=0;const auto send=[&](input::PointerPhase phase,float x,float y) {
        input::PlatformPointerSample p;p.source=6002;p.pointer=1;p.sequence=++seq;p.timestampNs=seq*1000000;p.phase=phase;p.x=x;p.y=y;
        input::PlatformPointerBatch batch;batch.samples={p};return cold.submit(batch);
    };
    ASSERT_TRUE(send(input::PointerPhase::kDown,110,105));ASSERT_TRUE(send(input::PointerPhase::kMove,145,125));ASSERT_TRUE(send(input::PointerPhase::kUp,145,125));
    const auto state=facade.readCanvasControlSnapshot(facade.mountedCanvasTargets().front());
    EXPECT_EQ(state.selectionQueryStatus,runtime::SelectionQueryStatus::kPartial);
    EXPECT_EQ(facade.readSection().selectedRoots,std::vector{sticky.objectId});
    EXPECT_EQ(state.regionUnsupportedKinds,std::vector<std::uint32_t>{static_cast<unsigned>(semantic::ObjectKind::kRichText)});
    EXPECT_TRUE(cold.close());
}
TEST(SelectionBatch2Text, PartiallyAvailableMixedFontGeometryAlsoPreservesSelection) {
    Host h;ASSERT_TRUE(h.runtime.registerSource(6001));
    // Retain the admitted font manifest without publishing its bytes in
    // a fresh composition, rather than manufacture a layout snapshot.
    runtime::RuntimeCompositionCore cold;ASSERT_TRUE(cold.open());ASSERT_TRUE(cold.bindSurface(256,256));
    auto manifest=h.runtime.resources().manifest;auto missing=manifest.entries.front();
    missing.resource_id=semantic::ResourceId{foundation::ObjectId::fromUint64(501)};manifest.entries.push_back(missing);
    ASSERT_TRUE(cold.bindManifest(manifest,1));
    std::ifstream file(FC02_LATIN_FONT,std::ios::binary);std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(file),{}};
    ASSERT_FALSE(bytes.empty());ASSERT_TRUE(cold.publishResource(foundation::ObjectId::fromUint64(500),std::move(bytes)));ASSERT_TRUE(cold.ownerPump());
    ASSERT_TRUE(cold.registerSource(6002));auto& facade=cold.controlFacade();
    runtime::StickyCreateRequest sticky;sticky.objectId=foundation::ObjectId::fromUint64(9970);sticky.transform.tx=200;sticky.transform.ty=200;sticky.content={30,30};
    ASSERT_EQ(facade.createSticky(sticky).state,runtime::ConnectorCommandState::kApplied);
    ASSERT_TRUE(cold.qualificationRuntime().setSelectionMode(true));ASSERT_TRUE(cold.qualificationRuntime().selectAtViewPoint(215,215));
    semantic::TextStyle style;style.font_resource_id=semantic::ResourceId{foundation::ObjectId::fromUint64(500)};style.font_size=16;style.weight=400;style.color={0,0,0,1};
    semantic::Paragraph paragraph;paragraph.id=foundation::ObjectId::fromUint64(9972);paragraph.style.alignment=semantic::ParagraphAlignment::kLeft;paragraph.style.line_height=1.2;paragraph.runs={{"missing font geometry",style}};
    auto unavailable=paragraph;unavailable.id=foundation::ObjectId::fromUint64(9974);
    unavailable.runs.front().style.font_resource_id=semantic::ResourceId{foundation::ObjectId::fromUint64(501)};
    semantic::RichTextContent text;text.document.paragraphs={paragraph,unavailable};
    semantic::ObjectRecord record;record.id=foundation::ObjectId::fromUint64(9971);record.kind=semantic::ObjectKind::kRichText;record.kind_version=1;
    record.content=text;record.transform.tx=100;record.transform.ty=100;record.placement.order_key=semantic::OrderKey({2});
    semantic::Operation insert{semantic::OperationId{foundation::ObjectId::fromUint64(9973)},semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,semantic::InsertObjectsOp{{record}}};
    ASSERT_EQ(cold.applyExternalOperation(insert,semantic::ApplySource::kRemoteSync).disposition,semantic::ApplyDisposition::kApplied);
    ASSERT_EQ(facade.setSelectionAcquisitionMode(runtime::CanvasSelectionMode::kRectangle,1,6002).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(cold.ownerPump());
    std::uint64_t seq=0;const auto send=[&](input::PointerPhase phase,float x,float y) {
        input::PlatformPointerSample p;p.source=6002;p.pointer=1;p.sequence=++seq;p.timestampNs=seq*1000000;p.phase=phase;p.x=x;p.y=y;
        input::PlatformPointerBatch batch;batch.samples={p};return cold.submit(batch);
    };
    ASSERT_TRUE(send(input::PointerPhase::kDown,110,105));ASSERT_TRUE(send(input::PointerPhase::kMove,145,125));ASSERT_TRUE(send(input::PointerPhase::kUp,145,125));
    const auto state=facade.readCanvasControlSnapshot(facade.mountedCanvasTargets().front());
    EXPECT_EQ(state.selectionQueryStatus,runtime::SelectionQueryStatus::kPartial);
    EXPECT_EQ(facade.readSection().selectedRoots,std::vector{sticky.objectId});
    EXPECT_EQ(state.regionUnsupportedKinds,std::vector<std::uint32_t>{static_cast<unsigned>(semantic::ObjectKind::kRichText)});
    EXPECT_TRUE(cold.close());
}

TEST(SelectionBatch2Text, UnfilledShapeVisibleLabelParticipatesInRegionSelection) {
    Host h;ASSERT_TRUE(h.runtime.registerSource(6001));auto record=labelShape();record.kind_version=3;record.transform={};
    std::get<semantic::ShapeContent>(record.content).width=100;std::get<semantic::ShapeContent>(record.content).height=100;
    semantic::Paragraph paragraph;paragraph.id=foundation::ObjectId::fromUint64(9980);
    paragraph.style.alignment=semantic::ParagraphAlignment::kCenter;paragraph.style.line_height=1.2;
    semantic::TextStyle style;style.font_resource_id=semantic::ResourceId{foundation::ObjectId::fromUint64(500)};
    style.font_size=16;style.weight=400;style.color={0,0,0,1};paragraph.runs={{"AB",style}};
    semantic::RichTextContent label;label.layout=semantic::RichTextLayout{100};label.document.paragraphs={paragraph};std::get<semantic::ShapeContent>(record.content).label=label;
    record.properties.entries={{0x100U,semantic::FillStyleValue{semantic::NoFill{}}},
        {0x101U,semantic::StrokeStyleValue{semantic::SolidStroke{{0,0,0,1},2,semantic::StrokeCap::kButt,semantic::MiterJoin{4},semantic::SolidDash{}}}}};
    seedShape(h,record);ASSERT_EQ(h.runtime.semanticObjectCount(),1U);const auto before=h.runtime.readback();selectTestRegion(h,45,45,49,49);
    EXPECT_EQ(h.facade.readCanvasControlSnapshot(h.facade.mountedCanvasTargets().front()).selectionQueryStatus,runtime::SelectionQueryStatus::kComplete);
    EXPECT_EQ(h.facade.readSection().selectedRoots,std::vector{record.id});
    EXPECT_EQ(h.runtime.readback().semanticGeneration,before.semanticGeneration);
}
TEST(DefaultInteractions, TextFinishSelectsObjectInPointMode) {
    Host h(true); seedShape(h, labelShape());
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kCreate).status, runtime::TextStatus::kApplied);
    ASSERT_EQ(h.input(runtime::TextInputKind::kReplace, u"text").status, runtime::TextStatus::kApplied);
    const auto id=h.facade.readTextEditor().token.object;
    const auto operations=h.runtime.qualificationRuntime().submittedOperationCount();
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kFinish).status, runtime::TextStatus::kApplied);
    const auto state=h.facade.readCanvasControlSnapshot(h.facade.mountedCanvasTargets().front());
    EXPECT_EQ(state.tool,runtime::CanvasToolKind::kSelect);
    EXPECT_EQ(state.selectionAcquisitionMode,runtime::CanvasSelectionMode::kPoint);
    EXPECT_EQ(state.selectedObject,id);
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(),operations);
}
TEST(DefaultInteractions, CompositionFinishWaitsForNativeResultBeforeToolSwitch) {
    Host h(true); seedShape(h, labelShape());
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kCreate).status, runtime::TextStatus::kApplied);
    ASSERT_EQ(h.input(runtime::TextInputKind::kBegin).status,runtime::TextStatus::kObserved);
    ASSERT_EQ(h.input(runtime::TextInputKind::kUpdate,u"中文").status,runtime::TextStatus::kObserved);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kFinish).status,runtime::TextStatus::kQueued);
    EXPECT_EQ(h.facade.readCanvasControlSnapshot(h.facade.mountedCanvasTargets().front()).tool,runtime::CanvasToolKind::kText);
    const auto id=h.facade.readTextEditor().token.object;
    ASSERT_EQ(h.input(runtime::TextInputKind::kCommit,u"中文").status,runtime::TextStatus::kApplied);
    const auto state=h.facade.readCanvasControlSnapshot(h.facade.mountedCanvasTargets().front());
    EXPECT_EQ(state.tool,runtime::CanvasToolKind::kSelect);
    EXPECT_EQ(state.selectedObject,id);
}
TEST(DefaultInteractions, FailedCompositionFinishKeepsEditorAndTool) {
    Host h(true); seedShape(h, labelShape());
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kCreate).status,runtime::TextStatus::kApplied);
    ASSERT_EQ(h.input(runtime::TextInputKind::kBegin).status,runtime::TextStatus::kObserved);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kFinish).status,runtime::TextStatus::kQueued);
    ASSERT_EQ(h.input(runtime::TextInputKind::kFinishFailed).status,runtime::TextStatus::kRejected);
    EXPECT_EQ(h.facade.readTextEditor().phase,runtime::TextPhase::kComposing);
    EXPECT_EQ(h.facade.readCanvasControlSnapshot(h.facade.mountedCanvasTargets().front()).tool,runtime::CanvasToolKind::kText);
}
TEST(DefaultInteractions, EmptyDraftFinishSelectsToolWithoutHistoryMutation) {
    Host h(true); seedShape(h,labelShape());
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kCreate).status,runtime::TextStatus::kApplied);
    const auto operations=h.runtime.qualificationRuntime().submittedOperationCount();
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kFinish).status,runtime::TextStatus::kApplied);
    EXPECT_EQ(h.runtime.semanticObjectCount(),1U);
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(),operations);
    EXPECT_EQ(h.facade.readCanvasControlSnapshot(h.facade.mountedCanvasTargets().front()).tool,runtime::CanvasToolKind::kSelect);
}
TEST(DefaultInteractions, RetiredInputSourceCancelsTextCreationPreview) {
    Host h(true); seedShape(h,labelShape());
    ASSERT_TRUE(h.runtime.registerSource(87));
    input::PlatformPointerBatch batch;
    batch.samples.push_back({87,1,1,1000,240,180,0,0,0,{},{},
        input::SampleProvenance::kConfirmedCurrent,input::PointerPhase::kDown});
    ASSERT_TRUE(h.runtime.submit(batch));
    EXPECT_TRUE(h.runtime.qualificationRuntime().creationActive());
    ASSERT_TRUE(h.runtime.unregisterSource(87,2,2000));
    EXPECT_FALSE(h.runtime.qualificationRuntime().creationActive());
    EXPECT_EQ(h.facade.readTextEditor().phase,runtime::TextPhase::kClosed);
    EXPECT_EQ(h.runtime.semanticObjectCount(),1U);
}
TEST(DefaultInteractions, CompletingCompositionKeepsTheEditor) {
    Host h(true); seedShape(h,labelShape());
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kCreate).status,runtime::TextStatus::kApplied);
    ASSERT_EQ(h.input(runtime::TextInputKind::kBegin).status,runtime::TextStatus::kObserved);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kCompleteComposition).status,runtime::TextStatus::kQueued);
    ASSERT_EQ(h.input(runtime::TextInputKind::kCommit,u"中文").status,runtime::TextStatus::kApplied);
    EXPECT_EQ(h.facade.readTextEditor().phase,runtime::TextPhase::kEditing);
    EXPECT_EQ(h.facade.readCanvasControlSnapshot(h.facade.mountedCanvasTargets().front()).tool,runtime::CanvasToolKind::kText);
}
TEST(DefaultInteractions, EmptyStickyDraftCaretUsesItsAncestorsWorldPose) {
    Host h(true);
    auto sticky=labelShape();sticky.kind=semantic::ObjectKind::kSticky;sticky.content=semantic::StickyContent{200,200};
    seedSticky(h,sticky);
    const auto edit=[&] {
        runtime::TextIntent e;e.clientId=15;e.requestId=++h.request;e.target=h.facade.mountedCanvasTargets().front();
        e.kind=runtime::TextIntentKind::kEdit;e.object=sticky.id;
        EXPECT_EQ(h.facade.submitTextIntent(e).status,runtime::TextStatus::kQueued);EXPECT_TRUE(h.runtime.ownerPump());
        EXPECT_EQ(h.facade.textIntentReceipt(15,h.request)->status,runtime::TextStatus::kApplied);
    };
    edit();const auto before=h.facade.readTextGeometry();ASSERT_TRUE(before.available);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kFinish).status,runtime::TextStatus::kApplied);
    runtime::SectionIntent wrap;wrap.action=runtime::SectionAction::kWrap;wrap.objects={sticky.id};wrap.objectId=foundation::ObjectId::fromUint64(6003);
    ASSERT_EQ(h.facade.submitSectionIntent(wrap,1,8810).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(h.runtime.ownerPump());
    runtime::CanvasControlRequest move;move.clientId=8810;move.requestId=2;move.target=h.facade.mountedCanvasTargets().front();
    move.payload.kind=runtime::CanvasControlPayloadKind::kSelectedTransform;move.payload.transform={1,0,0,1,30,40};
    ASSERT_EQ(h.facade.submitCanvasControl(move).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(h.runtime.ownerPump());
    edit();const auto after=h.facade.readTextGeometry();ASSERT_TRUE(after.available);
    EXPECT_NEAR(after.caret[0]-before.caret[0],30,0.01F);EXPECT_NEAR(after.caret[1]-before.caret[1],40,0.01F);
    EXPECT_EQ(h.runtime.semanticObjectCount(),2U); // Sticky + Section, no empty child.
}
TEST(PlacementDefaults, TableHasBoundaryResizeWithoutRotation) {
    Host h(true);
    ASSERT_TRUE(h.facade.tableCommand({}).applied);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kFinish).status,runtime::TextStatus::kApplied);
    auto& editor=h.runtime.qualificationRuntime();
    ASSERT_TRUE(editor.renderSelectionOverlay());
    const auto* overlay=editor.selectionOverlay();
    ASSERT_TRUE(overlay);
    const auto& outline=overlay->selectionOutline();
    EXPECT_EQ(overlay->hitTest(outline.corners[2]),render::HandleKind::kBottomRight);
    EXPECT_EQ(overlay->handle(render::HandleKind::kRotation).kind,render::HandleKind::kNone);
    EXPECT_EQ(overlay->hitTest(outline.rotationAnchor),render::HandleKind::kNone);
    EXPECT_TRUE(overlay->attachmentPoints().empty());
}
TEST(PlacementDefaults, CellTextGrowsOnlyItsRowWithOneUndoAndRedo) {
    Host h(true);
    runtime::TableRequest create;create.rows=3;create.columns=3;create.x=20;create.y=30;
    const auto result=h.facade.tableCommand(create);ASSERT_TRUE(result.applied);
    const auto initial=h.facade.readTable(result.object);
    ASSERT_EQ(h.facade.readTextEditor().phase,runtime::TextPhase::kEditing);
    ASSERT_EQ(h.input(runtime::TextInputKind::kReplace,u"A\nB\nC\nD\nE").status,runtime::TextStatus::kApplied);
    const auto grown=h.facade.readTable(result.object);
    EXPECT_GT(grown.content.rows[0].size,48);
    EXPECT_EQ(grown.content.rows[1],initial.content.rows[1]);
    EXPECT_EQ(grown.content.columns,initial.content.columns);
    const auto caret=h.facade.readTextGeometry();ASSERT_TRUE(caret.available);
    EXPECT_GE(grown.content.rows[0].size,caret.caret[5]-30+6);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kFinish).status,runtime::TextStatus::kApplied);
    const auto history=[&](bool undo,std::uint64_t seq) {
        runtime::CanvasControlRequest r;r.clientId=8820;r.requestId=seq;r.target=h.facade.mountedCanvasTargets().front();
        r.payload.kind=undo?runtime::CanvasControlPayloadKind::kUndo:runtime::CanvasControlPayloadKind::kRedo;
        EXPECT_EQ(h.facade.submitCanvasControl(r).state,runtime::ProductControlState::kQueued);EXPECT_TRUE(h.runtime.ownerPump());
    };
    history(true,1);EXPECT_EQ(h.facade.readTable(result.object).content,initial.content);
    history(false,2);EXPECT_EQ(h.facade.readTable(result.object).content,grown.content);
}
TEST(PlacementDefaults, ShorterTextDoesNotShrinkAnAlreadyGrownRow) {
    Host h(true);runtime::TableRequest create;const auto table=h.facade.tableCommand(create);ASSERT_TRUE(table.applied);
    ASSERT_EQ(h.input(runtime::TextInputKind::kReplace,u"A\nB\nC\nD\nE").status,runtime::TextStatus::kApplied);
    const auto height=h.facade.readTable(table.object).content.rows[0].size;ASSERT_GT(height,48);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kSelectAll).status,runtime::TextStatus::kObserved);
    ASSERT_EQ(h.input(runtime::TextInputKind::kReplace,u"A").status,runtime::TextStatus::kApplied);
    EXPECT_EQ(h.facade.readTable(table.object).content.rows[0].size,height);
}
TEST(PlacementDefaults, PublicationRejectionPreservesBothTextAndHeight) {
    Host h(true);runtime::TableRequest create;const auto table=h.facade.tableCommand(create);ASSERT_TRUE(table.applied);
    const auto before=h.facade.readTable(table.object);const auto count=h.runtime.qualificationRuntime().submittedOperationCount();
    struct Sink:interaction::LocalOperationSink {
        unsigned published=0;std::size_t prepared=0;
        bool preparePublication(std::span<const semantic::Operation> ops) noexcept override {prepared=ops.size();return ops.size()<2;}
        void applied(const semantic::Operation&,const semantic::CanonicalCommitRecord&) noexcept override {++published;}
        interaction::AxisOperationStatus status(const semantic::OperationId&,const semantic::CanonicalCommitStamp&) const noexcept override {return {};}
    } sink;
    h.runtime.qualificationRuntime().setLocalOperationSink(&sink);
    EXPECT_EQ(h.input(runtime::TextInputKind::kReplace,u"A\nB\nC\nD\nE").status,runtime::TextStatus::kRejected);
    EXPECT_EQ(sink.prepared,2U);EXPECT_EQ(sink.published,0U);
    EXPECT_EQ(h.facade.readTable(table.object).content,before.content);
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(),count);
    h.runtime.qualificationRuntime().setLocalOperationSink(nullptr);
}
TEST(PlacementDefaults, NativePlacementToolsUseTheSharedPointerOwner) {
    for(const auto preset:{runtime::CanvasCreationPreset::kTable,runtime::CanvasCreationPreset::kSection}) {
        Host h(true);ASSERT_TRUE(h.runtime.registerSource(88));
        runtime::CanvasControlRequest r;r.clientId=8830;r.requestId=1;r.target=h.facade.mountedCanvasTargets().front();
        r.payload.kind=runtime::CanvasControlPayloadKind::kSelectCreationPreset;r.payload.creationPreset=preset;
        ASSERT_EQ(h.facade.submitCanvasControl(r).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(h.runtime.ownerPump());
        EXPECT_EQ(h.runtime.semanticObjectCount(),0U);
        const auto pointer=[&](std::uint64_t seq,input::PointerPhase phase,float x,float y){input::PlatformPointerBatch b;b.samples.push_back({88,1,seq,seq*1000,x,y,0,0,0,{},{},input::SampleProvenance::kConfirmedCurrent,phase});return h.runtime.submit(b);};
        ASSERT_TRUE(pointer(1,input::PointerPhase::kDown,20,30));
        EXPECT_EQ(h.runtime.semanticObjectCount(),0U);
        std::optional<semantic::TableContent> previewTable;
        if(preset==runtime::CanvasCreationPreset::kTable)
            previewTable=std::get<semantic::TableContent>(h.runtime.qualificationRuntime().creationPreview().record.content);
        ASSERT_TRUE(pointer(2,input::PointerPhase::kUp,20,30));
        EXPECT_EQ(h.runtime.semanticObjectCount(),1U);
        const auto state=h.facade.readCanvasControlSnapshot(r.target);EXPECT_EQ(state.tool,runtime::CanvasToolKind::kSelect);
        if(preset==runtime::CanvasCreationPreset::kTable) {
            const auto table=h.facade.readTable();EXPECT_EQ(table.content.rows.size(),2U);EXPECT_EQ(table.content.columns.size(),2U);
            EXPECT_EQ(table.content.rows,previewTable->rows);
            EXPECT_EQ(table.content.columns,previewTable->columns);
            EXPECT_EQ(h.facade.readTextEditor().phase,runtime::TextPhase::kEditing);
        } else {
            const auto section=h.facade.readSection();EXPECT_TRUE(section.available);EXPECT_EQ(section.content.boundary.width,320);EXPECT_EQ(section.content.boundary.height,240);
        }
    }
}
} // namespace

// Opening on Down would steal drags; requiring double tap would fail the
// deliberately separated, already-selected second click below.
TEST(SelectedTextClick, FirstClickSelectsSecondClickEditsOnlyAfterRelease) {
    for (auto tool : {input::PointerTool::kUnknown,input::PointerTool::kPen,input::PointerTool::kFinger}) {
        SCOPED_TRACE(static_cast<int>(tool));
        Host h(true);seedShape(h,labelShape());
        runtime::CanvasControlRequest control;control.clientId=6003;control.requestId=++h.request;
        control.target=h.facade.mountedCanvasTargets().front();
        control.payload.kind=runtime::CanvasControlPayloadKind::kSelectTool;
        control.payload.tool=runtime::CanvasToolKind::kSelect;
        ASSERT_EQ(h.facade.submitCanvasControl(control).state,runtime::ProductControlState::kQueued);
        ASSERT_TRUE(h.runtime.ownerPump());ASSERT_TRUE(h.runtime.registerSource(6003));
        std::uint64_t seq=0;
        const auto send=[&](input::PointerPhase phase,std::uint64_t time) {
            input::PlatformPointerSample p;p.source=6003;p.pointer=1;p.sequence=++seq;p.timestampNs=time;
            p.phase=phase;p.x=120;p.y=90;p.capabilities.tool=tool;
            input::PlatformPointerBatch b;b.samples={p};return h.runtime.submit(b);
        };
        ASSERT_TRUE(send(input::PointerPhase::kDown,1'000'000));
        ASSERT_TRUE(send(input::PointerPhase::kUp,2'000'000));
        ASSERT_EQ(h.facade.readSelectionSummary().primary,labelShape().id);
        ASSERT_EQ(h.facade.readTextEditor().phase,runtime::TextPhase::kClosed);
        const auto operations=h.runtime.qualificationRuntime().submittedOperationCount();
        ASSERT_TRUE(send(input::PointerPhase::kDown,2'000'000'000));
        EXPECT_EQ(h.facade.readTextEditor().phase,runtime::TextPhase::kClosed);
        ASSERT_TRUE(send(input::PointerPhase::kUp,2'001'000'000));
        EXPECT_EQ(h.facade.readTextEditor().phase,runtime::TextPhase::kEditing);
        EXPECT_EQ(h.facade.readTextEditor().token.object,labelShape().id);
        EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(),operations);
    }
}

TEST(SelectedTextClick, AnotherTableCellWaitsForNativeCompositionCompletion) {
    Host h(true);runtime::TableRequest create;create.x=20;create.y=30;
    const auto table=h.facade.tableCommand(create);ASSERT_TRUE(table.applied);
    const auto initial=h.facade.readTextEditor();
    ASSERT_EQ(h.input(runtime::TextInputKind::kBegin).status,runtime::TextStatus::kObserved);
    ASSERT_EQ(h.input(runtime::TextInputKind::kUpdate,u"preedit").status,runtime::TextStatus::kObserved);
    ASSERT_TRUE(h.runtime.registerSource(6004));
    for (auto phase : {input::PointerPhase::kDown,input::PointerPhase::kUp}) {
        input::PlatformPointerSample p;p.source=6004;p.pointer=1;p.sequence=phase==input::PointerPhase::kDown?1:2;
        p.timestampNs=p.sequence*1'000'000;p.phase=phase;p.x=180;p.y=100;
        input::PlatformPointerBatch batch;batch.samples={p};ASSERT_TRUE(h.runtime.submit(batch));
    }
    const auto pending=h.facade.readTextEditor();
    EXPECT_EQ(pending.phase,runtime::TextPhase::kFinishing);
    EXPECT_EQ(pending.token.session,initial.token.session);
    EXPECT_EQ(pending.token.row,initial.token.row);EXPECT_EQ(pending.token.column,initial.token.column);
    ASSERT_EQ(h.input(runtime::TextInputKind::kCommit,u"confirmed").status,runtime::TextStatus::kApplied);
    EXPECT_EQ(h.facade.readTextEditor().phase,runtime::TextPhase::kClosed);
    EXPECT_EQ(h.facade.readTable(table.object).content.cells[1].text.document.paragraphs.size(),0U);
}
TEST(SelectedTextClick, StickyWithTextDoesNotSnapOrPublishOnAStationaryClick) {
    Host h(true);auto sticky=labelShape();sticky.kind=semantic::ObjectKind::kSticky;
    sticky.content=semantic::StickyContent{200,200};
    sticky.properties.entries={{0x100U,semantic::FillStyleValue{semantic::SolidFill{{1,1,0.5F,1}}}},
        {0x101U,semantic::StrokeStyleValue{semantic::SolidStroke{{0.1F,0.2F,0.3F,1},2,semantic::StrokeCap::kButt,semantic::MiterJoin{4},semantic::SolidDash{}}}}};
    seedSticky(h,sticky);
    runtime::TextIntent edit;edit.clientId=15;edit.requestId=++h.request;
    edit.target=h.facade.mountedCanvasTargets().front();edit.kind=runtime::TextIntentKind::kEditAtPoint;
    edit.viewX=42;edit.viewY=52;
    ASSERT_EQ(h.facade.submitTextIntent(edit).status,runtime::TextStatus::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_EQ(h.input(runtime::TextInputKind::kReplace,u"Sticky label").status,runtime::TextStatus::kApplied);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kFinish).status,runtime::TextStatus::kApplied);
    const auto before=h.runtime.readback();const auto operations=h.runtime.qualificationRuntime().submittedOperationCount();
    ASSERT_TRUE(h.runtime.registerSource(6005));
    for(auto phase:{input::PointerPhase::kDown,input::PointerPhase::kUp}) {
        input::PlatformPointerSample p;p.source=6005;p.pointer=1;p.sequence=phase==input::PointerPhase::kDown?1:2;
        p.timestampNs=p.sequence*1'000'000;p.phase=phase;p.x=42;p.y=52;
        input::PlatformPointerBatch b;b.samples={p};ASSERT_TRUE(h.runtime.submit(b));
    }
    EXPECT_EQ(h.facade.readTextEditor().phase,runtime::TextPhase::kEditing);
    EXPECT_EQ(h.facade.readTextEditor().projection,u"Sticky label");
    EXPECT_EQ(h.facade.readSelectionSummary().primary,sticky.id);
    EXPECT_EQ(h.runtime.readback().semanticGeneration,before.semanticGeneration);
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(),operations);
}
TEST(SelectedTextClick, ChangingTableCellSelectsBeforeTheNextClickEdits) {
    Host h(true);runtime::TableRequest create;create.x=20;create.y=30;
    const auto table=h.facade.tableCommand(create);ASSERT_TRUE(table.applied);
    const auto cells=h.facade.readTable(table.object).content;
    ASSERT_EQ(h.input(runtime::TextInputKind::kReplace,u"First cell").status,runtime::TextStatus::kApplied);
    ASSERT_TRUE(h.runtime.registerSource(6006));std::uint64_t sequence=0;
    const auto click=[&](float x,float y){
        for(auto phase:{input::PointerPhase::kDown,input::PointerPhase::kUp}) {
            input::PlatformPointerSample p;p.source=6006;p.pointer=1;p.sequence=++sequence;
            p.timestampNs=p.sequence*1'000'000;p.phase=phase;p.x=x;p.y=y;
            input::PlatformPointerBatch b;b.samples={p};EXPECT_TRUE(h.runtime.submit(b));
        }
    };
    const auto operations=h.runtime.qualificationRuntime().submittedOperationCount();
    click(180,100);
    EXPECT_EQ(h.facade.readTextEditor().phase,runtime::TextPhase::kClosed);
    EXPECT_EQ(h.facade.readTable(table.object).row,cells.rows[1].id);
    EXPECT_EQ(h.facade.readTable(table.object).column,cells.columns[1].id);
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(),operations);
    click(180,100);
    EXPECT_EQ(h.facade.readTextEditor().phase,runtime::TextPhase::kEditing);
    EXPECT_EQ(h.facade.readTextEditor().token.row,cells.rows[1].id);
    EXPECT_EQ(h.facade.readTextEditor().token.column,cells.columns[1].id);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kFinish).status,runtime::TextStatus::kApplied);
    click(60,50);EXPECT_EQ(h.facade.readTextEditor().phase,runtime::TextPhase::kClosed);
    click(60,50);EXPECT_EQ(h.facade.readTextEditor().phase,runtime::TextPhase::kEditing);
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(),operations);
}

TEST(CreationHover, ShowsDefaultWithoutCreatingDocumentObjectsOrHistory) {
    Host h(true);
    runtime::CanvasControlRequest control;control.clientId=6010;control.requestId=1;
    control.target=h.facade.mountedCanvasTargets().front();
    control.payload.kind=runtime::CanvasControlPayloadKind::kSelectCreationPreset;
    control.payload.creationPreset=runtime::CanvasCreationPreset::kRectangle;
    ASSERT_EQ(h.facade.submitCanvasControl(control).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());const auto before=h.runtime.readback();
    ASSERT_TRUE(h.runtime.hoverSelectionAtViewPoint(40,60));
    EXPECT_EQ(h.runtime.semanticObjectCount(),0U);
    EXPECT_EQ(h.runtime.readback().semanticGeneration,before.semanticGeneration);
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(),0U);
    ASSERT_TRUE(h.runtime.registerSource(6010));
    for(auto phase:{input::PointerPhase::kDown,input::PointerPhase::kUp}) {
        input::PlatformPointerSample p;p.source=6010;p.pointer=1;p.sequence=phase==input::PointerPhase::kDown?1:2;
        p.timestampNs=p.sequence*1000;p.phase=phase;p.x=40;p.y=60;
        input::PlatformPointerBatch b;b.samples={p};ASSERT_TRUE(h.runtime.submit(b));
    }
    ASSERT_EQ(h.runtime.semanticObjectCount(),1U);
    const auto shape=h.facade.readSelectionSummary().primary;
    const auto* record=h.runtime.qualificationRuntime().qualificationObjectRecord(shape);
    ASSERT_NE(record,nullptr);
    EXPECT_EQ(std::get<semantic::ShapeContent>(record->content).width,240);
    EXPECT_EQ(std::get<semantic::ShapeContent>(record->content).height,160);
}
TEST(CreationHover, ConfiguredShapeSizeMatchesHoverContactAndCommit) {
    Host h(true);
    ASSERT_TRUE(h.runtime.qualificationRuntime().setShapeClickSize(120, 80));
    runtime::CanvasControlRequest control; control.clientId=6013; control.requestId=1;
    control.target=h.facade.mountedCanvasTargets().front();
    control.payload.kind=runtime::CanvasControlPayloadKind::kSelectCreationPreset;
    control.payload.creationPreset=runtime::CanvasCreationPreset::kRectangle;
    ASSERT_EQ(h.facade.submitCanvasControl(control).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_TRUE(h.runtime.hoverSelectionAtViewPoint(40,60));
    const auto& hover=h.runtime.qualificationRuntime().selectionOverlay()->creationHover();
    ASSERT_TRUE(hover);
    const auto& hoverShape=std::get<semantic::ShapeContent>(hover->primary.content);
    EXPECT_EQ(hoverShape.width,120); EXPECT_EQ(hoverShape.height,80);
    const auto id=hover->primary.id;
    ASSERT_TRUE(h.runtime.registerSource(6013));
    input::PlatformPointerSample p; p.source=6013; p.pointer=1; p.sequence=1;
    p.timestampNs=1000; p.phase=input::PointerPhase::kDown; p.x=40; p.y=60;
    input::PlatformPointerBatch b; b.samples={p}; ASSERT_TRUE(h.runtime.submit(b));
    const auto& preview=h.runtime.qualificationRuntime().creationPreview();
    ASSERT_TRUE(preview.valid);
    const auto& previewShape=std::get<semantic::ShapeContent>(preview.record.content);
    EXPECT_EQ(previewShape.width,120); EXPECT_EQ(previewShape.height,80);
    EXPECT_FALSE(h.runtime.qualificationRuntime().setShapeClickSize(10,10));
    p.sequence=2; p.timestampNs=2000; p.phase=input::PointerPhase::kUp; b.samples={p};
    ASSERT_TRUE(h.runtime.submit(b));
    const auto* actual=h.runtime.qualificationRuntime().qualificationObjectRecord(id);
    ASSERT_NE(actual,nullptr);
    const auto& shape=std::get<semantic::ShapeContent>(actual->content);
    EXPECT_EQ(shape.width,120); EXPECT_EQ(shape.height,80);
}
TEST(CreationHover, DefaultSizeIsSharedByAllOrdinaryShapes) {
    for (const auto preset : {runtime::CanvasCreationPreset::kRectangle, runtime::CanvasCreationPreset::kEllipse,
                              runtime::CanvasCreationPreset::kTriangle, runtime::CanvasCreationPreset::kDiamond,
                              runtime::CanvasCreationPreset::kParallelogram}) {
        Host h(true);
        runtime::CanvasControlRequest tool; tool.clientId=6014; tool.requestId=1;
        tool.target=h.facade.mountedCanvasTargets().front();
        tool.payload.kind=runtime::CanvasControlPayloadKind::kSelectCreationPreset; tool.payload.creationPreset=preset;
        ASSERT_EQ(h.facade.submitCanvasControl(tool).state,runtime::ProductControlState::kQueued);
        ASSERT_TRUE(h.runtime.ownerPump()); ASSERT_TRUE(h.runtime.hoverSelectionAtViewPoint(40,60));
        const auto& hover=h.runtime.qualificationRuntime().selectionOverlay()->creationHover(); ASSERT_TRUE(hover);
        const auto id=hover->primary.id; const auto previewRecord=hover->primary;
        const auto& hoverShape=std::get<semantic::ShapeContent>(previewRecord.content);
        EXPECT_EQ(hoverShape.width,240); EXPECT_EQ(hoverShape.height,160);
        ASSERT_TRUE(h.runtime.registerSource(6014));
        input::PlatformPointerSample p; p.source=6014; p.pointer=1; p.sequence=1; p.timestampNs=1000;
        p.phase=input::PointerPhase::kDown; p.x=40; p.y=60;
        input::PlatformPointerBatch b; b.samples={p}; ASSERT_TRUE(h.runtime.submit(b));
        const auto& preview=h.runtime.qualificationRuntime().creationPreview(); ASSERT_TRUE(preview.valid);
        EXPECT_EQ(std::get<semantic::ShapeContent>(preview.record.content).width,240);
        EXPECT_EQ(std::get<semantic::ShapeContent>(preview.record.content).height,160);
        p.sequence=2; p.timestampNs=2000; p.phase=input::PointerPhase::kUp; b.samples={p};
        ASSERT_TRUE(h.runtime.submit(b));
        const auto* actual=h.runtime.qualificationRuntime().qualificationObjectRecord(id); ASSERT_NE(actual,nullptr);
        EXPECT_EQ(actual->transform,previewRecord.transform); EXPECT_EQ(actual->content,previewRecord.content);
    }
}
TEST(CreationHover, ReusesStyleSeedObjectAndTableAxesThroughMovementAndClick) {
    for(const auto preset:{runtime::CanvasCreationPreset::kRectangle,runtime::CanvasCreationPreset::kSticky,runtime::CanvasCreationPreset::kTable}) {
        Host h(true);ASSERT_TRUE(h.facade.setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kLocalSingleUser));
        runtime::AppearanceRequest appearance;appearance.action=runtime::AppearanceAction::kDefaults;
        appearance.patch.enabled=true;appearance.patch.roughness=2;
        ASSERT_TRUE(h.facade.appearanceCommand(appearance).applied);
        runtime::CanvasControlRequest tool;tool.clientId=6011;tool.requestId=1;tool.target=h.facade.mountedCanvasTargets().front();
        tool.payload.kind=runtime::CanvasControlPayloadKind::kSelectCreationPreset;tool.payload.creationPreset=preset;
        ASSERT_EQ(h.facade.submitCanvasControl(tool).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(h.runtime.ownerPump());
        ASSERT_TRUE(h.runtime.hoverSelectionAtViewPoint(30,40));
        const auto* overlay=h.runtime.qualificationRuntime().selectionOverlay();ASSERT_NE(overlay,nullptr);ASSERT_TRUE(overlay->creationHover());
        const auto first=overlay->creationHover()->primary;
        ASSERT_TRUE(h.runtime.hoverSelectionAtViewPoint(60,70));
        const auto moved=h.runtime.qualificationRuntime().selectionOverlay()->creationHover()->primary;
        EXPECT_EQ(first.id,moved.id);EXPECT_EQ(first.properties,moved.properties);
        ASSERT_TRUE(h.runtime.registerSource(6011));
        for(auto phase:{input::PointerPhase::kDown,input::PointerPhase::kUp}) {
            input::PlatformPointerSample p;p.source=6011;p.pointer=1;p.sequence=phase==input::PointerPhase::kDown?1:2;
            p.timestampNs=p.sequence*1000;p.phase=phase;p.x=60;p.y=70;
            input::PlatformPointerBatch b;b.samples={p};ASSERT_TRUE(h.runtime.submit(b));
        }
        const auto* actual=h.runtime.qualificationRuntime().qualificationObjectRecord(first.id);ASSERT_NE(actual,nullptr);
        auto expected=first.properties;
        std::erase_if(expected.entries,[](const auto& e){return e.field_id==3U&&std::holds_alternative<float>(e.value)&&std::get<float>(e.value)==1.0F;});
        EXPECT_EQ(actual->properties,expected); // Canonical normalization omits opacity=1.
        if(preset==runtime::CanvasCreationPreset::kTable) {
            const auto& before=std::get<semantic::TableContent>(first.content);
            const auto& after=std::get<semantic::TableContent>(actual->content);
            EXPECT_EQ(before.rows,after.rows);EXPECT_EQ(before.columns,after.columns);
        }
        EXPECT_EQ(h.runtime.semanticObjectCount(),1U);
    }
}
TEST(CreationHover, AlignsTheDefaultShapeAndCommitsThePreviewedPosition) {
    Host h(true);
    auto neighbour = labelShape();
    neighbour.content = semantic::ShapeContent{1, 60, 52};
    neighbour.transform.tx = 24;
    neighbour.transform.ty = 45;
    seedShape(h, neighbour);
    runtime::CanvasControlRequest tool;
    tool.clientId = 6012; tool.requestId = 1;
    tool.target = h.facade.mountedCanvasTargets().front();
    tool.payload.kind = runtime::CanvasControlPayloadKind::kSelectCreationPreset;
    tool.payload.creationPreset = runtime::CanvasCreationPreset::kRectangle;
    ASSERT_EQ(h.facade.submitCanvasControl(tool).state, runtime::ProductControlState::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_TRUE(h.runtime.hoverSelectionAtViewPoint(104, 49));
    const auto* overlay = h.runtime.qualificationRuntime().selectionOverlay();
    ASSERT_NE(overlay, nullptr);
    ASSERT_TRUE(overlay->creationHover());
    ASSERT_EQ(overlay->guides().size(), 1U);
    EXPECT_EQ(overlay->guides()[0].axis, render::SnapGuideAxis::kHorizontal);
    EXPECT_FLOAT_EQ(overlay->guides()[0].start.y, 45);
    EXPECT_FLOAT_EQ(overlay->guides()[0].end.y, 45);
    EXPECT_LE(overlay->guides()[0].start.x, 24);
    EXPECT_GE(overlay->guides()[0].end.x, 224);
    const auto preview = overlay->creationHover()->primary;
    EXPECT_EQ(std::get<semantic::ShapeContent>(preview.content).width, 240);
    EXPECT_EQ(std::get<semantic::ShapeContent>(preview.content).height, 160);
    EXPECT_DOUBLE_EQ(preview.transform.tx, 104);
    EXPECT_DOUBLE_EQ(preview.transform.ty, 45);
    EXPECT_EQ(h.runtime.semanticObjectCount(), 1U);
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(), 0U);

    ASSERT_TRUE(h.runtime.registerSource(6012));
    for (auto phase : {input::PointerPhase::kDown, input::PointerPhase::kUp}) {
        input::PlatformPointerSample p;
        p.source = 6012; p.pointer = 1; p.sequence = phase == input::PointerPhase::kDown ? 1 : 2;
        p.timestampNs = p.sequence * 1000; p.phase = phase; p.x = 104; p.y = 49;
        input::PlatformPointerBatch batch; batch.samples = {p};
        ASSERT_TRUE(h.runtime.submit(batch));
    }
    const auto* placed = h.runtime.qualificationRuntime().qualificationObjectRecord(preview.id);
    ASSERT_NE(placed, nullptr);
    EXPECT_EQ(placed->transform, preview.transform);
    EXPECT_EQ(placed->content, preview.content);
    EXPECT_EQ(h.runtime.qualificationRuntime().submittedOperationCount(), 1U);
}
TEST(CreationHover, FreeDefaultComesBeforeAnEstablishedWorldAxisOutsideTheViewport) {
    for(const unsigned port:{1U,2U,3U,4U}) {
        SCOPED_TRACE(port);
        Host h(true);
        auto source=labelShape();
        source.transform.tx=88;source.transform.ty=91;
        source.content=semantic::ShapeContent{1,80,60};
        const bool row=port==1 || port==3;
        const double axis=port==1 || port==4 ? -190 : 410;
        const unsigned facing=(port+1)%4+1;
        const auto attach=[](auto id,unsigned side) {
            return semantic::ConnectorEndpoint{semantic::AttachedEndpoint{id,semantic::StablePortAnchor{side}}};
        };
        semantic::ObjectRecord group;
        group.id=foundation::ObjectId::fromUint64(949);group.kind=semantic::ObjectKind::kGroup;group.kind_version=1;
        group.content=semantic::GroupContent{};group.placement.order_key=semantic::OrderKey{{11}};
        group.transform.tx=200;group.transform.ty=-80;
        std::vector<semantic::ObjectRecord> graph{source,group};
        for(unsigned i=0;i<3;++i) {
            auto target=source;
            target.id=foundation::ObjectId::fromUint64(900+i);
            target.placement.order_key=semantic::OrderKey{{static_cast<std::uint8_t>(2+i)}};
            // One old outlier and two targets on the same row/column.
            const double depth=axis+(i==0 ? 55 : 0);
            const double across=std::array{-250.,300.,500.}[i];
            target.transform.tx=row ? across : depth-(facing==2 ? 80 : 0);
            target.transform.ty=row ? depth-(facing==3 ? 60 : 0) : across;
            if(i>0) {
                target.placement.parent_id=group.id;
                target.transform.tx-=group.transform.tx;target.transform.ty-=group.transform.ty;
            }
            graph.push_back(target);
            semantic::ObjectRecord wire;
            wire.id=foundation::ObjectId::fromUint64(910+i);
            wire.kind=semantic::ObjectKind::kConnector;wire.kind_version=1;
            wire.placement.order_key=semantic::OrderKey{{static_cast<std::uint8_t>(6+i)}};
            wire.content=semantic::ConnectorContent{attach(source.id,port),attach(target.id,facing),semantic::ConnectorRouting::kOrthogonal};
            graph.push_back(wire);
            if(i==0) {
                // Extra wires to a single outlier still represent one target.
                for(unsigned copy=0;copy<2;++copy) {
                    wire.id=foundation::ObjectId::fromUint64(950+copy);
                    wire.placement.order_key=semantic::OrderKey{{static_cast<std::uint8_t>(12+copy)}};
                    graph.push_back(wire);
                }
            }
        }
        const semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(930)},
            semantic::DocumentId{foundation::ObjectId::fromUint64(1)},1,1,semantic::InsertObjectsOp{graph}};
        ASSERT_EQ(h.runtime.applyExternalOperation(seed,semantic::ApplySource::kRemoteSync).disposition,semantic::ApplyDisposition::kApplied);
        runtime::CanvasControlRequest tool;tool.clientId=6013;tool.requestId=1;tool.target=h.facade.mountedCanvasTargets().front();
        tool.payload.kind=runtime::CanvasControlPayloadKind::kSelectTool;tool.payload.tool=runtime::CanvasToolKind::kSelect;
        ASSERT_EQ(h.facade.submitCanvasControl(tool).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(h.runtime.ownerPump());
        auto& interaction=h.runtime.qualificationRuntime();
        ASSERT_TRUE(interaction.selectAtViewPoint(128,121));
        const auto point=interaction.selectionOverlay()->attachmentPoints().at(port-1).center;
        ASSERT_TRUE(h.runtime.hoverSelectionAtViewPoint(point.x,point.y));
        const auto& hover=interaction.selectionOverlay()->creationHover();
        ASSERT_TRUE(hover && hover->route && hover->sibling);
        const auto from=hover->route->start, to=hover->route->end;
        EXPECT_FLOAT_EQ(to.x,from.x+(port==2 ? 148 : port==4 ? -148 : 0));
        EXPECT_FLOAT_EQ(to.y,from.y+(port==3 ? 148 : port==1 ? -148 : 0));
        EXPECT_EQ(h.runtime.semanticObjectCount(),graph.size());
        ASSERT_TRUE(h.runtime.registerSource(6013));
        for(auto phase:{input::PointerPhase::kDown,input::PointerPhase::kUp}) {
            input::PlatformPointerSample p;p.source=6013;p.pointer=1;p.sequence=phase==input::PointerPhase::kDown?1:2;
            p.timestampNs=p.sequence*1000;p.phase=phase;p.x=point.x;p.y=point.y;
            input::PlatformPointerBatch batch;batch.samples={p};ASSERT_TRUE(h.runtime.submit(batch));
        }
        ASSERT_EQ(h.runtime.semanticObjectCount(),graph.size()+2);
        ASSERT_TRUE(interaction.selectAtViewPoint(128,121));
        ASSERT_TRUE(h.runtime.hoverSelectionAtViewPoint(point.x,point.y));
        const auto& occupied=interaction.selectionOverlay()->creationHover();
        ASSERT_TRUE(occupied && occupied->route && occupied->sibling);
        EXPECT_DOUBLE_EQ(row ? occupied->route->end.y : occupied->route->end.x,axis);
    }
}

TEST(CreationHover, AttachmentPreviewReusesTheCommittedSiblingFactoryAndIdentities) {
    Host h(true);seedShape(h,labelShape());
    runtime::CanvasControlRequest tool;tool.clientId=6012;tool.requestId=1;tool.target=h.facade.mountedCanvasTargets().front();
    tool.payload.kind=runtime::CanvasControlPayloadKind::kSelectTool;tool.payload.tool=runtime::CanvasToolKind::kSelect;
    ASSERT_EQ(h.facade.submitCanvasControl(tool).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_TRUE(h.runtime.qualificationRuntime().selectAtViewPoint(120,90));
    const auto& ports=h.runtime.qualificationRuntime().selectionOverlay()->attachmentPoints();ASSERT_EQ(ports.size(),4U);
    const auto point=ports[1].center;ASSERT_TRUE(h.runtime.hoverSelectionAtViewPoint(point.x,point.y));
    const auto preview=*h.runtime.qualificationRuntime().selectionOverlay()->creationHover();ASSERT_TRUE(preview.sibling);
    ASSERT_EQ(h.runtime.semanticObjectCount(),1U);ASSERT_TRUE(h.runtime.registerSource(6012));
    for(auto phase:{input::PointerPhase::kDown,input::PointerPhase::kUp}) {
        input::PlatformPointerSample p;p.source=6012;p.pointer=1;p.sequence=phase==input::PointerPhase::kDown?1:2;
        p.timestampNs=p.sequence*1000;p.phase=phase;p.x=point.x;p.y=point.y;
        input::PlatformPointerBatch b;b.samples={p};ASSERT_TRUE(h.runtime.submit(b));
    }
    ASSERT_EQ(h.runtime.semanticObjectCount(),3U);
    const auto* sibling=h.runtime.qualificationRuntime().qualificationObjectRecord(preview.sibling->id);ASSERT_NE(sibling,nullptr);
    EXPECT_EQ(sibling->transform,preview.sibling->transform);EXPECT_EQ(sibling->content,preview.sibling->content);
    auto expected=preview.sibling->properties;
    std::erase_if(expected.entries,[](const auto& e){return e.field_id==3U&&std::holds_alternative<float>(e.value)&&std::get<float>(e.value)==1.0F;});
    EXPECT_EQ(sibling->properties,expected);
    const auto* connector=h.runtime.qualificationRuntime().qualificationObjectRecord(preview.primary.id);ASSERT_NE(connector,nullptr);
    EXPECT_EQ(connector->content,preview.primary.content);
}

TEST(CreationHover, AttachmentCentersStayOffsetInScreenPixelsAcrossZoomAndPan) {
    Host h(true); seedShape(h,labelShape());
    runtime::CanvasControlRequest command; command.clientId=6015; command.requestId=1;
    command.target=h.facade.mountedCanvasTargets().front();
    command.payload.kind=runtime::CanvasControlPayloadKind::kSelectTool;
    command.payload.tool=runtime::CanvasToolKind::kSelect;
    ASSERT_EQ(h.facade.submitCanvasControl(command).state,runtime::ProductControlState::kQueued);
    ASSERT_TRUE(h.runtime.ownerPump());
    auto& editor=h.runtime.qualificationRuntime(); ASSERT_TRUE(editor.selectAtViewPoint(120,90));
    for (float scale : {0.1F,0.25F,1.0F,2.0F,3.0F}) {
        command.requestId++; command.payload={}; command.payload.kind=runtime::CanvasControlPayloadKind::kZoomAt;
        command.payload.scale=scale; command.payload.x=128; command.payload.y=128; command.payload.hasAnchor=true;
        ASSERT_EQ(h.facade.submitCanvasControl(command).state,runtime::ProductControlState::kQueued); ASSERT_TRUE(h.runtime.ownerPump());
        command.requestId++; command.payload={}; command.payload.kind=runtime::CanvasControlPayloadKind::kPanBy;
        command.payload.x=2; command.payload.y=3;
        ASSERT_EQ(h.facade.submitCanvasControl(command).state,runtime::ProductControlState::kQueued); ASSERT_TRUE(h.runtime.ownerPump());
        ASSERT_TRUE(editor.renderSelectionOverlay()); const auto* overlay=editor.selectionOverlay(); ASSERT_NE(overlay,nullptr);
        const auto& corners=overlay->selectionOutline().corners; const auto& ports=overlay->attachmentPoints(); ASSERT_EQ(ports.size(),4U);
        EXPECT_NEAR(corners[0].y-ports[0].center.y,25,0.1);
        EXPECT_NEAR(ports[1].center.x-corners[1].x,25,0.1);
        EXPECT_NEAR(ports[2].center.y-corners[2].y,25,0.1);
        EXPECT_NEAR(corners[3].x-ports[3].center.x,25,0.1);
    }
}
TEST(CreationHover, QuickConnectorUsesCapturedAppearanceAndCurvedDefaults) {
    Host h(true); seedShape(h,labelShape());
    runtime::AppearanceRequest appearance; appearance.action=runtime::AppearanceAction::kDefaults;
    appearance.patch.strokeEnabled=true; appearance.patch.stroke=semantic::ColorValue{1,0,0,1};
    appearance.patch.strokeWidth=3; appearance.patch.enabled=true; appearance.patch.roughness=1;
    ASSERT_TRUE(h.facade.appearanceCommand(appearance).applied);
    auto& editor=h.runtime.qualificationRuntime(); ASSERT_TRUE(editor.captureQuickConnectorAppearance());
    appearance.patch.stroke=semantic::ColorValue{0,0,1,1}; ASSERT_TRUE(h.facade.appearanceCommand(appearance).applied);
    runtime::ConnectorRoutingRequest routing; routing.routing=semantic::ConnectorRouting::kCurved; routing.bend=0.42;
    ASSERT_EQ(h.facade.setConnectorRouting(routing).state,runtime::ConnectorCommandState::kApplied);
    runtime::ConnectorDecorationRequest markers; markers.startMarker=runtime::ConnectorMarker::kOpenArrow;
    markers.endMarker=runtime::ConnectorMarker::kOpenArrow;
    ASSERT_EQ(h.facade.setConnectorDecoration(markers).state,runtime::ConnectorCommandState::kApplied);
    runtime::CanvasControlRequest tool; tool.clientId=6016;tool.requestId=1;tool.target=h.facade.mountedCanvasTargets().front();
    tool.payload.kind=runtime::CanvasControlPayloadKind::kSelectTool; tool.payload.tool=runtime::CanvasToolKind::kSelect;
    ASSERT_EQ(h.facade.submitCanvasControl(tool).state,runtime::ProductControlState::kQueued); ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_TRUE(editor.selectAtViewPoint(120,90)); const auto point=editor.selectionOverlay()->attachmentPoints()[1].center;
    ASSERT_TRUE(h.runtime.hoverSelectionAtViewPoint(point.x,point.y));
    const auto preview=*editor.selectionOverlay()->creationHover();
    const auto& wire=std::get<semantic::ConnectorContent>(preview.primary.content);
    EXPECT_EQ(wire.routing,semantic::ConnectorRouting::kCurved); EXPECT_DOUBLE_EQ(wire.bend,0.42);
    bool foundStroke=false; for(const auto& entry:preview.primary.properties.entries) if(entry.field_id==0x101U) {
        const auto* value=std::get_if<semantic::StrokeStyleValue>(&entry.value); ASSERT_NE(value,nullptr);
        const auto* stroke=std::get_if<semantic::SolidStroke>(value); ASSERT_NE(stroke,nullptr);
        EXPECT_EQ(stroke->color,(semantic::ColorValue{1,0,0,1})); EXPECT_DOUBLE_EQ(stroke->width,3); foundStroke=true;
    } EXPECT_TRUE(foundStroke);
    ASSERT_TRUE(h.runtime.registerSource(6016));
    for(auto phase:{input::PointerPhase::kDown,input::PointerPhase::kUp}) {
        input::PlatformPointerSample p; p.source=6016;p.pointer=1;p.sequence=phase==input::PointerPhase::kDown?1:2;
        p.timestampNs=p.sequence*1000;p.phase=phase;p.x=point.x;p.y=point.y;
        input::PlatformPointerBatch b;b.samples={p};ASSERT_TRUE(h.runtime.submit(b));
    }
    const auto* committed=editor.qualificationObjectRecord(preview.primary.id); ASSERT_NE(committed,nullptr);
    EXPECT_EQ(committed->content,preview.primary.content);
    auto properties=preview.primary.properties;
    std::erase_if(properties.entries,[](const auto& e){return e.field_id==3U&&std::holds_alternative<float>(e.value)&&std::get<float>(e.value)==1.0F;});
    EXPECT_EQ(committed->properties,properties);
}

TEST(CreationHover, QuickConnectorRetainsDisabledRoughnessInPreviewAndCommit) {
    for (double roughness : {0.0, 2.0}) {
        Host h(true); seedShape(h,labelShape());
        runtime::AppearanceRequest appearance; appearance.action=runtime::AppearanceAction::kDefaults;
        appearance.patch.enabled=false; appearance.patch.roughness=roughness;
        ASSERT_TRUE(h.facade.appearanceCommand(appearance).applied);
        auto& editor=h.runtime.qualificationRuntime(); ASSERT_TRUE(editor.captureQuickConnectorAppearance());
        runtime::CanvasControlRequest tool; tool.clientId=6017;tool.requestId=1;tool.target=h.facade.mountedCanvasTargets().front();
        tool.payload.kind=runtime::CanvasControlPayloadKind::kSelectTool;tool.payload.tool=runtime::CanvasToolKind::kSelect;
        ASSERT_EQ(h.facade.submitCanvasControl(tool).state,runtime::ProductControlState::kQueued); ASSERT_TRUE(h.runtime.ownerPump());
        ASSERT_TRUE(editor.selectAtViewPoint(120,90));const auto point=editor.selectionOverlay()->attachmentPoints()[1].center;
        ASSERT_TRUE(h.runtime.hoverSelectionAtViewPoint(point.x,point.y));
        const auto preview=*editor.selectionOverlay()->creationHover();
        auto findSketch=[](const auto& record) -> const semantic::SketchStyleV1* {
            for(const auto& e:record.properties.entries) if(e.field_id==0x102U) return std::get_if<semantic::SketchStyleV1>(&e.value);
            return nullptr;
        };
        const auto* style=findSketch(preview.primary); ASSERT_NE(style,nullptr); EXPECT_FALSE(style->enabled); EXPECT_DOUBLE_EQ(style->roughness,roughness);
        ASSERT_TRUE(h.runtime.registerSource(6017));
        for(auto phase:{input::PointerPhase::kDown,input::PointerPhase::kUp}) {
            input::PlatformPointerSample p;p.source=6017;p.pointer=1;p.sequence=phase==input::PointerPhase::kDown?1:2;
            p.timestampNs=p.sequence*1000;p.phase=phase;p.x=point.x;p.y=point.y;
            input::PlatformPointerBatch b;b.samples={p};ASSERT_TRUE(h.runtime.submit(b));
        }
        const auto* committed=editor.qualificationObjectRecord(preview.primary.id);ASSERT_NE(committed,nullptr);
        const auto* saved=findSketch(*committed);ASSERT_NE(saved,nullptr);EXPECT_EQ(*saved,*style);
    }
}

TEST(SiblingOrder, FlatBatchesRemainStrictlyOrderedAcrossByteCarries) {
    std::vector<std::uint8_t> cursor;
    for (unsigned batch = 0; batch < 2800; ++batch) {
        for (unsigned item = 0; item < 25; ++item) {
            const semantic::OrderKey previous(cursor);
            ASSERT_TRUE(interaction::nextSiblingOrderKey(cursor)) << "after " << batch * 25 + item;
            const semantic::OrderKey next(cursor);
            ASSERT_TRUE(next.isValid());
            ASSERT_LT(previous, next);
        }
    }
    EXPECT_LE(cursor.size(), 4U);
}

TEST(SiblingOrder, AppendsToLegacyKeysWithoutTruncationOrWrapping) {
    for (auto depth : {1U, 16U, 28U}) {
        std::vector<std::uint8_t> cursor(depth, 255);
        for (int i = 0; i < 10000; ++i) {
            const semantic::OrderKey previous(cursor);
            ASSERT_TRUE(interaction::nextSiblingOrderKey(cursor)) << depth << " / " << i;
            ASSERT_TRUE(semantic::OrderKey(cursor).isValid());
            ASSERT_LT(previous, semantic::OrderKey(cursor));
        }
    }
    std::vector<std::uint8_t> cursor(semantic::OrderKey::kMaxSize, 255);
    const auto maximum = cursor;
    cursor.back() = 254;
    ASSERT_TRUE(interaction::nextSiblingOrderKey(cursor));
    EXPECT_EQ(cursor, maximum);
    EXPECT_FALSE(interaction::nextSiblingOrderKey(cursor));
    EXPECT_EQ(cursor, maximum);
}

TEST(ObjectClipboard, PasteAfterZoomCanStartExactWorkBeforeTheCameraQuietInterval) {
    Host h;
    ASSERT_TRUE(h.facade.setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kLocalSingleUser));
    auto& q = h.runtime.qualificationRuntime();
    auto shape = labelShape();
    shape.transform.tx = 10;
    shape.transform.ty = 50;
    shape.content = semantic::ShapeContent{1, 50, 50};
    semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(8000)},
        q.documentId(), 1, 1, semantic::InsertObjectsOp{{shape}}};
    ASSERT_EQ(h.runtime.applyExternalOperation(seed, semantic::ApplySource::kRemoteSync).disposition,
              semantic::ApplyDisposition::kApplied);
    ASSERT_TRUE(q.setSelectionMode(true));
    ASSERT_TRUE(q.selectAtViewPoint(33, 76));
    const auto copy = h.facade.clipboardCommand({});
    ASSERT_TRUE(copy.applied);
    q.clearSelection();
    ASSERT_TRUE(h.runtime.setPlatformPresentationDeferred(true));
    ASSERT_TRUE(q.presentCanonicalFrame(q.nextCanonicalFrameId(), 0));
    ASSERT_TRUE(q.lastSubmittedCanonicalFrame());
    const auto initial = *q.lastSubmittedCanonicalFrame();
    ASSERT_TRUE(q.receivePlatformPresented({initial.viewId, initial.frameId, initial.surfaceGeneration,
        initial.metricsGeneration, render::PresentOutcome::kPresented,
        render::PresentEvidenceKind::kPlatformQualified, {}}));
    const auto before = q.semanticGeneration();
    ASSERT_TRUE(q.setViewportZoomAt(1.1F, 100, 60));
    const auto now = std::chrono::steady_clock::now();
    runtime::ClipboardRequest paste;
    paste.action = runtime::ClipboardAction::kPaste;
    paste.bytes = copy.bytes;
    ASSERT_TRUE(h.facade.clipboardCommand(paste).applied);
    ASSERT_NE(q.semanticGeneration(), before);
    bool presented = false;
    EXPECT_FALSE(q.serviceNavigationPresentation(now, presented));
    EXPECT_FALSE(presented);
    EXPECT_TRUE(q.canonicalPresentationDirty());
    EXPECT_EQ(q.operationOutcome().presentedGeneration, before);
    ASSERT_TRUE(q.setViewportZoomAt(1.2F, 100, 60));
    EXPECT_TRUE(q.serviceNavigationPresentation(std::chrono::steady_clock::now(), presented));
    EXPECT_EQ(q.operationOutcome().presentedGeneration, before);
}

TEST(ObjectClipboard, PasteUsesSiblingIndexAndPreservesOrderThroughUndoRedo) {
    Host h;
    ASSERT_TRUE(h.facade.setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kLocalSingleUser));
    auto& q = h.runtime.qualificationRuntime();
    auto shape = labelShape();
    shape.transform.tx = 10;
    shape.transform.ty = 50;
    shape.content = semantic::ShapeContent{1, 50, 50};
    shape.placement.order_key = semantic::OrderKey(std::vector<std::uint8_t>(30, 255));
    semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(8000)},
        q.documentId(), 1, 1, semantic::InsertObjectsOp{{shape}}};
    ASSERT_EQ(h.runtime.applyExternalOperation(seed, semantic::ApplySource::kRemoteSync).disposition,
              semantic::ApplyDisposition::kApplied);
    ASSERT_TRUE(q.setSelectionMode(true));
    ASSERT_TRUE(q.selectAtViewPoint(33, 76));
    const auto copy = h.facade.clipboardCommand({});
    ASSERT_TRUE(copy.applied);
    runtime::ClipboardRequest paste;
    paste.action = runtime::ClipboardAction::kPaste;
    paste.bytes = copy.bytes;
    semantic::internal::resetIndexedAccessProbe();
    semantic::internal::enableIndexedAccessProbe(true);
    const auto result = h.facade.clipboardCommand(paste);
    semantic::internal::enableIndexedAccessProbe(false);
    ASSERT_TRUE(result.applied);
    ASSERT_EQ(result.roots.size(), 1U);
    EXPECT_EQ(semantic::internal::snapshotIndexedAccessProbe().children_records_materialized, 0U);
    const auto id = result.roots.front();
    const auto* pasted = q.qualificationObjectRecord(id);
    ASSERT_NE(pasted, nullptr);
    const auto placement = pasted->placement;
    EXPECT_EQ(placement.parent_id, shape.placement.parent_id);
    EXPECT_LT(shape.placement.order_key, placement.order_key);
    ASSERT_TRUE(q.undo());
    EXPECT_EQ(q.qualificationObjectRecord(id), nullptr);
    ASSERT_TRUE(q.redo());
    ASSERT_NE(q.qualificationObjectRecord(id), nullptr);
    EXPECT_EQ(q.qualificationObjectRecord(id)->placement, placement);
    EXPECT_EQ(q.qualificationObjectRecord(shape.id)->placement, shape.placement);
}

TEST(ObjectClipboard, ExhaustedLegacyTailAndPasteAreAdmittedAndUndoneTogether) {
    Host h;
    ASSERT_TRUE(h.facade.setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kLocalSingleUser));
    auto& q = h.runtime.qualificationRuntime();
    auto first = labelShape();
    first.transform.tx = 10;
    first.transform.ty = 50;
    first.content = semantic::ShapeContent{1, 50, 50};
    auto last = first;
    last.id = foundation::ObjectId::fromUint64(10003);
    last.transform.tx = 110;
    // Only one representable key remains. Two pasted roots need a new tail.
    std::vector<std::uint8_t> bytes(semantic::OrderKey::kMaxSize, 255);
    bytes.back() = 254;
    last.placement.order_key = semantic::OrderKey(bytes);
    semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(8000)},
        q.documentId(), 1, 1, semantic::InsertObjectsOp{{first, last}}};
    ASSERT_EQ(h.runtime.applyExternalOperation(seed, semantic::ApplySource::kRemoteSync).disposition,
              semantic::ApplyDisposition::kApplied);
    ASSERT_TRUE(q.setSelectionMode(true));
    ASSERT_TRUE(q.selectAtViewPoint(33, 76));
    ASSERT_TRUE(q.toggleSelectionAtViewPoint(133, 76));
    const auto copy = h.facade.clipboardCommand({});
    ASSERT_TRUE(copy.applied);
    ASSERT_EQ(copy.objectCount, 2U);
    runtime::ClipboardRequest paste;
    paste.action = runtime::ClipboardAction::kPaste;
    paste.bytes = copy.bytes;
    const auto before = q.snapshotObjects();
    const auto generation = q.semanticGeneration();
    struct Sink : interaction::LocalOperationSink {
        std::size_t reserved = 0, published = 0;
        bool preparePublication(std::span<const semantic::Operation> ops) noexcept override {
            reserved = ops.size();
            return false;
        }
        void applied(const semantic::Operation&, const semantic::CanonicalCommitRecord&) noexcept override {
            ++published;
        }
        interaction::AxisOperationStatus status(const semantic::OperationId&,
            const semantic::CanonicalCommitStamp&) const noexcept override { return {}; }
    } sink;
    q.setLocalOperationSink(&sink);
    const auto rejected = h.facade.clipboardCommand(paste);
    q.setLocalOperationSink(nullptr);
    EXPECT_FALSE(rejected.applied);
    EXPECT_EQ(sink.reserved, 2U);
    EXPECT_EQ(sink.published, 0U);
    EXPECT_EQ(q.semanticGeneration(), generation);
    EXPECT_EQ(q.snapshotObjects(), before);
    EXPECT_EQ(q.selectedObjectCount(), 2U);
    const auto result = h.facade.clipboardCommand(paste);
    ASSERT_TRUE(result.applied);
    ASSERT_EQ(result.roots.size(), 2U);
    const auto after = q.snapshotObjects();
    ASSERT_EQ(after.size(), 4U);
    EXPECT_EQ(*q.qualificationObjectRecord(first.id), first);
    auto updated = *q.qualificationObjectRecord(last.id);
    EXPECT_LT(first.placement.order_key, updated.placement.order_key);
    const auto& a = q.qualificationObjectRecord(result.roots.front())->placement;
    const auto& b = q.qualificationObjectRecord(result.roots.back())->placement;
    EXPECT_LT(updated.placement.order_key, a.order_key);
    EXPECT_LT(a.order_key, b.order_key);
    updated.placement.order_key = last.placement.order_key;
    EXPECT_EQ(updated, last);
    ASSERT_TRUE(q.undo());
    EXPECT_EQ(q.snapshotObjects(), before);
    ASSERT_TRUE(q.redo());
    EXPECT_EQ(q.snapshotObjects(), after);
}

TEST(ObjectClipboard, GroupDescendantsWorldTransformsAndInternalAttachmentsAreRemapped) {
    Host h;
    ASSERT_TRUE(h.facade.setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kLocalSingleUser));
    auto& q=h.runtime.qualificationRuntime();
    auto a=labelShape(),b=labelShape();
    semantic::ObjectRecord group;group.id=foundation::ObjectId::fromUint64(1000);group.kind=semantic::ObjectKind::kGroup;group.kind_version=1;group.content=semantic::GroupContent{};group.placement.order_key=semantic::OrderKey({1});group.transform.tx=10;group.transform.ty=15;
    a.id=foundation::ObjectId::fromUint64(1001);a.placement.parent_id=group.id;a.transform.tx=10;a.transform.ty=10;a.content=semantic::ShapeContent{1,60,60};a.properties.entries.push_back({0x102U,semantic::SketchStyleV1{1,12345,1.25,true}});
    b.id=foundation::ObjectId::fromUint64(1002);b.placement.parent_id=group.id;b.placement.order_key=semantic::OrderKey({2});b.transform.tx=130;b.transform.ty=10;b.content=semantic::ShapeContent{1,60,60};
    semantic::ObjectRecord line;line.id=foundation::ObjectId::fromUint64(1003);line.kind=semantic::ObjectKind::kConnector;line.kind_version=1;line.placement.parent_id=group.id;line.placement.order_key=semantic::OrderKey({3});line.content=semantic::ConnectorContent{{semantic::AttachedEndpoint{a.id,semantic::StablePortAnchor{2}}},{semantic::AttachedEndpoint{b.id,semantic::StablePortAnchor{4}}},semantic::ConnectorRouting::kStraight};
    semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(8000)},q.documentId(),1,1,semantic::InsertObjectsOp{{group,a,b,line}}};
    ASSERT_EQ(h.runtime.applyExternalOperation(seed,semantic::ApplySource::kRemoteSync).disposition,semantic::ApplyDisposition::kApplied);
    ASSERT_TRUE(q.setSelectionMode(true));ASSERT_TRUE(q.selectAtViewPoint(45,45));ASSERT_EQ(q.selectedPrimaryObject(),group.id);
    const auto generation=q.semanticGeneration();const auto copy=h.facade.clipboardCommand({});ASSERT_TRUE(copy.applied);EXPECT_EQ(copy.objectCount,4U);EXPECT_EQ(q.semanticGeneration(),generation);
    runtime::ClipboardRequest duplicate;duplicate.action=runtime::ClipboardAction::kDuplicate;const auto result=h.facade.clipboardCommand(duplicate);ASSERT_TRUE(result.applied);ASSERT_EQ(result.roots.size(),1U);EXPECT_EQ(q.qualificationObjectCount(),8U);
    const auto* cloned=q.qualificationObjectRecord(result.roots[0]);ASSERT_NE(cloned,nullptr);EXPECT_DOUBLE_EQ(cloned->transform.tx,group.transform.tx+24);EXPECT_DOUBLE_EQ(cloned->transform.ty,group.transform.ty+24);
    std::vector<semantic::ObjectRecord> children;for(const auto& r:q.snapshotObjects())if(r.placement.parent_id==cloned->id)children.push_back(r);ASSERT_EQ(children.size(),3U);
    const auto it=std::find_if(children.begin(),children.end(),[](const auto& r){return r.kind==semantic::ObjectKind::kConnector;});ASSERT_NE(it,children.end());const auto& c=std::get<semantic::ConnectorContent>(it->content);const auto start=std::get<semantic::AttachedEndpoint>(c.start.value).target_object_id,end=std::get<semantic::AttachedEndpoint>(c.end.value).target_object_id;EXPECT_NE(start,a.id);EXPECT_NE(end,b.id);EXPECT_EQ(q.qualificationObjectRecord(start)->placement.parent_id,cloned->id);EXPECT_EQ(q.qualificationObjectRecord(end)->placement.parent_id,cloned->id);EXPECT_EQ(q.qualificationObjectRecord(start)->properties,a.properties);
    const auto newId=cloned->id;ASSERT_TRUE(q.undo());EXPECT_EQ(q.qualificationObjectCount(),4U);ASSERT_TRUE(q.redo());EXPECT_NE(q.qualificationObjectRecord(newId),nullptr);
}
TEST(ObjectClipboard, TableCellsAxesParagraphsAndCutHistoryKeepTheirIdentityRules) {
    Host h(true);ASSERT_TRUE(h.facade.setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kLocalSingleUser));
    const auto created=h.facade.tableCommand({});ASSERT_TRUE(created.applied);
    ASSERT_EQ(h.input(runtime::TextInputKind::kReplace,u"A\nB").status,runtime::TextStatus::kApplied);
    ASSERT_EQ(h.intent(runtime::TextIntentKind::kFinish).status,runtime::TextStatus::kApplied);
    const auto original=h.facade.readTable(created.object);ASSERT_TRUE(original.available);
    runtime::ClipboardRequest duplicate;duplicate.action=runtime::ClipboardAction::kDuplicate;const auto clone=h.facade.clipboardCommand(duplicate);ASSERT_TRUE(clone.applied);
    const auto table=h.facade.readTable(clone.roots.at(0));ASSERT_TRUE(table.available);ASSERT_EQ(table.content.rows.size(),2U);ASSERT_EQ(table.content.cells.size(),4U);
    for(std::size_t i=0;i<2;++i){EXPECT_NE(table.content.rows[i].id,original.content.rows[i].id);EXPECT_NE(table.content.columns[i].id,original.content.columns[i].id);EXPECT_DOUBLE_EQ(table.content.rows[i].size,original.content.rows[i].size);}
    const auto& before=original.content.cells[0].text.document.paragraphs;const auto& after=table.content.cells[0].text.document.paragraphs;ASSERT_EQ(before.size(),after.size());for(std::size_t i=0;i<before.size();++i){EXPECT_NE(before[i].id,after[i].id);EXPECT_EQ(before[i].runs,after[i].runs);}
    const auto copy=h.facade.clipboardCommand({});ASSERT_TRUE(copy.applied);runtime::ClipboardRequest cut;cut.action=runtime::ClipboardAction::kCut;cut.stamp=copy.stamp;
    ASSERT_TRUE(h.facade.clipboardCommand(cut).applied);EXPECT_EQ(h.runtime.semanticObjectCount(),1U);ASSERT_TRUE(h.runtime.qualificationRuntime().undo());EXPECT_EQ(h.facade.readTable(clone.roots[0]).content,table.content);
    const auto stale=h.facade.clipboardCommand(cut);EXPECT_FALSE(stale.applied);EXPECT_EQ(stale.error,runtime::ClipboardError::kStale);
}
TEST(ObjectClipboard, MaskedInkKeepsAppearanceButAllocatesFreshMaskIdentity) {
    Host h;ASSERT_TRUE(h.facade.setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kLocalSingleUser));auto& q=h.runtime.qualificationRuntime();
    ASSERT_TRUE(q.selectBrushProfile("round-handdrawn",4));auto config=q.inkBrushConfig();ASSERT_TRUE(config.has_value());config->size=40;config->thinning=0;config->streamline=0;config->smoothing=0;ASSERT_TRUE(q.configureInkBrush(*config));
    ASSERT_TRUE(q.beginBrushSession(700));ASSERT_TRUE(q.appendBrushSample(700,20,100,.5,1,false,false));ASSERT_TRUE(q.appendBrushSample(700,220,100,.5,2,false,false));ASSERT_TRUE(q.finishBrushSession(700));
    ASSERT_TRUE(q.selectTool(interaction::CanvasEditingRuntime::ToolMode::kPartialEraser));ASSERT_TRUE(q.eraserBegin(701));ASSERT_TRUE(q.eraserSample(701,120,20,false));ASSERT_TRUE(q.eraserSample(701,120,200,false));ASSERT_TRUE(q.eraserFinish(701));
    const auto original=q.snapshotObjects();ASSERT_EQ(original.size(),1U);ASSERT_EQ(original[0].erase_masks.size(),1U);
    ASSERT_TRUE(q.setSelectionMode(true));ASSERT_TRUE(q.selectAtViewPoint(50,100));runtime::ClipboardRequest duplicate;duplicate.action=runtime::ClipboardAction::kDuplicate;const auto result=h.facade.clipboardCommand(duplicate);ASSERT_TRUE(result.applied);
    const auto* clone=q.qualificationObjectRecord(result.roots.at(0));ASSERT_NE(clone,nullptr);ASSERT_EQ(clone->erase_masks.size(),1U);EXPECT_NE(clone->erase_masks[0].id,original[0].erase_masks[0].id);EXPECT_EQ(clone->erase_masks[0].geometry,original[0].erase_masks[0].geometry);EXPECT_EQ(clone->content,original[0].content);
    ASSERT_TRUE(q.setSelectionMode(false));ASSERT_TRUE(q.selectTool(interaction::CanvasEditingRuntime::ToolMode::kPartialEraser));const auto before=q.snapshotObjects();const auto generation=q.semanticGeneration();ASSERT_TRUE(q.eraserBegin(702));ASSERT_TRUE(q.eraserSample(702,50,100,false));ASSERT_TRUE(q.eraserCancel(702));EXPECT_EQ(q.semanticGeneration(),generation);EXPECT_EQ(q.snapshotObjects(),before);
}
TEST(ObjectClipboard, ForeignCutLockedSourcesAndUnknownVersionRejectWithoutMutation) {
    Host h,other;ASSERT_TRUE(h.facade.setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kLocalSingleUser));ASSERT_TRUE(other.facade.setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kLocalSingleUser));seedShape(h,labelShape());seedShape(other,labelShape());auto& q=h.runtime.qualificationRuntime();auto& foreign=other.runtime.qualificationRuntime();ASSERT_TRUE(q.setSelectionMode(true));ASSERT_TRUE(foreign.setSelectionMode(true));ASSERT_TRUE(q.selectAtViewPoint(90,90));ASSERT_TRUE(foreign.selectAtViewPoint(90,90));const auto copy=h.facade.clipboardCommand({});ASSERT_TRUE(copy.applied);
    runtime::ClipboardRequest cut;cut.action=runtime::ClipboardAction::kCut;cut.stamp=copy.stamp;const auto rejected=other.facade.clipboardCommand(cut);EXPECT_FALSE(rejected.applied);EXPECT_EQ(rejected.error,runtime::ClipboardError::kStale);
    runtime::ClipboardRequest paste;paste.action=runtime::ClipboardAction::kPaste;paste.bytes=copy.bytes;paste.bytes[4]=2;const auto generation=q.semanticGeneration();const auto unsupported=h.facade.clipboardCommand(paste);EXPECT_FALSE(unsupported.applied);EXPECT_EQ(unsupported.error,runtime::ClipboardError::kUnsupported);EXPECT_EQ(q.semanticGeneration(),generation);
    ASSERT_TRUE(q.patchSelectedProperty(2U,semantic::PropertyValue{true}));const auto locked=q.semanticGeneration();EXPECT_EQ(h.facade.clipboardCommand({}).error,runtime::ClipboardError::kLocked);runtime::ClipboardRequest duplicate;duplicate.action=runtime::ClipboardAction::kDuplicate;EXPECT_FALSE(h.facade.clipboardCommand(duplicate).applied);EXPECT_EQ(q.semanticGeneration(),locked);
}
TEST(ObjectClipboard, PublicationBackpressureRejectsDuplicateAndCutAtomically) {
    Host h;ASSERT_TRUE(h.facade.setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kLocalSingleUser));seedShape(h,labelShape());auto& q=h.runtime.qualificationRuntime();ASSERT_TRUE(q.setSelectionMode(true));ASSERT_TRUE(q.selectAtViewPoint(90,90));
    struct Sink:interaction::LocalOperationSink {
        unsigned published=0;
        bool preparePublication(std::span<const semantic::Operation>) noexcept override {return false;}
        void applied(const semantic::Operation&,const semantic::CanonicalCommitRecord&) noexcept override {++published;}
        interaction::AxisOperationStatus status(const semantic::OperationId&,const semantic::CanonicalCommitStamp&) const noexcept override {return {};}
    } sink;
    const auto before=q.snapshotObjects();const auto generation=q.semanticGeneration();const auto copy=h.facade.clipboardCommand({});ASSERT_TRUE(copy.applied);
    q.setLocalOperationSink(&sink);runtime::ClipboardRequest duplicate;duplicate.action=runtime::ClipboardAction::kDuplicate;EXPECT_FALSE(h.facade.clipboardCommand(duplicate).applied);
    runtime::ClipboardRequest cut;cut.action=runtime::ClipboardAction::kCut;cut.stamp=copy.stamp;EXPECT_FALSE(h.facade.clipboardCommand(cut).applied);EXPECT_EQ(q.snapshotObjects(),before);EXPECT_EQ(q.semanticGeneration(),generation);EXPECT_EQ(sink.published,0U);q.setLocalOperationSink(nullptr);
}
TEST(ConnectorPreview, DraggingAttachedShapeDoesNotMaterializeAllDocumentObjects) {
    Host h;
    auto& editor = h.runtime.qualificationRuntime();
    auto shape = labelShape();
    shape.transform.tx = 10;
    shape.transform.ty = 50;
    shape.content = semantic::ShapeContent{1, 50, 50};
    semantic::ObjectRecord line;
    line.id = foundation::ObjectId::fromUint64(1003);
    line.kind = semantic::ObjectKind::kConnector;
    line.kind_version = 1;
    line.placement.order_key = semantic::OrderKey({2});
    line.content = semantic::ConnectorContent{
        {semantic::AttachedEndpoint{shape.id, semantic::StablePortAnchor{2}}},
        {semantic::FreePointEndpoint{{200, 75}}}, semantic::ConnectorRouting::kOrthogonal};
    // The routing snapshot deliberately omits unrelated text. Its size can
    // differ from the document without invalidating the next drag.
    semantic::ObjectRecord note;
    note.id = foundation::ObjectId::fromUint64(1004);
    note.kind = semantic::ObjectKind::kRichText;
    note.kind_version = 1;
    note.transform.ty = 180;
    note.placement.order_key = semantic::OrderKey({3});
    semantic::RichTextContent text;
    text.document.paragraphs = {{foundation::ObjectId::fromUint64(1005),
        {semantic::ParagraphAlignment::kLeft,1.2,0,0},
        {{"unrelated",{semantic::ResourceId{foundation::ObjectId::fromUint64(500)},16,400,false,false,{0,0,0,1}}}}}};
    note.content = text;
    semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(8000)},
        editor.documentId(), 1, 1, semantic::InsertObjectsOp{{shape, line, note}}};
    ASSERT_EQ(h.runtime.applyExternalOperation(seed, semantic::ApplySource::kRemoteSync).disposition,
              semantic::ApplyDisposition::kApplied);
    semantic::internal::resetIndexedAccessProbe();
    semantic::internal::enableIndexedAccessProbe(true);
    const bool pumped = h.runtime.ownerPump();
    const auto routing = semantic::internal::snapshotIndexedAccessProbe();
    semantic::internal::enableIndexedAccessProbe(false);
    ASSERT_TRUE(pumped);
    EXPECT_EQ(routing.all_objects_calls, 0U);
    ASSERT_TRUE(editor.setSelectionMode(true));
    ASSERT_TRUE(editor.selectAtViewPoint(33, 76));
    ASSERT_EQ(editor.selectedPrimaryObject(), shape.id);
    ASSERT_TRUE(editor.selectionPointer(1, input::PointerPhase::kDown, 33, 76));
    semantic::internal::resetIndexedAccessProbe();
    semantic::internal::enableIndexedAccessProbe(true);
    for (float x : {43.f, 53.f, 63.f}) {
        EXPECT_TRUE(editor.selectionPointer(1, input::PointerPhase::kMove, x, 76));
        EXPECT_TRUE(editor.presentTransientOverlayFrame(editor.nextCanonicalFrameId()));
    }
    const auto work = semantic::internal::snapshotIndexedAccessProbe();
    semantic::internal::enableIndexedAccessProbe(false);
    EXPECT_EQ(work.all_objects_calls, 0U);
    EXPECT_TRUE(editor.selectionTransformActive());
    editor.cancelSelectionTransform();
}

TEST(ObjectClipboard, StandaloneConnectorDetachesExternalTargetsAtCapturedWorldEndpoints) {
    Host h;ASSERT_TRUE(h.facade.setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kLocalSingleUser));auto& q=h.runtime.qualificationRuntime();auto shape=labelShape();shape.transform.tx=10;shape.transform.ty=50;shape.content=semantic::ShapeContent{1,50,50};
    semantic::ObjectRecord line;line.id=foundation::ObjectId::fromUint64(1003);line.kind=semantic::ObjectKind::kConnector;line.kind_version=1;line.placement.order_key=semantic::OrderKey({2});line.content=semantic::ConnectorContent{{semantic::AttachedEndpoint{shape.id,semantic::StablePortAnchor{2}}},{semantic::FreePointEndpoint{{200,75}}},semantic::ConnectorRouting::kStraight};
    semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(8000)},q.documentId(),1,1,semantic::InsertObjectsOp{{shape,line}}};ASSERT_EQ(h.runtime.applyExternalOperation(seed,semantic::ApplySource::kRemoteSync).disposition,semantic::ApplyDisposition::kApplied);
    ASSERT_TRUE(q.setSelectionMode(true));ASSERT_TRUE(q.selectAtViewPoint(130,75));ASSERT_EQ(q.selectedPrimaryObject(),line.id);runtime::ClipboardRequest duplicate;duplicate.action=runtime::ClipboardAction::kDuplicate;const auto result=h.facade.clipboardCommand(duplicate);ASSERT_TRUE(result.applied);const auto* clone=q.qualificationObjectRecord(result.roots.at(0));ASSERT_NE(clone,nullptr);const auto& c=std::get<semantic::ConnectorContent>(clone->content);ASSERT_TRUE(std::holds_alternative<semantic::FreePointEndpoint>(c.start.value));ASSERT_TRUE(std::holds_alternative<semantic::FreePointEndpoint>(c.end.value));EXPECT_DOUBLE_EQ(std::get<semantic::FreePointEndpoint>(c.start.value).point.x,64);EXPECT_DOUBLE_EQ(std::get<semantic::FreePointEndpoint>(c.start.value).point.y,75);EXPECT_DOUBLE_EQ(clone->transform.tx,24);EXPECT_DOUBLE_EQ(clone->transform.ty,24);
}
TEST(ObjectClipboard, SectionCutAndPasteCarryTheSubtreeWithoutChangingDeleteSemantics) {
    Host h;ASSERT_TRUE(h.facade.setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kLocalSingleUser));auto& q=h.runtime.qualificationRuntime();semantic::ObjectRecord section;section.id=foundation::ObjectId::fromUint64(1000);section.kind=semantic::ObjectKind::kSection;section.kind_version=1;section.placement.order_key=semantic::OrderKey({1});section.transform.tx=10;section.transform.ty=20;section.content=semantic::SectionContent{{0,0,230,200},"Section",0,0};auto child=labelShape();child.placement.parent_id=section.id;child.transform.tx=50;child.transform.ty=50;child.content=semantic::ShapeContent{1,60,60};
    semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(8000)},q.documentId(),1,1,semantic::InsertObjectsOp{{section,child}}};ASSERT_EQ(h.runtime.applyExternalOperation(seed,semantic::ApplySource::kRemoteSync).disposition,semantic::ApplyDisposition::kApplied);ASSERT_TRUE(q.setSelectionMode(true));ASSERT_TRUE(q.selectAtViewPoint(10,70));ASSERT_EQ(q.selectedPrimaryObject(),section.id);const auto copy=h.facade.clipboardCommand({});ASSERT_TRUE(copy.applied);EXPECT_EQ(copy.objectCount,2U);
    runtime::ClipboardRequest cut;cut.action=runtime::ClipboardAction::kCut;cut.stamp=copy.stamp;ASSERT_TRUE(h.facade.clipboardCommand(cut).applied);EXPECT_EQ(q.qualificationObjectCount(),0U);runtime::ClipboardRequest paste;paste.action=runtime::ClipboardAction::kPaste;paste.bytes=copy.bytes;const auto result=h.facade.clipboardCommand(paste);ASSERT_TRUE(result.applied);EXPECT_EQ(q.qualificationObjectCount(),2U);EXPECT_EQ(q.qualificationObjectRecord(result.roots.at(0))->kind,semantic::ObjectKind::kSection);ASSERT_TRUE(q.undo());EXPECT_EQ(q.qualificationObjectCount(),0U);ASSERT_TRUE(q.undo());EXPECT_NE(q.qualificationObjectRecord(section.id),nullptr);EXPECT_NE(q.qualificationObjectRecord(child.id),nullptr);
}
static void qualifyPartialEraseSeed(runtime::RuntimeCompositionCore& runtime) {
    for(unsigned i=0;i<8192;++i){
        runtime::RuntimeFrameOpportunity frame;ASSERT_TRUE(runtime.serviceFrameOpportunity(true,frame));
        if(frame.previewWork)ASSERT_TRUE(runtime.finishFrameOpportunity({frame.previewWork,true}));
        if(frame.canonicalWork)ASSERT_TRUE(runtime.receivePlatformPresented({*frame.canonicalWork,render::PresentOutcome::kPresented,render::PresentEvidenceKind::kPlatformQualified,{}}));
        if(!runtime.previewActive()&&!runtime.qualificationRuntime().pendingCanonicalHandoffCount()&&!runtime.canonicalPresentationDirty())return;
    }
    FAIL()<<"initial Brush seed did not qualify";
}
TEST(PartialEraseLive, DefaultSmoothedRoundStrokeSupportsEverySweepSample) {
    Host h;auto& q=h.runtime.qualificationRuntime();ASSERT_TRUE(q.selectBrushProfile("round-handdrawn",4));auto config=q.inkBrushConfig();ASSERT_TRUE(config);config->size=24;config->thinning=0;ASSERT_TRUE(q.configureInkBrush(*config));ASSERT_TRUE(q.beginBrushSession(800));for(unsigned i=0;i<=24;++i)ASSERT_TRUE(q.appendBrushSample(800,20+i*8,100,.5,i+1,false,false));ASSERT_TRUE(q.finishBrushSession(800));qualifyPartialEraseSeed(h.runtime);q.setPlatformPresentationDeferred(true);ASSERT_TRUE(q.setEraserOptions(2,40));ASSERT_TRUE(q.eraserBegin(801));EXPECT_FALSE(q.previewActive());for(unsigned i=0;i<=24;++i){SCOPED_TRACE(i);EXPECT_TRUE(q.eraserSample(801,50+i*5,100,true));runtime::RuntimeFrameOpportunity frame;EXPECT_TRUE(h.runtime.serviceFrameOpportunity(false,frame));}EXPECT_TRUE(q.eraserFinish(801));
}
TEST(ObjectClipboard, CopyAndPastePreserveRootStackingAfterReordering) {
    Host h;ASSERT_TRUE(h.facade.setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kLocalSingleUser));auto& q=h.runtime.qualificationRuntime();auto top=labelShape(),bottom=labelShape();top.id=foundation::ObjectId::fromUint64(100);top.placement.order_key=semantic::OrderKey({2});top.transform.tx=20;top.transform.ty=20;top.content=semantic::ShapeContent{1,100,100};bottom.id=foundation::ObjectId::fromUint64(200);bottom.placement.order_key=semantic::OrderKey({1});bottom.transform.tx=60;bottom.transform.ty=20;bottom.content=semantic::ShapeContent{1,100,100};
    semantic::Operation seed{semantic::OperationId{foundation::ObjectId::fromUint64(8000)},q.documentId(),1,1,semantic::InsertObjectsOp{{top,bottom}}};ASSERT_EQ(h.runtime.applyExternalOperation(seed,semantic::ApplySource::kRemoteSync).disposition,semantic::ApplyDisposition::kApplied);ASSERT_TRUE(q.setSelectionMode(true));ASSERT_TRUE(q.selectAtViewPoint(30,50));ASSERT_TRUE(q.toggleSelectionAtViewPoint(150,50));ASSERT_EQ(q.selectedObjectCount(),2U);const auto copy=h.facade.clipboardCommand({});ASSERT_TRUE(copy.applied);runtime::ClipboardRequest paste;paste.action=runtime::ClipboardAction::kPaste;paste.bytes=copy.bytes;paste.offsetX=paste.offsetY=0;const auto result=h.facade.clipboardCommand(paste);ASSERT_TRUE(result.applied);ASSERT_TRUE(q.selectAtViewPoint(100,50));const auto* hit=q.qualificationObjectRecord(q.selectedPrimaryObject());ASSERT_NE(hit,nullptr);EXPECT_DOUBLE_EQ(hit->transform.tx,20);EXPECT_NE(hit->id,top.id);
}

TEST(PartialEraseLive, SweepInsideBoundsWithoutVisibleInkDoesNotCreateHistory) {
    Host h;auto& q=h.runtime.qualificationRuntime();
    ASSERT_TRUE(q.selectBrushProfile("round-handdrawn",4));auto config=q.inkBrushConfig();ASSERT_TRUE(config);config->size=10;config->thinning=0;config->streamline=0;config->smoothing=0;ASSERT_TRUE(q.configureInkBrush(*config));
    ASSERT_TRUE(q.beginBrushSession(810));for(unsigned i=0;i<=20;++i)ASSERT_TRUE(q.appendBrushSample(810,20+i*10,20+i*10,.5,i+1,false,false));ASSERT_TRUE(q.finishBrushSession(810));qualifyPartialEraseSeed(h.runtime);
    const auto before=q.snapshotObjects();const auto generation=q.semanticGeneration();q.setPlatformPresentationDeferred(true);ASSERT_TRUE(q.setEraserOptions(2,20));ASSERT_TRUE(q.eraserBegin(811));
    ASSERT_TRUE(q.eraserSample(811,100,25,true));ASSERT_TRUE(q.eraserSample(811,190,25,true));runtime::RuntimeFrameOpportunity frame;ASSERT_TRUE(h.runtime.serviceFrameOpportunity(false,frame));
    EXPECT_EQ(q.snapshotObjects(),before);ASSERT_TRUE(q.eraserFinish(811));EXPECT_EQ(q.snapshotObjects(),before);EXPECT_EQ(q.semanticGeneration(),generation);
}

TEST(ShapeKindHistory, AdmittedOperationProducesExactInverse) {
    semantic::ReferenceObjectStore objects;semantic::AppliedOperationLedger applied;
    semantic::SemanticGenerationState generation;semantic::CanonicalCommitClock clock(semantic::RuntimeEpoch{1});semantic::OperationEngine engine;
    auto original=labelShape();const semantic::DocumentId document{foundation::ObjectId::fromUint64(1)};
    semantic::Operation insert{semantic::OperationId{foundation::ObjectId::fromUint64(9801)},document,1,1,semantic::InsertObjectsOp{{original}}};
    ASSERT_EQ(engine.apply(insert,semantic::ApplySource::kLocalCommand,objects,applied,generation,clock).disposition,semantic::ApplyDisposition::kApplied);
    semantic::Operation change{semantic::OperationId{foundation::ObjectId::fromUint64(9802)},document,1,1,semantic::SetShapeKindOp{original.id,1,2}};
    const semantic::StatefulValidationContext context{objects,applied};auto result=engine.prepare(change,context);ASSERT_TRUE(result.plan);
    semantic::StagedObjectView after(objects);ASSERT_TRUE(after.stageReplace(result.plan->replacements.front()));
    auto history=interaction::prepareUndoableCommand(*result.plan,context,after);ASSERT_TRUE(history);
    EXPECT_EQ(std::get<semantic::SetShapeKindOp>(history->inverse.payload),(semantic::SetShapeKindOp{original.id,2,1}));
    EXPECT_EQ(history->before.size(),1U);EXPECT_EQ(history->after.size(),1U);
    EXPECT_EQ(engine.apply(change,semantic::ApplySource::kLocalCommand,objects,applied,generation,clock).disposition,semantic::ApplyDisposition::kApplied);
    EXPECT_EQ(engine.apply(history->inverse,semantic::ApplySource::kUndoRedo,objects,applied,generation,clock).disposition,semantic::ApplyDisposition::kApplied);
    EXPECT_EQ(*objects.find(original.id),original);
}

TEST(ShapeKindHistory, SelectedRuntimeCommandHasOneUndoAndRejectsStale) {
    Host h(true);seedShape(h,labelShape());
    ASSERT_TRUE(h.facade.setMultiSelectionPermission(runtime::MultiSelectionPermissionMode::kLocalSingleUser));
    runtime::CanvasControlRequest tool;tool.clientId=986;tool.requestId=1;tool.target=h.facade.mountedCanvasTargets().front();
    tool.payload.kind=runtime::CanvasControlPayloadKind::kSelectTool;tool.payload.tool=runtime::CanvasToolKind::kSelect;
    ASSERT_EQ(h.facade.submitCanvasControl(tool).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(h.runtime.ownerPump());
    auto& editor=h.runtime.qualificationRuntime();ASSERT_TRUE(editor.selectAtViewPoint(120,90));
    const auto id=labelShape().id;const auto before=*editor.qualificationObjectRecord(id);
    const auto state=h.facade.readRuntimeState();const auto generation=state.control.semanticGeneration, revision=state.control.selectionRevision;
    EXPECT_FALSE(editor.changeSelectedShapeKind(id,1,2,generation+1,revision));
    EXPECT_FALSE(editor.changeSelectedShapeKind(foundation::ObjectId::fromUint64(999),1,2,generation,revision));
    EXPECT_FALSE(editor.changeSelectedShapeKind(id,1,2,generation,revision+1));
    EXPECT_FALSE(editor.changeSelectedShapeKind(id,2,3,generation,revision));
    EXPECT_TRUE(editor.changeSelectedShapeKind(id,1,1,generation,revision));
    EXPECT_FALSE(h.facade.readRuntimeState().history.canUndo);
    ASSERT_TRUE(editor.changeSelectedShapeKind(id,1,2,generation,revision));
    ASSERT_TRUE(h.facade.readRuntimeState().history.canUndo);
    ASSERT_EQ(std::get<semantic::ShapeContent>(editor.qualificationObjectRecord(id)->content).shape_kind,2U);
    ASSERT_TRUE(editor.undo());EXPECT_EQ(*editor.qualificationObjectRecord(id),before);
    ASSERT_TRUE(editor.redo());EXPECT_EQ(std::get<semantic::ShapeContent>(editor.qualificationObjectRecord(id)->content).shape_kind,2U);
    ASSERT_TRUE(editor.patchSelectedProperty(2U,semantic::PropertyValue{true}));
    const auto locked=h.facade.readRuntimeState();
    EXPECT_FALSE(editor.changeSelectedShapeKind(id,2,3,locked.control.semanticGeneration,locked.control.selectionRevision));
    EXPECT_EQ(h.facade.readRuntimeState().control.semanticGeneration,locked.control.semanticGeneration);
}

TEST(ShapePreviewOpacity, SessionOnlyAndPreviewCopyPreservesCanonicalStyle) {
    Host h(true);auto& editor=h.runtime.qualificationRuntime();
    EXPECT_FALSE(editor.setShapeCreationPreviewOpacity(std::array<float,2>{-0.1F,.5F}));
    EXPECT_FALSE(editor.setShapeCreationPreviewOpacity(std::array<float,2>{std::numeric_limits<float>::infinity(),.5F}));
    ASSERT_TRUE(editor.setShapeCreationPreviewOpacity(std::array<float,2>{.8F,.4F}));
    runtime::CanvasControlRequest tool;tool.clientId=7090;tool.requestId=1;tool.target=h.facade.mountedCanvasTargets().front();
    tool.payload.kind=runtime::CanvasControlPayloadKind::kSelectCreationPreset;tool.payload.creationPreset=runtime::CanvasCreationPreset::kRectangle;
    ASSERT_EQ(h.facade.submitCanvasControl(tool).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_TRUE(h.runtime.hoverSelectionAtViewPoint(40,60));ASSERT_NE(editor.selectionOverlay(),nullptr);ASSERT_TRUE(editor.selectionOverlay()->creationHover());
    EXPECT_FLOAT_EQ(editor.selectionOverlay()->creationHover()->opacity,1.0F);ASSERT_TRUE(h.runtime.registerSource(7090));
    input::PlatformPointerSample p;p.source=7090;p.pointer=1;p.sequence=1;p.timestampNs=1000;p.phase=input::PointerPhase::kDown;p.x=40;p.y=60;
    input::PlatformPointerBatch batch;batch.samples={p};ASSERT_TRUE(h.runtime.submit(batch));
    EXPECT_FALSE(editor.setShapeCreationPreviewOpacity(std::nullopt));
    ASSERT_NE(editor.selectionOverlay(),nullptr);ASSERT_TRUE(editor.selectionOverlay()->creationPreview());
    EXPECT_NE(editor.selectionOverlay()->creationPreview()->properties,editor.creationPreview().record.properties);
    p.sequence=2;p.timestampNs=2000;p.phase=input::PointerPhase::kMove;p.x=220;p.y=160;batch.samples={p};ASSERT_TRUE(h.runtime.submit(batch));
    ASSERT_NE(editor.selectionOverlay(),nullptr);ASSERT_TRUE(editor.selectionOverlay()->creationPreview());
    const auto& original=editor.creationPreview().record;const auto& drawn=*editor.selectionOverlay()->creationPreview();
    int checked=0;
    for(const auto& prop:original.properties.entries)for(const auto& painted:drawn.properties.entries)if(prop.field_id==painted.field_id){
        if(const auto* a=std::get_if<semantic::FillStyleValue>(&prop.value))if(const auto* x=std::get_if<semantic::SolidFill>(a)){
            const auto* y=std::get_if<semantic::SolidFill>(&std::get<semantic::FillStyleValue>(painted.value));ASSERT_NE(y,nullptr);EXPECT_FLOAT_EQ(y->color.a,x->color.a*.4F);++checked;}
        if(const auto* a=std::get_if<semantic::StrokeStyleValue>(&prop.value))if(const auto* x=std::get_if<semantic::SolidStroke>(a)){
            const auto* y=std::get_if<semantic::SolidStroke>(&std::get<semantic::StrokeStyleValue>(painted.value));ASSERT_NE(y,nullptr);EXPECT_FLOAT_EQ(y->color.a,x->color.a*.8F);++checked;}
    }
    EXPECT_GT(checked,0);EXPECT_EQ(h.runtime.semanticObjectCount(),0U);EXPECT_EQ(editor.submittedOperationCount(),0U);
    p.sequence=3;p.timestampNs=3000;p.phase=input::PointerPhase::kCancel;batch.samples={p};ASSERT_TRUE(h.runtime.submit(batch));
    EXPECT_EQ(h.runtime.semanticObjectCount(),0U);ASSERT_TRUE(editor.setShapeCreationPreviewOpacity(std::nullopt));
}

TEST(StickyPreviewOpacity, SessionOnlyAndFoldedPreviewDoesNotMutateModel) {
    Host h(true);auto& editor=h.runtime.qualificationRuntime();
    EXPECT_FALSE(editor.setStickyCreationPreviewOpacity(-.1F));
    EXPECT_FALSE(editor.setStickyCreationPreviewOpacity(std::numeric_limits<float>::infinity()));
    ASSERT_TRUE(editor.setStickyCreationPreviewOpacity(.55F));
    runtime::CanvasControlRequest tool;tool.clientId=7091;tool.requestId=1;tool.target=h.facade.mountedCanvasTargets().front();
    tool.payload.kind=runtime::CanvasControlPayloadKind::kSelectCreationPreset;tool.payload.creationPreset=runtime::CanvasCreationPreset::kSticky;
    ASSERT_EQ(h.facade.submitCanvasControl(tool).state,runtime::ProductControlState::kQueued);ASSERT_TRUE(h.runtime.ownerPump());
    ASSERT_TRUE(h.runtime.hoverSelectionAtViewPoint(40,60));ASSERT_NE(editor.selectionOverlay(),nullptr);ASSERT_TRUE(editor.selectionOverlay()->creationHover());EXPECT_FLOAT_EQ(editor.selectionOverlay()->creationHover()->opacity,.55F);
    ASSERT_TRUE(h.runtime.registerSource(7091));input::PlatformPointerSample p;p.source=7091;p.pointer=1;p.sequence=1;p.timestampNs=1000;p.phase=input::PointerPhase::kDown;p.x=40;p.y=60;
    input::PlatformPointerBatch batch;batch.samples={p};ASSERT_TRUE(h.runtime.submit(batch));EXPECT_FALSE(editor.setStickyCreationPreviewOpacity(std::nullopt));
    ASSERT_NE(editor.selectionOverlay(),nullptr);ASSERT_TRUE(editor.selectionOverlay()->creationPreview());const auto& drawn=*editor.selectionOverlay()->creationPreview();
    auto it=std::find_if(drawn.properties.entries.begin(),drawn.properties.entries.end(),[](const auto& e){return e.field_id==3U;});ASSERT_NE(it,drawn.properties.entries.end());EXPECT_FLOAT_EQ(std::get<float>(it->value),.55F);
    EXPECT_EQ(h.runtime.semanticObjectCount(),0U);EXPECT_EQ(editor.submittedOperationCount(),0U);
    p.sequence=2;p.timestampNs=2000;p.phase=input::PointerPhase::kCancel;batch.samples={p};ASSERT_TRUE(h.runtime.submit(batch));EXPECT_EQ(h.runtime.semanticObjectCount(),0U);ASSERT_TRUE(editor.setStickyCreationPreviewOpacity(std::nullopt));
}
