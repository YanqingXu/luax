-- 简单 I/O 库测试
print("=== Simple I/O Test ===")

-- 测试 1：io.open 与 file:write
print("Test 1: io.open and file:write")
local f = io.open("test.txt", "w")
print("File handle type:", type(f))

if f then
    print("File opened")
    f:write("Hello")
    f:close()
    print("File closed")
end

print("=== Test complete ===")

