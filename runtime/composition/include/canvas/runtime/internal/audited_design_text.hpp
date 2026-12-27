#pragma once

#include "canvas/semantic/semantic_read_view.hpp"
#include "../../../../../interaction/src/document_variable_frame_text_subtree.hpp"

#include <memory>
#include <optional>
#include <span>

namespace canvas::text { class RichTextLayoutService; }
namespace canvas::runtime {
class ResourceProvider;
class RuntimeCompositionCore;

struct AuditedTextSize final {
  double width = 0;
  double height = 0;
};

// Ephemeral capability created only by the owning Composition. It measures
// only live RichText records in the already-audited input. It cannot be copied
// or retained and reports failure to the enclosing scope even when ignored.
class AuditedDesignTextMeasurer final {
 public:
  ~AuditedDesignTextMeasurer();
  AuditedDesignTextMeasurer(const AuditedDesignTextMeasurer&) = delete;
  AuditedDesignTextMeasurer& operator=(const AuditedDesignTextMeasurer&) = delete;
  [[nodiscard]] std::optional<AuditedTextSize> measure(semantic::ObjectId, std::optional<double> width);
  [[nodiscard]] std::optional<AuditedTextSize> measureThemed(semantic::ObjectId, std::optional<double> width);
  [[nodiscard]] std::optional<interaction::document_variables::FrameTextSubtreeValues>
  resolveFrameTextSubtree(semantic::ObjectId root);

 private:
  friend class RuntimeCompositionCore;
  AuditedDesignTextMeasurer(const semantic::SemanticReadView&, std::span<const semantic::ObjectRecord>,
      const semantic::ResourceManifest&, const ResourceProvider&, text::RichTextLayoutService&);
  [[nodiscard]] std::optional<AuditedTextSize> measureImpl(semantic::ObjectId, std::optional<double>, bool);
  [[nodiscard]] bool finish() const;
  class Impl;
  std::unique_ptr<Impl> impl_;
};
} // namespace canvas::runtime
