#pragma once
// Isolated stand-in for the scoped callback contract; never a Runtime proof.
#include "canvas/interaction/canvas_editing_runtime.hpp"
#include "canvas/text/text_layout.hpp"
#include <functional>
#include <optional>
#include <type_traits>
#include <utility>

namespace canvas::runtime {
class RuntimeCompositionCore {
 public:
  RuntimeCompositionCore(interaction::CanvasEditingRuntime& owner, text::RichTextLayoutService& service,
                         const ResourceProvider& provider, const semantic::ResourceManifest& manifest)
      : owner_(owner), service_(service), provider_(provider), manifest_(manifest) {}
  template<class Callback> auto withSemanticTextResources(const semantic::SemanticReadView& view, Callback&& callback) noexcept
      -> std::optional<std::invoke_result_t<Callback, text::RichTextLayoutService&, const ResourceProvider&>> {
    using Result = std::invoke_result_t<Callback, text::RichTextLayoutService&, const ResourceProvider&>;
    if (!owner_.ownsSemanticReadView(view) || view.manifest() != &manifest_) return {};
    try {
      Result result = std::forward<Callback>(callback)(service_, provider_);
      if (!owner_.ownsSemanticReadView(view) || view.manifest() != &manifest_) return {};
      return std::optional<Result>{std::move(result)};
    } catch (...) { return {}; }
  }
 private:
  interaction::CanvasEditingRuntime& owner_;
  text::RichTextLayoutService& service_;
  const ResourceProvider& provider_;
  const semantic::ResourceManifest& manifest_;
};
}
