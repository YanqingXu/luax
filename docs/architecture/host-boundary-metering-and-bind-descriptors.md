---
status: current
verified_against: include/luax/Host.hpp; include/luax/Runtime.hpp; include/luax/Execution.hpp; include/luax/Metrics.hpp; include/luax/Isolate.hpp; include/luax/bind/ValueCodec.hpp; include/luax/bind/Function.hpp; include/luax/bind/Overload.hpp; include/luax/bind/Class.hpp; src/luax/host_internal.hpp; src/luax/runtime.cpp; src/vm/vm_call.cpp; src/vm/state/execution_state.cpp; src/vm/state/global_state.hpp; tests/contract/luax_host_boundary_meter_contract.cpp; tests/contract/luax_bind_class_contract.cpp; tests/packaging/consumer/luax_main.cpp; tools/verify_host_boundary_meter_contract.py; CMakeLists.txt
last_checked: 2026-10-07
applies_to: LUX-406 and BIND-200
---

# Host boundary 计费与 Bind descriptor

## 结论

`LUX-406` 与 `BIND-200` 现在共用每次 public invocation 唯一的 `HostBoundaryMeter`。Runtime 将它挂到当前
Isolate 的 `GlobalState`，public Host→VM 调用、VM→`HostFunction` trampoline、手写 callback 与
`Luax::Bind` decode/encode 都只能消费这一个 authority；Bind 不定义第二套 limits、ledger 或 stop reason。

这套账本记录稳定 logical bytes，而不是 `sizeof`、allocator header 或某个 STL 实现的 capacity。公开值的单位为：

| 值 | logical value bytes | payload/copy bytes |
|---|---:|---:|
| nil | 1 | 0 |
| boolean | 2 | 0 |
| number / integer | 9 | 0 |
| TaggedScalar | 17 | 0 |
| string / buffer | 9 + payload | payload |
| ObjectHandle | 33 | 0 |

每次实际边界 crossing 先计 argument/result value bytes，再计 string/buffer copy payload，最后计标准化
conversion bytes。Bind 的 typed decode 和 `ReturnSink` 构造会在同一个 conversion counter 上再计一次实际转换阶段，
并各消费一个 native-work unit。手写 Host callback 可通过 `HostCallContext` 对自有转换、retained value、Effect 与
diagnostic 显式计费。

## 预算与 stop authority

`RuntimeConfig::hostBoundary` 固定 argument、result、copy、conversion、retained、Effect、diagnostic 和
descriptor 八个上限。前七项是 per-invocation 累计预算；descriptor 是 Isolate 当前所有已发布 Host descriptor 的
live logical bytes 上限。所有 counter 单调饱和，任一 byte charge 超限返回 `resource_limit / memory_limit` 及
`BudgetSnapshot`，且不会执行该 charge 后面的转换或 callback 发布步骤。

Host 与 Bind 的 native work 不另设预算。`HostFunctionDescriptor::baseNativeWork`、每个 Bind decode 以及每个返回值
构造都调用现有 `ExecutionPolicy::consumeNativeWork`，因此继续遵守 cancellation、deadline、native-work budget 和
observer 的统一优先级。默认手写 descriptor 的 base work 为 1；宿主若需要更细的等价计费，通过 context 追加实际
转换工作。

一次成功 `CallResult` 直接携带 `HostBoundarySnapshot`。失败路径由
`Isolate::lastHostBoundarySnapshot()` 发布已经成功消费的 charge 和拒绝次数；它不把未完成的 charge 冒充为消费量。
`Isolate::metricsSnapshot().host` 则发布跨调用累计 bytes/native work/rejection/completion，以及 descriptor live/peak。
module unload 和 Isolate close 会归还 function/class descriptor live bytes，peak 与累计 counter 保留到 Isolate 生命周期结束。

## 不可变 FunctionDescriptor

