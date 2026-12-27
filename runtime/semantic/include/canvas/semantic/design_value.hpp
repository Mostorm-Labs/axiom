#pragma once
#include "canvas/semantic/text_style.hpp"
#include <cstdint>
#include <optional>
#include <variant>
#include <vector>
namespace canvas::semantic {

enum class DesignAxis : std::uint8_t { kInvalid = 0, kHorizontal = 1, kVertical = 2 };
enum class DesignAlign : std::uint8_t { kInvalid = 0, kStart = 1, kCenter = 2, kEnd = 3 };
enum class DesignSizing : std::uint8_t { kInvalid = 0, kFixed = 1, kHug = 2, kFill = 3 };

struct DesignDimension final {
    DesignSizing sizing = DesignSizing::kInvalid;
    std::optional<double> fixed_value;
    bool operator==(const DesignDimension&) const = default;
};
struct FrameChildConstraint final {
    ObjectId object_id{};
    std::optional<DesignDimension> width;
    std::optional<DesignDimension> height;
    bool operator==(const FrameChildConstraint&) const = default;
};
struct FrameContentV1 final {
    std::uint32_t version = 1;
    DesignAxis axis = DesignAxis::kInvalid;
    DesignDimension width, height;
    double padding_left = 0, padding_top = 0, padding_right = 0, padding_bottom = 0;
    double gap = 0;
    DesignAlign main_align = DesignAlign::kInvalid, cross_align = DesignAlign::kInvalid;
    std::vector<FrameChildConstraint> children;
    bool operator==(const FrameContentV1&) const = default;
};

struct SourcePathElement final {
    ObjectId definition_id{}, source_object_id{};
    bool operator==(const SourcePathElement&) const = default;
};
using SourcePath = std::vector<SourcePathElement>;
struct InstanceMapping final {
    SourcePath source;
    ObjectId materialized_id{};
    bool operator==(const InstanceMapping&) const = default;
};

enum class VariableType : std::uint8_t { kInvalid = 0, kColor = 1, kSpacing = 2, kTextStyle = 3 };
using DesignValue = std::variant<std::monostate, ColorValue, double, TextStyle>;
enum class EndpointAffinity : std::uint8_t { kInvalid = 0, kBefore = 1, kAfter = 2 };
struct TextEndpoint final {
    ObjectId endpoint_id{}, paragraph_id{};
    std::uint32_t scalar_offset = 0;
    EndpointAffinity affinity = EndpointAffinity::kInvalid;
    bool operator==(const TextEndpoint&) const = default;
};
struct TextRange final {
    ObjectId range_id{};
    TextEndpoint start{}, end{};
    bool operator==(const TextRange&) const = default;
};
enum class DesignTargetKind : std::uint8_t {
    kInvalid = 0, kProperty = 1, kFrameGap = 2, kTextStyle = 3,
    kFramePaddingLeft = 4, kFramePaddingTop = 5, kFramePaddingRight = 6,
    kFramePaddingBottom = 7, kFillColor = 8, kStrokeColor = 9,
};
enum class TextContainerKind : std::uint8_t { kInvalid = 0, kTextObject = 1, kShapeLabel = 2, kTableCell = 3 };
struct TextContainer final {
    TextContainerKind kind = TextContainerKind::kInvalid;
    std::optional<ObjectId> row_id, column_id;
    bool operator==(const TextContainer&) const = default;
};
struct DesignTarget final {
    ObjectId object_id{};
    std::optional<SourcePath> instance_source;
    DesignTargetKind kind = DesignTargetKind::kInvalid;
    std::optional<std::uint32_t> property_field_id;
    std::optional<ObjectId> text_range_id;
    std::optional<TextContainer> text_container;
    bool operator==(const DesignTarget&) const = default;
};
enum class InstanceOverrideAction : std::uint8_t { kInvalid = 0, kSetValue = 1, kMaskChild = 2 };
struct InstanceOverride final {
    ObjectId override_id{};
    std::optional<DesignTarget> target;
    InstanceOverrideAction action = InstanceOverrideAction::kInvalid;
    std::variant<std::monostate, PropertyValue, DesignValue> value;
    std::optional<SourcePath> masked_child;
    bool operator==(const InstanceOverride&) const = default;
};
struct ComponentInstanceContentV1 final {
    std::uint32_t version = 1;
    ObjectId definition_id{};
    std::vector<InstanceMapping> mappings;
    std::vector<InstanceOverride> overrides;
    bool operator==(const ComponentInstanceContentV1&) const = default;
};

} // namespace canvas::semantic
