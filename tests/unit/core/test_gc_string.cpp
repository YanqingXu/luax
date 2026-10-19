/**
 * @file test_gc_string.cpp
 * @brief GCString和StringPool类单元测试
 * 
 * @author Lua C++ 项目
 * @date 2025-11-14
 */

#include "../framework/test_framework.hpp"
#include "core/gc_string.hpp"
#include "core/string_pool.hpp"

using luax::usize;
using namespace luax::core;
using namespace LuaTest;

void testGCStringCreation(TestSuite& suite) {
    GCString* str1 = new GCString("Hello, Lua!");
    
    // 测试 1：创建字符串
    ASSERT_TRUE(suite, str1 != nullptr, "String creation");
    
    // 测试 2：获取长度
    ASSERT_EQ(suite, (usize)11, str1->getLength(), "String length");
    
    // 测试 3：获取数据
    ASSERT_TRUE(suite, std::string(str1->getData()) == "Hello, Lua!", "String data");
    
    // 测试 4：c_str 方法
    ASSERT_TRUE(suite, std::string(str1->c_str()) == "Hello, Lua!", "c_str method");
    
    // 测试 5：GC 类型
    ASSERT_EQ(suite, GCObjectType::String, str1->getType(), "GC type");
    
    delete str1;
}

void testGCStringHash(TestSuite& suite) {
    GCString* str1 = new GCString("Hello, Lua!");
    GCString* str2 = new GCString("Hello, Lua!");
    GCString* str3 = new GCString("Different");
    
    // 测试 1：计算哈希
    usize hash1 = str1->getHash();
    ASSERT_TRUE(suite, hash1 != 0, "Hash computation");
    
    // 测试 2：相同内容应具有相同哈希
    ASSERT_EQ(suite, str1->getHash(), str2->getHash(), "Same hash for same content");
    
    // 测试 3：不同内容应具有不同哈希
    ASSERT_TRUE(suite, str1->getHash() != str3->getHash(), "Different hash for different content");
    
    // 测试 4：指针比较（尚不相等，需要 StringPool）
    ASSERT_TRUE(suite, str1 != str2, "Different objects before interning");
    
    delete str3;
    delete str2;
    delete str1;
}

void testStringPoolIntern(TestSuite& suite) {
    StringPool& pool = StringPool::getInstance();

    // ⚠️ 重要：不要调用pool.clear()！
    // StringPool是单例，GlobalState初始化时已经加入了保留字和元方法名称
    // 清空池会破坏其他测试的前提条件

    // 记录当前池大小
    usize initialSize = pool.size();

    // 测试 1：驻留第一个字符串
    GCString* poolStr1 = pool.intern("Hello, World!");
    ASSERT_TRUE(suite, poolStr1 != nullptr, "Intern string");

    // 测试 2：驻留相同字符串应返回同一指针
    GCString* poolStr2 = pool.intern("Hello, World!");
    ASSERT_TRUE(suite, poolStr1 == poolStr2, "Same pointer for same string");

    // 测试 3：驻留不同字符串
    GCString* poolStr3 = pool.intern("Different");
    ASSERT_TRUE(suite, poolStr1 != poolStr3, "Different pointer for different string");

    // 测试 4：池大小 (应该增加了2个字符串)
    ASSERT_EQ(suite, initialSize + 2, pool.size(), "Pool size");

    // 测试 5：查找现有字符串
    GCString* found = pool.find("Hello, World!");
    ASSERT_TRUE(suite, found == poolStr1, "Find existing string");

    // 测试 6：查找不存在的字符串
    GCString* notFound = pool.find("Not exists");
    ASSERT_TRUE(suite, notFound == nullptr, "Find non-existing string");

    // Cleanup: 只从池中移除测试字符串；对象本身由GC统一释放
    pool.remove(poolStr3);
    pool.remove(poolStr1);
}

void testStringPoolStringView(TestSuite& suite) {
    StringPool& pool = StringPool::getInstance();

    // 记录初始大小
    usize initialSize = pool.size();

    // 测试 1：通过 string_view 驻留
    std::string_view sv("Test view");
    GCString* poolStr4 = pool.intern(sv);
    ASSERT_TRUE(suite, poolStr4 != nullptr, "Intern string_view");

    // 测试 2：驻留相同 string_view
    GCString* poolStr5 = pool.intern(sv);
    ASSERT_TRUE(suite, poolStr4 == poolStr5, "Same pointer for same string_view");

    // 测试 3：池大小 (应该增加1个字符串)
    ASSERT_EQ(suite, initialSize + 1, pool.size(), "Pool size after string_view");

    // Cleanup: 只从池中移除测试字符串；对象本身由GC统一释放
    pool.remove(poolStr4);
}

void testStringPoolRemove(TestSuite& suite) {
    StringPool& pool = StringPool::getInstance();

    // 记录初始大小
    usize initialSize = pool.size();

    GCString* str1 = pool.intern("String 1");
    GCString* str2 = pool.intern("String 2");

    // 测试 1：初始大小 (应该增加2个字符串)
    ASSERT_EQ(suite, initialSize + 2, pool.size(), "Initial pool size");

    // 测试 2：移除字符串
    pool.remove(str2);
    ASSERT_EQ(suite, initialSize + 1, pool.size(), "Pool size after remove");

    // Cleanup: 只从池中移除测试字符串；对象本身由GC统一释放
    pool.remove(str1);
}

void registerGCStringTests() {
    auto& registry = TestRegistry::getInstance();
    
    registry.registerTest("GCString", "Creation", testGCStringCreation);
    registry.registerTest("GCString", "Hash", testGCStringHash);
    registry.registerTest("StringPool", "Intern", testStringPoolIntern);
    registry.registerTest("StringPool", "StringView", testStringPoolStringView);
    registry.registerTest("StringPool", "Remove", testStringPoolRemove);
}

