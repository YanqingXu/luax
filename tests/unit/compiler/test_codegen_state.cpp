/**
 * @file test_codegen_state.cpp
 * @brief CodeGenerator 状态边界测试。
 */

#include "../framework/test_framework.hpp"
#include "../framework/runtime_fixture.hpp"
#include "common/lua_error.hpp"
#include "compiler/codegen/codegen.hpp"
#include "compiler/codegen/codegen_state.hpp"
#include "compiler/parser/parser.hpp"
#include "core/function.hpp"
#include "core/gc_string.hpp"
#include "gc/root.hpp"
#include "runtime/runtime_services.hpp"

#include <expected>
#include <memory>
#include <memory_resource>
#include <new>
#include <string>
#include <type_traits>
#include <utility>

using luax::usize;
using luax::StrView;
using namespace luax::core;
using namespace LuaTest;

namespace {

constexpr const char* kSuiteName = "Codegen State";

class FailingCodegenResource final : public std::pmr::memory_resource {
public:
    void failAfter(usize allocations) noexcept {
        allocationsUntilFailure_ = allocations;
    }

    void disableFailure() noexcept {
        allocationsUntilFailure_ = 0;
    }

private:
    void* do_allocate(std::size_t bytes, std::size_t alignment) override {
        if (allocationsUntilFailure_ != 0 && --allocationsUntilFailure_ == 0) {
            throw std::bad_alloc();
        }
        return std::pmr::new_delete_resource()->allocate(bytes, alignment);
    }

    void do_deallocate(void* pointer, std::size_t bytes, std::size_t alignment) override {
        std::pmr::new_delete_resource()->deallocate(pointer, bytes, alignment);
    }

    bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
        return this == &other;
    }

    usize allocationsUntilFailure_ = 0;
};

void testResetForProtoClearsTransientState(TestSuite& suite) {
    RuntimeServices services = compilerTestServices();
    CodegenState state(services);

    Proto oldProto{&services.runtimeAllocator};
    state.resetForProto(oldProto, false);
    state.pc = 12;
    state.currentLine = 34;
    state.localScope.declareLocal("old", 0, state.registers);
    state.localScope.activateLocals(1, state.registers);
    state.upvalueContext.add("captured", true, 0);
    state.blockManager.enterBlock(true, 1);
    state.blockManager.setPendingJumps(9);
    state.registers.setFreeReg(5);

    Proto proto{&services.runtimeAllocator};
    state.resetForProto(proto, true, "state_test.lua");

    ASSERT_TRUE(suite, state.proto == &proto, "state should bind current proto");
    ASSERT_EQ(suite, 0, state.pc, "pc should reset");
    ASSERT_EQ(suite, 0, state.currentLine, "current line should reset");
    ASSERT_EQ(suite, 0, state.registers.current(), "register allocator should reset");
    ASSERT_TRUE(suite, state.localScope.locals().empty(), "locals should clear");
    ASSERT_EQ(suite, 0, state.localScope.activeCount(), "active locals should reset");
    ASSERT_EQ(suite, -1, state.upvalueContext.find("captured"), "upvalues should clear");
    ASSERT_TRUE(suite, state.blockManager.currentBlock() == nullptr, "block stack should clear");
    ASSERT_EQ(suite, NO_JUMP, state.blockManager.pendingJumps(), "pending jump list should reset");
    ASSERT_TRUE(suite, proto.isVararg(), "proto vararg flag should be set");
    ASSERT_EQ(suite, 2, static_cast<int>(proto.getMaxStackSize()), "proto minimum stack should be set");
    ASSERT_TRUE(suite, proto.getSource() != nullptr, "proto source should be set");
    ASSERT_EQ(suite, OwnedStr("state_test.lua"), proto.getSource()->getData(), "proto source should match");
}

void testTryGenerateReturnsExpectedType(TestSuite& suite) {
    using GenerateResult = decltype(std::declval<CodeGenerator&>().tryGenerate(std::declval<const Chunk&>()));
    bool hasExpectedSignature = std::is_same_v<GenerateResult, std::expected<Proto*, CodegenError>>;
    ASSERT_TRUE(suite, hasExpectedSignature, "tryGenerate returns expected proto or codegen error");
}

