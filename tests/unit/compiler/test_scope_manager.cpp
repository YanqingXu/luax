/**
 * @file test_scope_manager.cpp
 * @brief Tests for the CodeGenerator scope management boundary.
 */

#include "../framework/test_framework.hpp"
#include "../framework/runtime_fixture.hpp"
#include "compiler/codegen/jump_patcher.hpp"
#include "compiler/codegen/scope_manager.hpp"
#include "compiler/codegen/codegen_state.hpp"
#include "core/function.hpp"
#include "runtime/runtime_services.hpp"

using namespace Lua;
using namespace LuaTest;

namespace {

constexpr const char* kSuiteName = "Scope Manager";

struct ScopeFixture {
    RuntimeServices services = compilerTestServices();
    CodegenState state{services};
    Proto proto{&services.runtimeAllocator};
    JumpPatcher jumps{state};
    ScopeManager scopes{state, jumps};

    ScopeFixture() {
        state.resetForProto(proto, true, "scope_manager_test");
    }
};

}  // namespace

void testLocalDeclarationKeepsActivationSeparate(TestSuite& suite) {
    ScopeFixture fixture;

    fixture.scopes.addLocalVar("first");
    fixture.scopes.addLocalVar("second");
    ASSERT_EQ(suite, 0, fixture.scopes.activeLocalCount(), "declaring names does not activate the register window");
    ASSERT_EQ(suite, 2, fixture.state.registers.current(), "declared names reserve their registers");
    ASSERT_EQ(suite, 0, fixture.scopes.findLocalVar("first"),
              "declared names are visible before activation, as required by local functions");

    fixture.scopes.adjustLocalVars(2);
    ASSERT_EQ(suite, 2, fixture.scopes.activeLocalCount(), "activation publishes the local register window");
    ASSERT_EQ(suite, 2, fixture.state.registers.current(), "activation synchronizes the register cursor");
}

void testNestedBlocksRestoreOwnershipChain(TestSuite& suite) {
    ScopeFixture fixture;

    fixture.scopes.enterBlock(true);
    BlockInfo* outer = fixture.scopes.currentBlock();
    fixture.scopes.enterBlock(false);
    ASSERT_TRUE(suite, fixture.scopes.currentBlock()->previousBlock() == outer,
                "nested block derives its parent from the ownership chain");
    ASSERT_TRUE(suite, fixture.scopes.findBreakableBlock() == outer, "break lookup traverses the outer block");
    fixture.scopes.leaveBlock();
    ASSERT_TRUE(suite, fixture.scopes.currentBlock() == outer, "leaving inner block restores the same outer block");
    fixture.scopes.leaveBlock();
    ASSERT_TRUE(suite, fixture.scopes.currentBlock() == nullptr, "leaving outer block drains the ownership chain");
}

void testLocalLifecycleClosesScopeAndResetsRegisters(TestSuite& suite) {
    ScopeFixture fixture;

    i32 reg = fixture.scopes.addLocalVar("captured");
    fixture.scopes.adjustLocalVars(1);
    fixture.scopes.markLocalCaptured(reg);
    fixture.scopes.removeLocalVars(0);

    ASSERT_EQ(suite, 0, reg, "first local should use register zero");
    ASSERT_EQ(suite, -1, fixture.scopes.findLocalVar("captured"), "removed local should no longer resolve");
    ASSERT_EQ(suite, 0, fixture.scopes.activeLocalCount(), "active locals should reset");
    ASSERT_EQ(suite, 0, fixture.state.registers.current(), "register cursor should reset to active locals");
    ASSERT_EQ(suite, 1, fixture.state.bytecode.instructionCount(), "scope close should emit CLOSE");

    Instruction closeInst = fixture.state.bytecode.instruction(0);
    ASSERT_EQ(suite, static_cast<int>(OpCode::CLOSE), static_cast<int>(GET_OPCODE(closeInst)),
              "removeLocalVars should emit CLOSE before closing locals");
    ASSERT_EQ(suite, 0, GETARG_A(closeInst), "CLOSE should target the removed scope level");
    ASSERT_EQ(suite, 1, fixture.scopes.localVars().front().endpc, "closed local endpc should follow CLOSE");
}

void testReturnSuppressesRedundantClose(TestSuite& suite) {
    ScopeFixture fixture;

    fixture.scopes.addLocalVar("value");
    fixture.scopes.adjustLocalVars(1);
    fixture.state.bytecode.emitABC(12, OpCode::RETURN, 0, 1, 0);
    fixture.scopes.removeLocalVars(0);

    ASSERT_EQ(suite, 1, fixture.state.bytecode.instructionCount(), "RETURN should suppress redundant CLOSE");
    ASSERT_EQ(suite, static_cast<int>(OpCode::RETURN),
              static_cast<int>(GET_OPCODE(fixture.state.bytecode.instruction(0))),
              "existing RETURN should remain the final instruction");
    ASSERT_EQ(suite, 0, fixture.scopes.activeLocalCount(), "locals should still be removed after RETURN");
}

