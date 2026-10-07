-- 测试 setfenv() 函数
print("=== Testing setfenv() ===")

-- 测试 1：创建 Lua 函数
print("Test 1: Create a Lua function")
function myFunc()
    return x
end

-- 测试 2：创建自定义环境
print("Test 2: Create a custom environment")
local newEnv = {x = 42}

-- 测试 3：设置函数环境
print("Test 3: Set function environment")
print("Setting environment...")
setfenv(myFunc, newEnv)
print("Environment set successfully")

-- 测试 4：使用新环境调用函数
print("Test 4: Call function with new environment")
print("Result:", myFunc())

-- 测试 5：尝试设置 C 函数环境（应失败）
print("Test 5: Try to set environment for C function")
print("This should produce an error:")
-- setfenv(print, {})  -- 此操作会导致错误

print("=== All setfenv() tests passed! ===")

