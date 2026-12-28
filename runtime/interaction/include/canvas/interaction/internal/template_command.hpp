#pragma once

#include <array>
#include <cstdint>
#include "canvas/foundation/object_id.hpp"

namespace canvas::interaction::internal {
enum class TemplateAction { authorize, create, inspect, setOpacity, clearOpacity };
enum class TemplateStatus { rejected, denied, stale, success };

struct TemplateIdentity {
    foundation::ObjectId definition, source, instance, materialized;
};

struct TemplateCommit {
    foundation::ObjectId operation;
    std::uint64_t epoch{}, ordinal{}, generation{};
};

struct TemplateRequest {
    TemplateAction action;
    std::uint64_t generation{}, permissionRevision{};
    TemplateIdentity ids;
    TemplateCommit creation;
    double width{}, height{};
    std::array<float,4> fill{};
    float opacity{};
};

struct TemplateResult {
    TemplateStatus status = TemplateStatus::rejected;
    std::uint64_t permissionRevision{};
    TemplateIdentity ids;
    TemplateCommit commit;
    double width{}, height{};
    std::array<float,4> fill{};
    float sourceOpacity = 1, opacity = 1;
    bool overridden{};
};
} // namespace canvas::interaction::internal