void testTryGenerateReturnsProtoOnSuccess(TestSuite& suite) {
    Parser parser("return 42");
    auto parsed = parser.parse();
    ASSERT_TRUE(suite, parsed.has_value(), "valid source should parse");
    if (!parsed) {
        return;
    }

    RuntimeServices services = compilerTestServices();
    CodeGenerator codegen(services);
    auto generated = codegen.tryGenerate(*parsed, "=(codegen expected success)");

    ASSERT_TRUE(suite, generated.has_value(), "valid chunk should generate a proto");
    if (!generated) {
        return;
    }

    Proto* proto = *generated;
    ASSERT_TRUE(suite, proto != nullptr, "generated proto should not be null");
    ASSERT_TRUE(suite, proto->getSource() != nullptr, "generated proto should keep source name");
    ASSERT_EQ(suite, OwnedStr("=(codegen expected success)"), proto->getSource()->getData(),
              "generated proto source should match");
}

void testTryGenerateReturnsCodegenErrorOnFailure(TestSuite& suite) {
    Parser parser("break");
    auto parsed = parser.parse();
    ASSERT_TRUE(suite, parsed.has_value(), "semantic codegen failure source should still parse");
    if (!parsed) {
        return;
    }

    RuntimeServices services = compilerTestServices();
    CodeGenerator codegen(services);
    auto generated = codegen.tryGenerate(*parsed, "=(codegen expected failure)");

    ASSERT_TRUE(suite, !generated.has_value(), "invalid codegen input should return CodegenError");
    if (generated) {
        return;
    }

    const CodegenError& error = generated.error();
    std::string message = error.what();
    ASSERT_TRUE(suite, message.find("no loop to break") != std::string::npos,
                "CodegenError should preserve the original message");
    ASSERT_TRUE(suite, (std::is_base_of<LuaError, CodegenError>::value),
                "CodegenError derives from LuaError");
}

void testGenerateKeepsThrowingForCompatibility(TestSuite& suite) {
    Parser parser("break");
    auto parsed = parser.parse();
    ASSERT_TRUE(suite, parsed.has_value(), "semantic codegen failure source should still parse");
    if (!parsed) {
        return;
    }

    RuntimeServices services = compilerTestServices();
    CodeGenerator codegen(services);

    bool threwCodegenError = false;
    try {
        (void)codegen.generate(*parsed, "=(codegen compatibility failure)");
    } catch (const CodegenError& error) {
        threwCodegenError = std::string(error.what()).find("no loop to break") != std::string::npos;
    }

    ASSERT_TRUE(suite, threwCodegenError, "legacy generate should still throw on codegen failure");
}

void testCompilationPolicyBoundsCodeGeneration(TestSuite& suite) {
    const auto generateWith = [&](StrView source, const auto& configure) {
        EngineContext context{testMemoryResource()};
        RuntimeServices services = context.services();
        Parser parser{OwnedStr(source), services};
        auto parsed = parser.parse();
        if (!parsed) {
            return false;
        }
        configure(context.compilationPolicy());
        CodeGenerator codegen(services);
        return codegen.tryGenerate(*parsed).has_value();
    };

    ASSERT_FALSE(suite, generateWith("return 1", [](CompilationPolicy& policy) {
                     policy.maxInstructions = 0;
                 }),
                 "instruction budget rejects before Proto code growth");
    ASSERT_FALSE(suite, generateWith("return 1", [](CompilationPolicy& policy) {
                     policy.maxConstants = 0;
                 }),
                 "constant budget rejects before Proto constant growth");
    ASSERT_FALSE(suite, generateWith("return 'x'", [](CompilationPolicy& policy) {
                     policy.maxStringBytes = 0;
                 }),
                 "string budget rejects before codegen string interning");
    ASSERT_FALSE(suite, generateWith("return function() return 1 end", [](CompilationPolicy& policy) {
                     policy.maxFunctions = 1;
                 }),
                 "function budget is shared by root and child Protos");

    {
        EngineContext context{testMemoryResource()};
        RuntimeServices services = context.services();
        ExecutionPolicy::Limits limits;
        limits.nativeWorkBudget = 1;
        context.executionPolicy().configure(limits);
        bool parserStopped = false;
        try {
            Parser parser{"return 1", services};
            parserStopped = !parser.parse().has_value();
        } catch (const CompilationLimitError& error) {
            parserStopped = std::string(error.what()) == "compilation interrupted by execution policy";
        }
        ASSERT_TRUE(suite, parserStopped, "parser source work consumes the shared native-work budget");
    }

    {
        EngineContext context{testMemoryResource()};
        RuntimeServices services = context.services();
        Parser parser{"return 1", services};
        auto parsed = parser.parse();
        ASSERT_TRUE(suite, parsed.has_value(), "native-work codegen fixture parses before arming its budget");
        if (parsed) {
            ExecutionPolicy::Limits limits;
            limits.nativeWorkBudget = 0;
            context.executionPolicy().configure(limits);
            CodeGenerator codegen(services);
            ASSERT_FALSE(suite, codegen.tryGenerate(*parsed).has_value(),
                         "code generation consumes the shared native-work budget");
        }
    }
}

