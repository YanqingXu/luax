-- 测试 collectgarbage() 函数
print("=== Testing collectgarbage() ===")

-- 测试 1：默认操作（collect）
print("\nTest 1: Default operation (collect)")
print("Calling collectgarbage()...")
print("Result:", collectgarbage())

-- 测试 2：显式 collect 操作
print("\nTest 2: Explicit collect operation")
print("Calling collectgarbage('collect')...")
print("Result:", collectgarbage("collect"))

-- 测试 3：count 操作（获取内存用量）
print("\nTest 3: Count operation (memory usage)")
print("Calling collectgarbage('count')...")
print("Memory usage (KB):", collectgarbage("count"))

-- 测试 4：stop 操作
print("\nTest 4: Stop operation")
print("Calling collectgarbage('stop')...")
print("Result:", collectgarbage("stop"))

-- 测试 5：restart 操作
print("\nTest 5: Restart operation")
print("Calling collectgarbage('restart')...")
print("Result:", collectgarbage("restart"))

-- 测试 6：step 操作
print("\nTest 6: Step operation")
print("Calling collectgarbage('step')...")
print("Result:", collectgarbage("step"))

-- 测试 7：setpause 操作
print("\nTest 7: Setpause operation")
print("Calling collectgarbage('setpause', 200)...")
print("Result:", collectgarbage("setpause", 200))

-- 测试 8：setstepmul 操作
print("\nTest 8: Setstepmul operation")
print("Calling collectgarbage('setstepmul', 200)...")
print("Result:", collectgarbage("setstepmul", 200))

-- 测试 9：创建一些对象并检查内存
print("\nTest 9: Memory usage before and after creating objects")
print("Memory before:", collectgarbage("count"), "KB")

-- 创建一些对象
local data = {}
data[1] = "test"
data[2] = "test"
data[3] = "test"

print("Memory after:", collectgarbage("count"), "KB")

-- 回收垃圾
collectgarbage("collect")
print("Memory after GC:", collectgarbage("count"), "KB")

print("\n=== All collectgarbage() tests passed! ===")

