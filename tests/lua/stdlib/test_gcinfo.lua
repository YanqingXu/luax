-- 测试 gcinfo() 函数
print("=== Testing gcinfo() ===")

-- 测试 1：基本功能
print("Test 1: Basic functionality")
print("Memory usage (KB):", gcinfo())

-- 测试 2：多次调用
print("Test 2: Multiple calls")
print("Call 1:", gcinfo(), "KB")
print("Call 2:", gcinfo(), "KB")
print("Call 3:", gcinfo(), "KB")

print("=== All gcinfo() tests passed! ===")

