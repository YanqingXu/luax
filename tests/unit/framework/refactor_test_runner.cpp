/** @file refactor_test_runner.cpp @brief 聚焦编译器和 VM 行为的回归测试运行器。 */
#include "test_framework/test_framework.hpp"

void registerExpressionEmitterTests();
void registerStatementEmitterTests();
void registerScopeManagerTests();
void registerJumpPatcherTests();
void registerCodegenStateTests();
void registerCodegenCharacterizationTests();
void registerValuePipelineTests();
void registerParserRecursionTests();
void registerVMTraceDebugTests();
void registerVMOperandErrorTests();

int main(int argc, char** argv) {
    registerExpressionEmitterTests();
    registerStatementEmitterTests();
    registerScopeManagerTests();
    registerJumpPatcherTests();
    registerCodegenStateTests();
    registerCodegenCharacterizationTests();
    registerValuePipelineTests();
    registerParserRecursionTests();
    registerVMTraceDebugTests();
    registerVMOperandErrorTests();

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
