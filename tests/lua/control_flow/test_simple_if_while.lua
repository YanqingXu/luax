-- 最小测试：包含 if 语句的 while 循环，不使用 break
local i = 0
while i < 2 do
    i = i + 1
    if i == 1 then
        print("one")
    end
    print("loop")
end
print("done")

