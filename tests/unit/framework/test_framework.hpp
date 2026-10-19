/**
 * @file test_framework.hpp
 * @brief Lua 项目测试框架适配层
 *
 * 基于独立的 test_framework 库，添加 Lua 项目特定的测试工具。
 * 通过命名空间别名保持与原有代码的兼容性。
 *
 * @author Lua C++ 项目
 * @date 2025-11-14
 */

#ifndef LUA_TEST_FRAMEWORK_HPP
#define LUA_TEST_FRAMEWORK_HPP

// 引入独立的通用测试框架
#include "test_framework/test_framework.hpp"

#include "core/value.hpp"
#include "gc/garbage_collector.hpp"
#include <utility>
#include <vector>

namespace luax::core {
class LuaState;
}

// ============================================================================
// 兼容性适配：将 TestFramework 命名空间映射到 LuaTest
// 确保现有测试代码无需修改即可编译
// ============================================================================
namespace LuaTest {

// 类型别名 - 保持与原有代码的兼容性
using TestResult = TestFramework::TestResult;
using TestSuite = TestFramework::TestSuite;
using TestRegistry = TestFramework::TestRegistry;

// ============================================================================
// Lua 项目特有的测试工具
// ============================================================================

using StdLibOpenFunction = void (*)(luax::core::LuaState*);

class ScopedGCRoots {
public:
    explicit ScopedGCRoots(luax::core::LuaState* state);
    ~ScopedGCRoots();

    ScopedGCRoots(const ScopedGCRoots&) = delete;
    ScopedGCRoots& operator=(const ScopedGCRoots&) = delete;
    ScopedGCRoots(ScopedGCRoots&&) = delete;
    ScopedGCRoots& operator=(ScopedGCRoots&&) = delete;

    template <typename T, typename... Args> T* create(Args&&... args) {
        T* object = gc_.createRoot<T>(std::forward<Args>(args)...);
        try {
            roots_.push_back(object);
        } catch (...) {
            gc_.removeRoot(object);
            gc_.destroyManagedObject(object);
            throw;
        }
        return object;
    }

    // 只为本作用域收集器拥有且尚未设为根的对象获取根。
    // 对象若已是根，则仍由现有所有者
    // 负责维持该根的生命周期。
    void protect(luax::core::GCObject* object);

private:
    luax::core::GarbageCollector& gc_;
    std::vector<luax::core::GCObject*> roots_;
};

class LuaStdLibTestContext {
public:
    explicit LuaStdLibTestContext(StdLibOpenFunction openFunc = nullptr);
    ~LuaStdLibTestContext();

    LuaStdLibTestContext(const LuaStdLibTestContext&) = delete;
    LuaStdLibTestContext& operator=(const LuaStdLibTestContext&) = delete;
    LuaStdLibTestContext(LuaStdLibTestContext&&) = delete;
    LuaStdLibTestContext& operator=(LuaStdLibTestContext&&) = delete;

    luax::core::LuaState* getState() const {
        return state_;
    }

    void clearStack() const;

    luax::core::Value getGlobal(const char* name) const;

    bool ensureGlobalFunction(const char* name, TestSuite& suite, const std::string& message) const;

    int invoke(const char* name, const std::function<void(luax::core::LuaState*)>& pushArgs) const;

private:
    luax::core::LuaState* state_;
};

void registerTestFrameworkContractTests();

// 兼容性断言宏 - 委托到通用框架的宏
#define ASSERT_TRUE(suite, condition, testName)                                                                        \
    do {                                                                                                               \
        bool bool_result = (condition);                                                                                \
        suite.addResult(LuaTest::TestResult(testName, bool_result, bool_result ? "" : "Expected true"));               \
    } while (0)

#define ASSERT_FALSE(suite, condition, testName)                                                                       \
    do {                                                                                                               \
        bool bool_result = !(condition);                                                                               \
        suite.addResult(LuaTest::TestResult(testName, bool_result, bool_result ? "" : "Expected false"));              \
    } while (0)

#define ASSERT_EQ(suite, expected, actual, testName)                                                                   \
    do {                                                                                                               \
        bool bool_result = ((expected) == (actual));                                                                   \
        suite.addResult(LuaTest::TestResult(testName, bool_result, bool_result ? "" : "Values not equal"));            \
    } while (0)

inline void SKIP_EXPECTED(TestSuite& suite, const std::string& testName, const std::string& reason) {
    suite.addResult(TestResult::expectedSkip(testName, reason));
}

inline void SKIP_UNEXPECTED(TestSuite& suite, const std::string& testName, const std::string& reason) {
    suite.addResult(TestResult::unexpectedSkip(testName, reason));
}

} // 命名空间 LuaTest

#endif // LUA_TEST_FRAMEWORK_HPP
