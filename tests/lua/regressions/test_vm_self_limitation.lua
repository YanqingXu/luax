-- 演示 VM SELF 指令限制的测试
-- 此测试展示 userdata 方法调用失败的情况

print("=== VM SELF Instruction Limitation Test ===")
print()

-- 测试 1：打开文件
print("Test 1: Opening file...")
local f = io.open("test.txt", "w")
if f then
    print("File opened successfully")
    print("Type of f:", type(f))
else
    print("ERROR: Failed to open file")
end
print()

print("=== Test Complete ===")

