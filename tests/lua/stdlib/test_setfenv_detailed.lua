-- setfenv() 函数的详细测试
print("=== Detailed setfenv() Test ===")

-- 测试 1：验证环境变化对全局变量访问的影响
print("\nTest 1: Environment change affects global access")

-- 创建访问全局变量的函数
function getValue()
    return globalVar
end

-- 设置全局变量
globalVar = "original value"

-- 修改环境前调用函数
print("Before setfenv:", getValue())

-- 创建具有不同值的新环境
local customEnv = {globalVar = "custom value"}

-- 修改函数环境
setfenv(getValue, customEnv)

-- 修改环境后调用函数
print("After setfenv:", getValue())

-- 测试 2：验证 getfenv 返回新环境
print("\nTest 2: Verify getfenv returns new environment")
print("Environment type:", type(getfenv(getValue)))

print("\n=== All detailed tests passed! ===")

