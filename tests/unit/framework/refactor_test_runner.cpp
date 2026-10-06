/** @file refactor_test_runner.cpp @brief Focused compiler/VM behavior regression runner. */
#include "test_framework/test_framework.hpp"

void registerExpressionEmitterTests();
void registerStatementEmitterTests();
void registerScopeManagerTests();
void registerJumpPatcherTests();
void registerCodegenStateTests();
void registerCodegenCharacterizationTests();
void registerValuePipelineTests();
void registerVMTraceDebugTests();

int main(int argc, char** argv) {
    registerExpressionEmitterTests();
    registerStatementEmitterTests();
    registerScopeManagerTests();
    registerJumpPatcherTests();
    registerCodegenStateTests();
    registerCodegenCharacterizationTests();
    registerValuePipelineTests();
    registerVMTraceDebugTests();

    auto& registry = TestFramework::TestRegistry::getInstance();
    TestFramework::TestRegistry::RunOptions options;
    if (argc > 1) {
        options.filter = argv[1];
    }
    const int failures = registry.runTests(options);
    std::cout << "Selected tests: " << registry.getLastRunTestCount()
              << ", assertions: " << registry.getLastTotalCount()
              << ", failures: " << failures << "\n";
    return registry.getLastRunTestCount() == 0 ? 2 : failures != 0;
}
