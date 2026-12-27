#pragma once

#include "canvas/semantic/change_set.hpp"

#include <utility>
#include <vector>

namespace canvas::interaction::internal {
// Accumulate semantic effects in commit order. In particular, a transition
// that removes design state is still a design change even if the final state
// is absent. Object merging keeps the existing three-argument normalization.
class IntentSceneChanges final {
 public:
  void append(const semantic::ChangeSet& changes) {
    objects_.insert(objects_.end(), changes.objects().begin(), changes.objects().end());
    resources_.insert(resources_.end(), changes.resourceChanges().begin(), changes.resourceChanges().end());
    background_ |= changes.documentBackgroundChanged();
    design_ |= changes.designStateChanged();
  }
  [[nodiscard]] semantic::ChangeSet finish(semantic::SemanticGeneration before,
                                            semantic::SemanticGeneration after) && {
    auto objects = semantic::ChangeSet::fromChanges(before, after, std::move(objects_));
    std::vector<semantic::ObjectSemanticChange> normalized(objects.objects().begin(), objects.objects().end());
    return semantic::ChangeSet::fromChanges(before, after, std::move(normalized), std::move(resources_), background_, design_);
  }
 private:
  std::vector<semantic::ObjectSemanticChange> objects_;
  std::vector<semantic::ResourceManifestSemanticChange> resources_;
  bool background_ = false;
  bool design_ = false;
};
} // namespace canvas::interaction::internal
