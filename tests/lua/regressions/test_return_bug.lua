-- 隔离返回值缺陷
-- 仅调用 io.open 并赋给变量
local f = io.open("test.txt", "w")

