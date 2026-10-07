-- arg 表功能测试脚本
-- 此脚本验证 arg 表是否按照 Lua 5.1.5 规范
-- 正确填充命令行参数

print("=== Lua arg Table Test ===")
print()

-- 测试 1：检查 arg 表是否存在
print("Test 1: arg table existence")
if arg then
    print("  [PASS] arg table exists")
else
    print("  [FAIL] arg table does not exist")
    return
end
print()

-- 测试 2：检查 arg[0]（脚本名称）
print("Test 2: arg[0] (script name)")
print("  arg[0] =", arg[0])
print()

-- 测试 3：检查 arg[1]、arg[2]、arg[3]（命令行参数）
print("Test 3: Command-line arguments")
print("  arg[1] =", arg[1])
print("  arg[2] =", arg[2])
print("  arg[3] =", arg[3])
print()

-- 测试 4：遍历全部参数
print("Test 4: Iterate all arguments")
local count = 0
for i = 0, 10 do
    if arg[i] ~= nil then
        print(string.format("  arg[%d] = %s", i, tostring(arg[i])))
        count = count + 1
    else
        break
    end
end
print("  Total arguments:", count)
print()

-- 测试 5：检查表长度
print("Test 5: Table length")
local len = 0
for k, v in pairs(arg) do
    if type(k) == "number" and k >= 0 then
        len = len + 1
    end
end
print("  Calculated length:", len)
print()

print("=== Test Complete ===")

