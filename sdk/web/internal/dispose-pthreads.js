// Private Emscripten module hook. Each SDK instance owns its pool.
if (!ENVIRONMENT_IS_PTHREAD) {
  Module['disposeAxiomThreadPool'] = () => PThread.terminateAllThreads();
}
