-- collectgarbage() 函数的简单测试
print("=== Testing collectgarbage() ===")

-- 测试 1：count 操作
print("Test 1: Count operation")
print("Memory usage (KB):", collectgarbage("count"))

-- 测试 2：collect 操作
print("Test 2: Collect operation")
print("Result:", collectgarbage("collect"))

print("=== Tests complete ===")