`HostFunctionDescriptor` 在注册发布后只能通过 const view 读取，包含绑定名称、可选的参数/返回 signature、每个
signature 的 completed/structured-async result mode、capability、base native work 与 compatibility identity。手写
`HostFunction` 可显式提供 descriptor。普通函数、namespace 函数、class factory/method/field/property 及其 setter
在环境 table 发布前共用同一验证：base native work 必须非零，result mode 必须有效，参数与结果数量须在配置上限内，
TaggedScalar shape 须已注册；随后预检 descriptor live-byte budget。

普通函数和 namespace 函数的 descriptor 名称可以为空，否则须等于最终绑定名。class member 与 setter 的名称由
Runtime 重新绑定为最终限定名称，不要求传入名称相同；class 还要求非空 signature，并单独验证 receiver 类型、factory
结果以及 property getter/setter 的 arity 与 value shape 配对。

`bind::function` 在构造 HostFunction 时从 callable traits 和 codec 生成单一 signature；`bind::overload` 在注册期生成
signature 集合。内建 integer/number/string/buffer/nil/bool/optional/scoped-enum 与
`TaggedScalarCodec` 产生稳定 shape，自定义未知 codec 保守发布 `dynamic`。`BIND-401/402` 的 async completion 先展开为
同一 result shape，但 result mode 额外进入 identity，因此同步/异步 API 不会静默等价。compatibility identity 对每个
signature 做固定 FNV-1a 编码，再按 signature identity 排序组合，因此候选排列不改变 identity。运行期 overload matching
仍使用编译期 `std::array`，不分配、不创建 cache，也不会因 descriptor 排序改变实际候选调用顺序。

## 失败与发布语义

- descriptor 超限或 shape 非法发生在 Function、环境 key 与 handle 发布前；失败名称不可查找，较小 descriptor 可立即重试。
- argument/result/copy/conversion 均在对应复制或构造前 charge。Bind budget 失败不会进入 typed callable；返回编码失败
  会由既有 `ReturnSink` checkpoint 丢弃未发布值。
- Bind 只在错误路径构造诊断，并在构造前按 `maxDiagnosticBytes` 截断并 charge；诊断预算本身失败时直接传播该预算错误。
- invocation 的 VM 临时参数/视图仍由既有 invocation physical ledger 拥有。顶层 Host failure 通过独立
  `lastHostError` 返回 structured error，并复用 Isolate-lifetime VM sentinel，避免为错误文本向失败 invocation
  intern 持久字符串；临时块释放后 live bytes 归零。logical Host counter 与六层物理 heap ledger 是互补维度，
  不能相互替代。

## 安全边界与非目标

logical Host meter 不构成对任意 Host callback、调用者预先构造的 `OwnedValue`、callback capture 或通用 C++ heap 的
进程级物理 hard limit。Runtime 能在值进入或离开受支持边界前拒绝复制，Bind 能在其受控 decode/encode 分配前拒绝；
宿主 callback 内部的任意分配仍属于受信 Host 代码。BIND-300 已将 retained 通道具体化为只保留 value-only
ObjectHandle identity 的 `RetainedValueHandle`；Runtime 为该 identity 建立专用 opaque-userdata GC root，但它不是任意
table/closure 的 VM registry reference，也不拥有 Host 对象。
Effect 仍无公开能力对象。因此本切片不构成 Continuation、Effect、全进程 allocator
或不可信原生插件的安全声明。

## 可执行证据

- public contract 对手写 Host 的 argument/result/copy/conversion/retained/Effect/native work 做精确单位断言，并证明
  per-call snapshot 与累计 metrics delta 一致。
- 同一合同证明 Bind descriptor shape、overload 顺序无关 identity、base/decode/encode native work、失败诊断和共享
  conversion budget；低预算在 callable 前拒绝。
- descriptor 小上限合同证明失败不发布、live bytes 为零、同配置较小名称可重试，unload 后 live descriptor 归零。
- namespace 合同以同一组 descriptor 用例覆盖普通函数、namespace 和全部 class member/setter 注册路径，验证公共约束、
  名称策略、失败后的 descriptor 计费与同名重试。
- installed consumer 从安装后的 SDK 读取 Host 累计指标；静态 Gate 锁定 public surface、Runtime/VM 单一 meter、Bind
  无第二预算、文档、来源和计划状态。
