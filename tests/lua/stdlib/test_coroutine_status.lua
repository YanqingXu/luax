-- 测试协程状态及当前运行协程
print("=== Testing coroutine status/running ===")

-- 测试 1：状态生命周期
print("\nTest 1: status lifecycle")
local co = coroutine.create(function()
    coroutine.yield()
end)
print("  before resume:", coroutine.status(co))   -- 已挂起
coroutine.resume(co)
print("  after yield:", coroutine.status(co))      -- 已挂起
coroutine.resume(co)
print("  after return:", coroutine.status(co))     -- 已结束

-- 测试 2：协程内部的状态（运行中）
print("\nTest 2: status inside coroutine")
local inner_status = nil
local co2 = coroutine.create(function()
    inner_status = coroutine.status(coroutine.running())
    coroutine.yield()
end)
coroutine.resume(co2)
print("  status from inside:", inner_status)  -- 运行中

-- 测试 3：主线程中的 coroutine.running()
print("\nTest 3: running in main thread")
local main_running = coroutine.running()
print("  main thread running:", main_running)  -- nil

-- 测试 4：协程内部的 coroutine.running()
print("\nTest 4: running inside coroutine")
local captured_thread = nil
local co3 = coroutine.create(function()
    captured_thread = coroutine.running()
end)
coroutine.resume(co3)
print("  captured thread is not nil:", captured_thread ~= nil)

-- 测试 5：出错后的状态
print("\nTest 5: status after error")
local co4 = coroutine.create(function()
    error("test error")
end)
local ok, err = coroutine.resume(co4)
print("  resume ok:", ok)
print("  status:", coroutine.status(co4))  -- 已结束

-- 测试 6：多个协程的独立状态
print("\nTest 6: multiple independent coroutines")
local co_a = coroutine.create(function()
    coroutine.yield(1)
    coroutine.yield(2)
end)
local co_b = coroutine.create(function()
    coroutine.yield(10)
    coroutine.yield(20)
end)

local _, va1 = coroutine.resume(co_a)
local _, vb1 = coroutine.resume(co_b)
print("  co_a yield 1:", va1, "status:", coroutine.status(co_a))
print("  co_b yield 1:", vb1, "status:", coroutine.status(co_b))

local _, va2 = coroutine.resume(co_a)
print("  co_a yield 2:", va2, "status:", coroutine.status(co_a))

coroutine.resume(co_a)
print("  co_a final status:", coroutine.status(co_a))  -- 已结束
print("  co_b still:", coroutine.status(co_b))          -- 已挂起

print("\n=== Status/running tests done ===")
