---
status: current
verified_against: include/luax/Execution.hpp; src/luax/runtime.cpp; src/gc/gc_finalize.cpp; tests/contract/luax_memory_resource_contract.cpp; tests/internal/luax_domain_owned_allocator_contract.cpp; tests/internal/luax_gc_allocation_transaction_contract.cpp; tests/contract/luax_m4_failure_race_contract.cpp; tests/fuzz/fuzz_undump.cpp; tests/fuzz/fuzz_bytecode_verifier.cpp; tests/fuzz/fuzz_parser.cpp; tests/fuzz/fuzz_stdlib_numeric_arguments.cpp; tests/fuzz/fuzz_gc_lifecycle.cpp; .github/workflows/ci.yml; .github/workflows/nightly.yml; tools/verify_m4_failure_race_contract.py; CMakeLists.txt
last_checked: 2026-08-19
applies_to: LUX-407 and the M4 exit gate
---

# M4 failure、race 与 fuzz 证据

## 结论与声明边界

`LUX-407` 关闭 M4 的故障注入、线程竞态和 fuzz 证据。结合 `LUX-400`–`LUX-406` 的 allocation-domain 清单、六层 ledger、allocator ownership、指标、统一 safepoint、沙箱及 Host/Bind logical meter，Luax 可以对受支持的 Runtime 执行路径正式声明 allocator-backed hard heap limit：物理分配在上游调用前进行层级 hard-limit 预扣，增长失败不发布部分状态，运行期间 `liveBytes <= hardLimit`，Isolate/Runtime 关闭后 ledger 与上游 live bytes 归零。

声明不覆盖 Host callback 自己在 Luax 之外进行的任意分配，也不把语言沙箱表述为进程隔离。Host 参数、结果、conversion、retained identity、Effect 和诊断中的带外值按稳定 logical bytes 计量；真正不可信的 native capability 仍需要宿主进程/容器边界与独立资源治理。

## OOM 与 finalizer 事务证据

| 边界 | 注入与断言 |
|---|---|
| public memory resource | zero/finite generation、module、invocation 和跨 Runtime process hard limit；上游异常统一映射为 `memory_limit`，失败前后 ledger 不变，解除故障后可重试，关闭归零 |
| domain-owned Runtime storage | cancellation state/request、Host bridge 暂存、HostFunction holder/publication、allocator rebinding 与 foreign-thread 最后释放均执行 fail-on-N；失败不发布句柄/binding/result |
| GC 与 State | rooted userdata 的对象/payload/root、finalizer queue、根/子 State 初始化逐分配点 fail-on-N；计数、root、队列和账本保持，随后重试成功且销毁归零 |
| finalizer drain | `finalizerBudgetPerDrain` 对完整 GC、增量 finalize 和 Isolate 关闭采用同一 callback 次数上限；`0` 不进入用户回调，有限预算按 drain 重新获得 slice，回调最多一次，异常不逃出关闭边界，所有对象仍被回收 |

关闭路径在拆除 Host object access 和 module roots 之前执行 allocation-free `finalizeAll`。这样获准进入的 `__gc` 仍看到完整 owner-thread Runtime 状态；超过本轮预算的回调被跳过，而不是把对象或 allocator storage 留到关闭之后。

instruction、native-work、deadline、cancellation 和 memory exhaustion 保持各自稳定的 `StopReason`/`ErrorCode`。取消后下一次顶层调用建立全新窗口并可继续使用 Isolate；构造或发布阶段的 OOM 也必须在解除故障后可重试。只有已关闭、wrong-thread 或其他合同明确拒绝的状态不可继续执行，不存在隐式 panic 旁路。

## owner-thread 与竞态

`Isolate` 的查询、配置、执行和关闭 API 全部 owner-thread only。唯一允许从 foreign thread 使用的 Runtime 控制面是预先取得的弱生命周期 `CancellationHandle::requestCancellation()`；`DebugInterruptHandle` 只属于 typed debugger/sampler 的合并信号，不是网络、数据库或业务恢复入口。

动态 race contract 让 8 个线程在 owner thread 停留于 Host gate 时同时：

- 对同一 handle 各发出 2048 次取消请求；
- 验证 `memorySnapshot`、`findFunction`、`call`、重新取得 cancellation handle 和 `close` 全部稳定返回 `wrong_thread`；
- 验证取消只有一个 `cancelled` 终态与权威 snapshot，随后 owner thread 调用成功；
- 让另一个 8 线程取消风暴与 owner `close` 竞态，验证关闭成功、handle 失效且迟到请求成为 no-op。

该合同进入全量 Clang ASan/UBSan/TSan matrix；TSan 使用 `halt_on_error=1`。未来网络、RPC、数据库和定时器完成线程只能请求 cancellation 或向 M6 的有界 owner queue 投递 continuation，不能调用、恢复或关闭 VM。

## fuzz 边界与持续时间

| target | 安全边界 |
|---|---|
| `undump` | 有界 binary loader、长度/递归/分配拒绝与错误分类 |
| `bytecode_verifier` | opcode、寄存器、常量、jump、Proto 和 profile 验证前边界 |
| `parser` | lexer/parser 对任意 source bytes 的有界失败 |
| `stdlib_numeric_arguments` | integer/number/bit/buffer 数值参数与边界组合 |
| `gc_lifecycle` | 最多 4096 输入字节和 32 个 table/userdata roots；建图、断边、root 释放、字符串驻留、完整/自动/增量 GC、策略切换与 `__gc` 队列 |

CI 对五个纯 C++ libFuzzer target 各运行 30 秒 smoke，并保存失败 artifact。nightly 对同一精确 target 集合各运行 600–1200 秒，artifact metadata 记录 target、持续时间、candidate SHA、run 和 workflow identity；发布证据 verifier 拒绝缺项、陈旧或跨 SHA 的结果。

## M4 退出门禁映射

- allocator-backed hard heap limit：由精确 allocation inventory、六层物理 ledger、Host logical meter 和三组 fail-on-N 合同共同证明。
- 稳定预算终态与复用：execution/memory contracts 加上 cancellation storm 的失败后重试证明。
- `liveBytes <= hardLimit` 与 close 归零：public hard-limit、domain-owned storage、GC/State/finalizer 合同逐层断言。
- foreign-thread 限制：TSan race contract 锁定仅 cancellation 信号可跨线程；真正的 queue/Continuation 入口留给 M6，不提前虚构能力。

因此 M4 可以关闭并进入 M5/M6；本证据不替代后续 Bundle verifier、结构化 Continuation terminal race、进程隔离、72 小时 endurance 或生产 workload 基准。
