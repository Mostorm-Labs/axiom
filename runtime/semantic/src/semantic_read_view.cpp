#include "canvas/semantic/semantic_read_view.hpp"

namespace canvas::semantic {
// The owner verifies affinity at capture. Compare before any borrowed state
// is read. A view cannot outlive its owner or its owning execution context.
const void* SemanticReadView::currentAffinity() noexcept {
    static thread_local unsigned char marker;
    return &marker;
}
}