void testBreakableBlockPatchesBreakListOnLeave(TestSuite& suite) {
    ScopeFixture fixture;

    fixture.scopes.enterBlock(true);
    BlockInfo* block = fixture.scopes.findBreakableBlock();
    ASSERT_TRUE(suite, block != nullptr, "breakable block should be discoverable");
    if (block == nullptr) {
        return;
    }

    i32 breakJump = fixture.jumps.emitJump();
    fixture.scopes.appendBreakJump(*block, breakJump);
    fixture.scopes.leaveBlock();

    ASSERT_TRUE(suite, fixture.scopes.currentBlock() == nullptr, "leaving block should restore previous block");
    ASSERT_EQ(suite, NO_JUMP, fixture.state.blockManager.pendingJumps(), "break jump should not leak into pending jpc");
    ASSERT_EQ(suite, 1, fixture.jumps.getJump(breakJump), "break jump should target current pc after leave");
}

void testUpvalueContextDeduplicatesCaptures(TestSuite& suite) {
    ScopeFixture fixture;

    i32 first = fixture.scopes.addUpvalue("outer", true, 2);
    i32 second = fixture.scopes.addUpvalue("outer", false, 7);

    ASSERT_EQ(suite, 0, first, "first upvalue should use index zero");
    ASSERT_EQ(suite, first, second, "same upvalue name should deduplicate");
    ASSERT_EQ(suite, first, fixture.scopes.findUpvalue("outer"), "findUpvalue should return existing index");
    ASSERT_EQ(suite, -1, fixture.scopes.findUpvalue("missing"), "missing upvalue should return -1");
    ASSERT_EQ(suite, 1, static_cast<int>(fixture.scopes.upvalues().size()), "only one capture should be stored");
}

void testClosedBindingsRetainOnlyDebugHistory(TestSuite& suite) {
    ScopeFixture fixture;
    fixture.scopes.addLocalVar("value");
    fixture.scopes.adjustLocalVars(1);
    for (i32 i = 0; i < 2000; ++i) {
        const i32 inner = fixture.scopes.addLocalVar("value");
        fixture.scopes.adjustLocalVars(1);
        ASSERT_EQ(suite, 1, inner, "each ended scope releases its register for reuse");
        ASSERT_EQ(suite, inner, fixture.scopes.findLocalVar("value"), "inner declaration shadows the outer one");
        fixture.scopes.markLocalCaptured(inner);
        fixture.scopes.removeLocalVars(1);
        ASSERT_EQ(suite, 0, fixture.scopes.findLocalVar("value"), "closing the inner scope restores outer lookup");
        ASSERT_TRUE(suite, !fixture.state.localScope.hasCapturedLocalsFrom(1),
                    "historical captured locals do not participate in the active scope");
    }
    ASSERT_EQ(suite, 2001, static_cast<int>(fixture.scopes.localVars().size()),
              "all closed declarations remain available to debug metadata");
    ASSERT_EQ(suite, -1, fixture.scopes.localVars().front().endpc, "outer declaration remains open");
    ASSERT_TRUE(suite, fixture.scopes.localVars().back().endpc >= 0 && fixture.scopes.localVars().back().captured,
                "closed debug history preserves end position and captured flag");
    fixture.state.localScope.clear();
    ASSERT_EQ(suite, -1, fixture.scopes.findLocalVar("value"), "clear also removes the live binding index");
}

void registerScopeManagerTests() {
    auto& registry = TestRegistry::getInstance();

    registry.registerTest(kSuiteName, "Local Declaration Keeps Activation Separate",
                          testLocalDeclarationKeepsActivationSeparate);
    registry.registerTest(kSuiteName, "Nested Blocks Restore Ownership Chain", testNestedBlocksRestoreOwnershipChain);
    registry.registerTest(kSuiteName, "Local Lifecycle Closes Scope And Resets Registers",
                          testLocalLifecycleClosesScopeAndResetsRegisters);
    registry.registerTest(kSuiteName, "Return Suppresses Redundant Close", testReturnSuppressesRedundantClose);
    registry.registerTest(kSuiteName, "Breakable Block Patches Break List On Leave",
                          testBreakableBlockPatchesBreakListOnLeave);
    registry.registerTest(kSuiteName, "Upvalue Context Deduplicates Captures",
                          testUpvalueContextDeduplicatesCaptures);
    registry.registerTest(kSuiteName, "Closed Bindings Retain Only Debug History",
                          testClosedBindingsRetainOnlyDebugHistory);
}
