#pragma once
#include "canvas/semantic/compact_stroke.hpp"

#include "canvas/semantic/property_value.hpp"
#include "canvas/semantic/semantic_geometry.hpp"
#include "canvas/semantic/semantic_id.hpp"
#include "canvas/semantic/section_content.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace canvas::semantic {

enum class ImageContentMode : std::uint8_t {
    kInvalid = 0,
    kFit = 1,
    kFill = 2,
    kStretch = 3,
};

struct ImageContent final {
    ResourceId resource_id{};
    double intrinsic_width = 0.0;
    double intrinsic_height = 0.0;
    std::optional<NormalizedRect> source_rect;
    ImageContentMode content_mode = ImageContentMode::kStretch;
    double width = 0.0;
    double height = 0.0;

    bool operator==(const ImageContent&) const = default;
};

struct VectorPathContent final {
    VectorPathGeometry geometry{};

    bool operator==(const VectorPathContent&) const = default;
};

enum class BrushBlendMode : std::uint8_t {
    kNormal = 1,
    kHighlighter = 2,
};

struct CurvePoint01 final {
    float x = 0.0F;
    float y = 0.0F;

    bool operator==(const CurvePoint01&) const = default;
};

struct PiecewiseLinearCurve01 final {
    std::vector<CurvePoint01> points;

    bool operator==(const PiecewiseLinearCurve01&) const = default;
};

struct PressureMapping final {
    bool enabled = false;
    std::optional<PiecewiseLinearCurve01> size_curve;
    std::optional<PiecewiseLinearCurve01> opacity_curve;

    bool operator==(const PressureMapping&) const = default;
};

struct TiltMapping final {
    bool enabled = false;
    float size_influence = 0.0F;
    float angle_influence = 0.0F;

    bool operator==(const TiltMapping&) const = default;
};

struct SmoothingSettings final {
    float amount = 0.0F;

    bool operator==(const SmoothingSettings&) const = default;
};

struct SpacingSettings final {
    float normalized_spacing = 0.0F;

    bool operator==(const SpacingSettings&) const = default;
};

struct BrushDescriptor final {
    std::uint32_t brush_family_id = 0;
    std::uint32_t brush_version = 0;
    ColorValue color{};
    double nominal_size = 0.0;
    float opacity = 0.0F;
    PressureMapping pressure{};
    TiltMapping tilt{};
    SmoothingSettings smoothing{};
    SpacingSettings spacing{};
    BrushBlendMode blend_mode = BrushBlendMode::kNormal;
    std::optional<ResourceId> texture_resource_id;

    bool operator==(const BrushDescriptor&) const = default;
};

struct StrokeSample final {
    Vec2 position{};
    float pressure = 0.0F;
    Vec2 tilt{};

    bool operator==(const StrokeSample&) const = default;
};

struct VectorStrokeData final {
    std::vector<StrokeSample> samples;

    bool operator==(const VectorStrokeData&) const = default;
};

struct DabInstance final {
    Vec2 center{};
    double size = 0.0;
    float rotation = 0.0F;
    float opacity = 0.0F;

    bool operator==(const DabInstance&) const = default;
};

struct DabStrokeData final {
    std::vector<DabInstance> dabs;

    bool operator==(const DabStrokeData&) const = default;
};

using StrokeData = std::variant<VectorStrokeData, DabStrokeData>;

struct StrokeRecord final {
    BrushDescriptor brush{};
    std::uint64_t deterministic_seed = 0;
    StrokeData data{};

    bool operator==(const StrokeRecord&) const = default;
};

struct VectorStrokeContent final {
    StrokeRecord stroke{};

    bool operator==(const VectorStrokeContent&) const = default;
};

struct DabStrokeContent final {
    StrokeRecord stroke{};

    bool operator==(const DabStrokeContent&) const = default;
};

struct TextStyle final {
    std::optional<ResourceId> font_resource_id;
    double font_size = 0.0;
    std::uint32_t weight = 0;
    bool italic = false;
    bool underline = false;
    ColorValue color{};
    bool strikethrough = false;

    bool operator==(const TextStyle&) const = default;
};

enum class ParagraphAlignment : std::uint8_t {
    kInvalid = 0,
    kLeft = 1,
    kCenter = 2,
    kRight = 3,
    kJustify = 4,
};

struct ParagraphStyle final {
    ParagraphAlignment alignment = ParagraphAlignment::kInvalid;
    double line_height = 0.0;
    double spacing_before = 0.0;
    double spacing_after = 0.0;
    bool bulleted = false;

    bool operator==(const ParagraphStyle&) const = default;
};

struct TextRun final {
    std::string text;
    TextStyle style{};

    bool operator==(const TextRun&) const = default;
};

