-- 对比官方 Lua 与 lua/ 全局变量的测试脚本

print("=== Global Variables Test ===")

-- 测试 _VERSION
print("_VERSION:")
print(_VERSION)
print(type(_VERSION))

-- 测试 _PROMPT（非 REPL 模式下应为 nil）
print("_PROMPT:")
print(_PROMPT)
print(type(_PROMPT))

-- 测试退出
print("exit:")
print(exit)
print(type(exit))

print("=== End Test ===")