void testReusePreservesCommittedProtoAcrossFailures(TestSuite& suite) {
    auto resource = std::make_shared<FailingCodegenResource>();
    EngineContext context(resource);
    RuntimeServices services = context.services();
    Parser parser("return 42", services);
    auto chunk = parser.parse();
    ASSERT_TRUE(suite, chunk.has_value(), "reuse fixture parses before allocation failures are armed");
    if (!chunk) {
        return;
    }

    CodeGenerator codegen(services);
    Proto* first = codegen.generate(*chunk, "reuse.lua");
    GcRoot preserveFirst(services.gc, first);
    const usize originalObjects = services.gc.getObjectCount();
    const usize originalRoots = services.gc.getRootCount();
    const auto checkPublishedProto = [&]() {
        ASSERT_TRUE(suite, services.gc.isRoot(first), "previously committed proto retains its caller-owned root");
        ASSERT_EQ(suite, originalObjects, services.gc.getObjectCount(), "failed compilation rolls back only its proto");
        ASSERT_EQ(suite, originalRoots, services.gc.getRootCount(), "failed compilation does not alter caller roots");
        if (services.gc.isRoot(first)) {
            ASSERT_TRUE(suite, first->getInstructionCount() > 0, "published bytecode remains readable");
            ASSERT_EQ(suite, Value(42.0), first->getConstant(0), "published constants remain unchanged");
        }
    };

    context.compilationPolicy().maxFunctions = 0;
    ASSERT_FALSE(suite, codegen.tryGenerate(*chunk, "reuse.lua").has_value(),
                 "a reused generator reports a failure before allocating a new proto");
    checkPublishedProto();
    context.compilationPolicy().maxFunctions = CompilationPolicy{}.maxFunctions;

    context.compilationPolicy().maxInstructions = 0;
    ASSERT_FALSE(suite, codegen.tryGenerate(*chunk, "reuse.lua").has_value(),
                 "a reused generator rolls back a failure after allocating its new proto");
    checkPublishedProto();
    context.compilationPolicy().maxInstructions = CompilationPolicy{}.maxInstructions;

    // 分别注入预算对象分配与 Proto 分配的失败；bad_alloc 不映射为 CodegenError。
    for (usize allocation : {usize{1}, usize{2}}) {
        resource->failAfter(allocation);
        bool threwAllocationFailure = false;
        try {
            (void)codegen.tryGenerate(*chunk, "reuse.lua");
        } catch (const std::bad_alloc&) {
            threwAllocationFailure = true;
        }
        resource->disableFailure();
        ASSERT_TRUE(suite, threwAllocationFailure, "allocation failures still cross the compilation boundary");
        checkPublishedProto();
    }

    auto recovered = codegen.tryGenerate(*chunk, "reuse.lua");
    ASSERT_TRUE(suite, recovered.has_value(), "the same generator remains usable after policy and allocation failures");
    ASSERT_TRUE(suite, recovered && *recovered != first, "a later successful compilation publishes an independent proto");
    ASSERT_TRUE(suite, services.gc.isRoot(first), "later success preserves the first published proto");
}

}  // 命名空间

void registerCodegenStateTests() {
    auto& registry = TestRegistry::getInstance();

    registry.registerTest(kSuiteName, "Reset For Proto Clears Transient State", testResetForProtoClearsTransientState);
    registry.registerTest(kSuiteName, "tryGenerate returns expected type", testTryGenerateReturnsExpectedType);
    registry.registerTest(kSuiteName, "tryGenerate returns proto on success", testTryGenerateReturnsProtoOnSuccess);
    registry.registerTest(kSuiteName, "tryGenerate returns CodegenError on failure",
                          testTryGenerateReturnsCodegenErrorOnFailure);
    registry.registerTest(kSuiteName, "generate keeps throwing for compatibility",
                          testGenerateKeepsThrowingForCompatibility);
    registry.registerTest(kSuiteName, "compilation policy codegen limits",
                          testCompilationPolicyBoundsCodeGeneration);
    registry.registerTest(kSuiteName, "Reuse Preserves Committed Proto Across Failures",
                          testReusePreservesCommittedProtoAcrossFailures);
}