struct Paragraph final {
    ObjectId id{};
    ParagraphStyle style{};
    std::vector<TextRun> runs;

    bool operator==(const Paragraph&) const = default;
};

struct RichTextDocument final {
    std::vector<Paragraph> paragraphs;

    bool operator==(const RichTextDocument&) const = default;
};

struct RichTextLayout final {
    double wrap_width = 0.0;
    bool operator==(const RichTextLayout&) const = default;
};
struct RichTextContent final {
    RichTextDocument document{};
    std::optional<RichTextLayout> layout = std::nullopt;

    bool operator==(const RichTextContent&) const = default;
};

struct TableAxis final {
    ObjectId id{};
    double size = 48;
    bool operator==(const TableAxis&) const = default;
};
struct TableCell final {
    RichTextContent text{};
    ColorValue fill{1,1,1,1};
    bool operator==(const TableCell&) const = default;
};
// Versioned grid paint is independent of row/column geometry. SketchStyleV1
// separately versions derived grid paths; grid color/width remain owned here.
struct TableGridStyle final {
    std::uint32_t version = 1;
    ColorValue color{0.25F,0.28F,0.32F,1};
    double width = 1;
    bool operator==(const TableGridStyle&) const = default;
};
struct TableContent final {
    std::vector<TableAxis> rows, columns;
    std::vector<TableCell> cells; // row-major; row/column IDs are identity
    TableGridStyle grid{};
    bool operator==(const TableContent&) const = default;
};

// Shape remains a hierarchy leaf.  Version 3 optionally embeds a RichText
// label in the same canonical object; it is never materialized as a child
// object or a second text owner.
[[nodiscard]] constexpr bool isFlowchartShape(std::uint32_t kind) noexcept {
    return kind == 4U || kind == 5U;
}

struct ShapeContent final {
    std::uint32_t shape_kind = 0;
    double width = 0.0;
    double height = 0.0;
    std::optional<RichTextContent> label = std::nullopt;

    bool operator==(const ShapeContent&) const = default;
};

struct InsertTextStep final {
    ObjectId paragraph_id{};
    std::uint32_t scalar_offset = 0;
    std::string text;
    TextStyle style{};

    bool operator==(const InsertTextStep&) const = default;
};

struct DeleteTextStep final {
    ObjectId paragraph_id{};
    std::uint32_t start_scalar = 0;
    std::uint32_t scalar_count = 0;

    bool operator==(const DeleteTextStep&) const = default;
};

struct SplitParagraphStep final {
    ObjectId paragraph_id{};
    std::uint32_t scalar_offset = 0;
    ObjectId new_paragraph_id{};

    bool operator==(const SplitParagraphStep&) const = default;
};

struct MergeParagraphStep final {
    ObjectId first_paragraph_id{};
    ObjectId second_paragraph_id{};

    bool operator==(const MergeParagraphStep&) const = default;
};

struct SetInlineStyleStep final {
    ObjectId paragraph_id{};
    std::uint32_t start_scalar = 0;
    std::uint32_t scalar_count = 0;
    TextStyle style{};

    bool operator==(const SetInlineStyleStep&) const = default;
};

struct SetParagraphStyleStep final {
    ObjectId paragraph_id{};
    ParagraphStyle style{};

    bool operator==(const SetParagraphStyleStep&) const = default;
};

struct RichTextState final {
    std::uint32_t kind_version = 0;
    RichTextContent content{};
    bool operator==(const RichTextState&) const = default;
};
struct SetRichTextLayoutStep final {
    std::uint32_t target_kind_version = 0;
    std::optional<RichTextLayout> layout = std::nullopt;
    bool operator==(const SetRichTextLayoutStep&) const = default;
};
struct RestoreRichTextStateStep final {
    RichTextState state{};
    bool operator==(const RestoreRichTextStateStep&) const = default;
};
using RichTextStep = std::variant<
    InsertTextStep,
    DeleteTextStep,
    SplitParagraphStep,
    MergeParagraphStep,
    SetInlineStyleStep,
    SetParagraphStyleStep,
    SetRichTextLayoutStep,
    RestoreRichTextStateStep>;

struct RichTextDelta final {
    std::uint32_t delta_version = 0;
    std::vector<RichTextStep> steps;
    std::vector<std::uint8_t> expected_state_digest{};

    bool operator==(const RichTextDelta&) const = default;
};

struct AutoPerimeterAnchor final {
    std::optional<Vec2> hint;

    bool operator==(const AutoPerimeterAnchor&) const = default;
};

struct StablePortAnchor final {
    std::uint32_t port_id = 0;

    bool operator==(const StablePortAnchor&) const = default;
};

using AnchorRef = std::variant<AutoPerimeterAnchor, StablePortAnchor>;

