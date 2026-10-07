-- 最小 I/O 测试：单个返回值
print("=== Test 1: Call io.open ===")
local f = io.open("test.txt", "w")
print("Type of f:", type(f))
if f then
    print("SUCCESS: io.open returned a file handle")
    f:close()
else
    print("FAILED: io.open returned nil")
end

