-- 测试简单表方法调用
local t = {}
function t.foo(a, b)
    return a, b
end

local x, y = t.foo("hello", "world")
print(x, y)