struct FreePointEndpoint final {
    Vec2 point{};

    bool operator==(const FreePointEndpoint&) const = default;
};

struct AttachedEndpoint final {
    ObjectId target_object_id{};
    AnchorRef anchor{};

    bool operator==(const AttachedEndpoint&) const = default;
};

using ConnectorEndpointValue = std::variant<FreePointEndpoint, AttachedEndpoint>;

struct ConnectorEndpoint final {
    ConnectorEndpointValue value{};

    bool operator==(const ConnectorEndpoint&) const = default;
};

enum class ConnectorRouting : std::uint8_t {
    kStraight = 1,
    kOrthogonal = 2,
    kCurved = 3,
};

inline constexpr double kConnectorDefaultBend = 0.18;
inline constexpr double kConnectorMaxBend = 2.0;

[[nodiscard]] constexpr std::uint32_t connectorKindVersion(ConnectorRouting routing) noexcept {
    return routing == ConnectorRouting::kCurved ? 2U : 1U;
}

struct ConnectorContent final {
    ConnectorEndpoint start{};
    ConnectorEndpoint end{};
    ConnectorRouting routing = ConnectorRouting::kStraight;
    double bend = 0.0;

    bool operator==(const ConnectorContent&) const = default;
};

struct StickyContent final {
    double width = 0.0;
    double height = 0.0;

    bool operator==(const StickyContent&) const = default;
};

struct GroupContent final {
    bool operator==(const GroupContent&) const = default;
};

struct BrushStageBinding final { std::uint32_t stage_id=0, declared_mode=0, node_id=0, node_version=0; bool active=false; bool operator==(const BrushStageBinding&) const = default; };
struct BrushVectorParameters final { double size=0, thinning=0, smoothing=0, streamline=0; std::uint32_t pressure_source=0, missing_pressure=0, easing_id=0; bool start_cap=false, end_cap=false; double start_taper=0, end_taper=0; bool operator==(const BrushVectorParameters&) const = default; };
struct BrushSolidPaint final { double red=0, green=0, blue=0, alpha=0, opacity=0; std::uint32_t blend=0, color_space=0; bool operator==(const BrushSolidPaint&) const = default; };
struct BrushResourceBinding final { ObjectId resource_id{}; std::string content_sha256; std::uint32_t kind=0, decode_version=0, channel=0, color_space=0, sampling=0, wrap=0; bool operator==(const BrushResourceBinding&) const = default; };
struct BrushExecutionSnapshot final { std::uint32_t snapshot_version=1, package_revision=1, pipeline_version=1, defaults_version=1, profile_id=1, signal_schema_version=1; ObjectId package_id{}; std::vector<BrushStageBinding> stages; BrushVectorParameters vector{}; BrushSolidPaint paint{}; std::vector<BrushResourceBinding> resources; std::uint64_t seed=0; std::uint32_t material_mode=1; double marker_head_angle=0.0, marker_head_width=1.0; bool operator==(const BrushExecutionSnapshot&) const = default; };
struct BrushConfirmedSample final { Vec2 position{}; std::optional<double> pressure; bool operator==(const BrushConfirmedSample&) const = default; };
struct BrushVectorOutput final { std::vector<Vec2> outline; std::uint32_t fill_rule=1; bool closed=true; bool operator==(const BrushVectorOutput&) const = default; };
struct BrushStrokeRecord final { BrushExecutionSnapshot snapshot{}; std::vector<BrushConfirmedSample> confirmed_samples; BrushVectorOutput vector_output{}; bool operator==(const BrushStrokeRecord&) const = default; };
struct BrushStrokeContent final { BrushStrokeRecord stroke{}; bool operator==(const BrushStrokeContent&) const = default; };
struct DabBrushStrokeRecord final {
    BrushExecutionSnapshot snapshot{};
    std::vector<BrushConfirmedSample> confirmed_samples;
    DabStrokeData dab_output{};
    std::uint64_t dab_digest = 0;
    bool operator==(const DabBrushStrokeRecord&) const = default;
};
struct DabBrushStrokeContent final { DabBrushStrokeRecord stroke{}; bool operator==(const DabBrushStrokeContent&) const = default; };


// Frozen V1 ObjectContent branches. Compatibility between ObjectKind and its
// branch is an Operation validation concern beginning in GT-G1-04.
using ObjectContent = std::variant<
    ShapeContent,
    ImageContent,
    VectorPathContent,
    RichTextContent,
    VectorStrokeContent,
    DabStrokeContent,
    ConnectorContent,
    StickyContent,
    GroupContent,
    BrushStrokeContent,
    DabBrushStrokeContent,
    SectionContent, TableContent, CompactStrokeContent>;

} // namespace canvas::semantic
