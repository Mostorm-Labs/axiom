#pragma once

#if defined(AXIOM_SNAPSHOT_CAPTURE_TEST_HOOKS)
#include <functional>
namespace canvas::semantic::internal {
// One-shot hook for isolated qualification builds; absent from ordinary SDKs.
void setSnapshotEncodingTestHook(std::function<void()>);
void runSnapshotEncodingTestHook();
}
#endif
