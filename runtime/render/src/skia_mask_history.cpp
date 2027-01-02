#include "skia_mask_history.hpp"
#include "navigation_mask_plan.hpp"
namespace canvas::render::internal {
// Charge and discharge in the library with the same private observation
// flags. Callers (including probes) may release the last shared owner.
NavigationMaskCharge::~NavigationMaskCharge() {
    MPS_IF(mps::uncharge(this));
    if (usage) {
        usage->bytes -= bytes;
        if (usage->owner) usage->owner->bytes -= bytes;
    }
}

MaskHistorySourceCharge::~MaskHistorySourceCharge() {
    if (!usage) return;
    usage->bytes -= bytes;
    usage->sources.erase(source.get());
#if defined(AXIOM_UR2D_TESTS) || defined(AXIOM_MASK_PRIMITIVE_OBSERVATION)
    usage->categories[0] -= bytes;
#endif
}

PreparedMaskPrimitive::~PreparedMaskPrimitive() {
    if (!usage) return;
    usage->bytes -= bytes;
#if defined(AXIOM_UR2D_TESTS) || defined(AXIOM_MASK_PRIMITIVE_OBSERVATION)
    usage->categories[1] -= bytes;
#endif
}

MaskHistoryPlan::~MaskHistoryPlan() {
    if (retireIdentity) retireIdentity();
    if (!usage) return;
    usage->bytes -= bytes;
#if defined(AXIOM_UR2D_TESTS) || defined(AXIOM_MASK_PRIMITIVE_OBSERVATION)
    usage->categories[2] -= bytes;
#endif
}

std::shared_ptr<PreparedMaskPrimitive> makePreparedMaskPrimitive(){return std::make_shared<PreparedMaskPrimitive>();}
}
