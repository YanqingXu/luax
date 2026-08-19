---
status: current
verified_against: include/luax/Value.hpp; include/luax/Host.hpp; include/luax/Isolate.hpp; include/luax/Runtime.hpp; include/luax/bind/Class.hpp; src/core/host_object_handle.hpp; src/vm/host_object_access.hpp; src/luax/runtime.cpp; tests/contract/luax_bind_class_contract.cpp; tests/contract/compile_fail/; tests/packaging/consumer/; tools/verify_bind_component_contract.py; CMakeLists.txt
last_checked: 2026-08-19
owner: BIND-300
---

# BIND-300：代际与 capability 校验的句柄型 class

## 结论

`Luax::Bind` 现在提供 `ClassBuilder<Handle>`，但脚本对象不是 C++ 指针，也不拥有 C++ 对象。公开
`ObjectHandle` 是固定的 value-only 身份：`TypeTag + slot + generation + owner shard + module epoch +
capability mask`。Runtime 将这 32 字节身份复制进带内部保留标签的 GC userdata；payload 没有 `T*`、
`shared_ptr<T>`、析构 Host 对象的 callback 或 registry reference。脚本只能接收和传回 Runtime 创建的
userdata，不能构造或修改这些身份字段。

这完成 BIND-301 的对象表示。BIND-302 的只读字段、getter/setter property、成员方法和显式 factory/
constructor 全部降低到现有 `HostFunction`；没有第二套调用、错误或预算边界。BIND-303 只为
`ActorObjectHandle<T>`、`SharedServiceHandle<T>` 和 `ImmutableResourceHandle<T>` 提供 typed codec，公共
`ObjectHandle`、`T*` 和 `shared_ptr<T>` 没有通用 codec；immutable resource 还在编译期拒绝非 const 成员。

## 每次调用的 authority 校验

对象访问先由 Runtime 的 opaque-userdata router 检查结构、class type、owner shard、module epoch 和 class
capability。实际字段 getter、property setter 或成员方法随后走普通 `HostFunction`，approved codec 再检查
type，`ClassState` 重复检查 owner/epoch/capability 并消费 native work，最后才调用 Host resolver。resolver
只借用当前 slot/generation 对应的 `T&` 或 `const T&`；generation 不匹配必须返回 `stale_handle`。

因此 class table 的非对象调用（例如 `Player.method(other, ...)`）也不能绕过校验。错误映射稳定为：

| 失败 | ErrorCode |
|---|---|
| 零/失效 generation、失效 module epoch、resolver 拒绝 generation | `stale_handle` |
| owner shard 不匹配 | `wrong_thread` |
| capability 未授予 | `invalid_state` |
| typed handle/class type 不匹配 | `unsupported_value` |
| readonly field 写入 | `invalid_state` |

DSL 在编译期要求 factory 返回该 class 的 handle（或 `Result<Handle>`）、property getter/setter 的单值类型匹配且
setter 只返回 `void`/`Status`。Runtime 仍在发布前验证非空/唯一名称、member kind 对应的 arity、factory 返回的精确
handle type、property getter/setter value shape、TaggedScalar 注册和 class/member/descriptor 上限。所有 callback、class
table 和 userdata 分配进入既有 Runtime/module 账本；环境写入是唯一发布点，失败会销毁私有 GC 对象并允许同名
重试。compatibility identity 对 member identity 排序，所以 DSL 声明顺序不改变 class identity。

## RetainedValueHandle

BIND-304 为 Host callback 增加显式 `HostCallContext::retainObject`。Runtime 为 value-only identity 创建一个专用
opaque VM userdata 并建立显式 GC root；userdata payload 仍只有 `ObjectHandle`，不包含或获得 Host 对象所有权。
成功申请同时消费当前 invocation 的 33 logical retained bytes，并受 `maxRetainedValuesPerModule` 与
`maxRetainedValueBytesPerModule` 双上限约束；live/peak count、live/peak bytes、release 和 rejection 都进入
Host metrics。

`RetainedValueHandle` 携带 runtime/isolate/module/value 四层代际。`resolveRetained` 与 `releaseRetained` 只允许
Isolate owner thread 调用；显式 release、module unload、Isolate close 都递增 value generation 并使旧 token
失效。模块清理由 owner thread 移除这个显式 root 并销毁 value-only userdata，所以没有 Host object ownership、
没有错误线程析构 Host 对象，也没有 registry 风格隐式强引用。当前能力刻意限定为绑定对象身份；任意
table/closure 的 VM 强引用仍不属于 BIND-300。

## 可执行证据

- 动态合同覆盖 field/property/method/factory、Host→VM→Host 往返、声明顺序无关 identity、失败注册无部分发布
  和同名重试。
- stale/wrong-owner/wrong-capability/wrong-type、readonly 写、错误线程 retained resolve、双重 release 与 module
  unload 后 token 均确定拒绝。
- retained count/bytes/peak/release/rejection 与 descriptor unload 归零都有精确断言；ASan 合同证明 userdata
  只析构其 value payload。
- 负向编译分别拒绝 raw pointer class、`shared_ptr` class 和 immutable resource 的 mutating member；安装消费
  从最终 SDK 构建并执行真实 class。
- 静态 Gate 扫描 public/installed headers、Host-only Bind target、内部 opaque storage、符号产物和 pinned sol2
  provenance，持续拒绝 Lua C ABI、VM-private public include 与 sol2 生产依赖。
