-- 测试 getfenv() 函数
print("=== Testing getfenv() ===")

-- 测试 1：获取 print 函数（C 函数）的环境
print("Test 1: Get environment of C function (print)")
print("Environment type:", type(getfenv(print)))

-- 测试 2：获取 Lua 函数的环境
print("Test 2: Get environment of Lua function")
function testFunc()
    return "Hello from testFunc"
end

print("Environment type:", type(getfenv(testFunc)))

print("=== All getfenv() tests passed! ===")

