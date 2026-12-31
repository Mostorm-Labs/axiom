#pragma once
#include "canvas/render/internal/temporary_outline.hpp"
#include "include/core/SkPath.h"
#include <utility>
namespace canvas::render::internal {
class TemporaryNativeOutline final {
public:
    explicit TemporaryNativeOutline(SkPath value) : path(std::move(value)) {}
    SkPath path;
};
}
