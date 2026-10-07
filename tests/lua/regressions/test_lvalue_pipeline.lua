-- PR-3 左值处理流程回归测试
-- 覆盖：局部变量、全局变量、上值、t[k]、obj.x、多目标赋值和多返回值

print("=== LValue Pipeline Regression ===")

-- 1. 基本局部变量赋值
local x = 0
x = 42
assert(x == 42, "local assignment")

-- 2. 全局变量赋值
g_val = 99
assert(g_val == 99, "global assignment")

-- 3. 上值写回
local uv = 0
local function set_uv(v) uv = v end
set_uv(77)
assert(uv == 77, "upvalue write-back")

-- 4. 表索引赋值（字符串键）
local t = {}
local key = "abc"
t[key] = 55
assert(t.abc == 55, "string key index")

-- 5. 表索引赋值（数值键）
t[1] = 100
assert(t[1] == 100, "numeric key index")

-- 6. 成员赋值
local obj = {}
obj.x = 10
obj.y = 20
assert(obj.x == 10, "member x")
assert(obj.y == 20, "member y")

-- 7. 嵌套表写入
local a = { b = { c = {} } }
a.b.c.d = 42
assert(a.b.c.d == 42, "nested member deep write")

local dk = "dynamic"
a.b[dk] = 88
assert(a.b.dynamic == 88, "nested indexed write")

-- 8. 自增：obj.x = obj.x + 1
obj.x = obj.x + 1
assert(obj.x == 11, "self increment")

-- 9. 混合多目标赋值
g_val = 0
local holder = {}
local loc
loc, g_val, holder.answer = 10, 20, 30
assert(loc == 10, "mixed local")
assert(g_val == 20, "mixed global")
assert(holder.answer == 30, "mixed member")

-- 10. 将多返回值写入混合目标
local function triple() return 7, 8, 9 end

g_slot = 0
holder.answer = 0
local local_slot
local_slot, g_slot, holder.answer = triple()
assert(local_slot == 7, "multiret local")
assert(g_slot == 8, "multiret global")
assert(holder.answer == 9, "multiret member")

-- 11. t[k], x = f()
local function pair() return "alpha", "beta" end
local tbl = {}
tbl.x, g_y = pair()
assert(tbl.x == "alpha", "t[k] gets first return")
assert(g_y == "beta", "global gets second return")

-- 12. 多余变量获得 nil
g1, g2, g3 = 10
assert(g1 == 10, "first global")
assert(g2 == nil, "second global nil")
assert(g3 == nil, "third global nil")

-- 13. 多个表索引目标
local mt = {}
mt[1], mt[2], mt[3] = 10, 20, 30
assert(mt[1] == 10, "mt[1]")
assert(mt[2] == 20, "mt[2]")
assert(mt[3] == 30, "mt[3]")

print("LValue pipeline regression passed")
