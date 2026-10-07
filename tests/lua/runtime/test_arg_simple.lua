-- 简单 arg 表测试（不使用 break 语句）
-- 测试 1：检查 arg 表是否存在
print("=== Test 1: arg table exists ===")
if arg then
    print("PASS: arg table exists")
else
    print("FAIL: arg table does not exist")
end

-- 测试 2：检查 arg[-1]（解释器名称）
print("")
print("=== Test 2: arg[-1] (interpreter name) ===")
print("arg[-1] =", arg[-1])

-- 测试 3：检查 arg[0]（脚本名称）
print("")
print("=== Test 3: arg[0] (script name) ===")
print("arg[0] =", arg[0])

-- 测试 4：检查 arg[1]、arg[2]、arg[3]（命令行参数）
print("")
print("=== Test 4: Command-line arguments ===")
print("arg[1] =", arg[1])
print("arg[2] =", arg[2])
print("arg[3] =", arg[3])

-- 测试 5：打印全部 arg 条目
print("")
print("=== Test 5: All arg entries ===")
print("arg[-1] =", arg[-1])
print("arg[0] =", arg[0])
print("arg[1] =", arg[1])
print("arg[2] =", arg[2])
print("arg[3] =", arg[3])

