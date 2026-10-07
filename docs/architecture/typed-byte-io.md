---
status: current
verified_against: include/luax/ByteIo.hpp; include/luax/Isolate.hpp; include/luax/Runtime.hpp; include/luax/Error.hpp; src/luax/byte_io_internal.hpp; src/luax/runtime.cpp; src/runtime/binary_chunk.hpp; src/runtime/binary_chunk.cpp; src/runtime/bytecode_verifier.hpp; tests/contract/compile_fail/unsafe_byte_io.cpp; tests/contract/compile_fail/unsafe_binary_sink.cpp; tests/contract/luax_typed_byte_io_contract.cpp; tests/internal/luax_bytecode_format_contract.cpp; tests/packaging/consumer/luax_main.cpp; tools/verify_m3_typed_byte_io_contract.py; tools/verify_m5_bytecode_format_contract.py; tools/verify_luax_installed_sdk.py; CMakeLists.txt
last_checked: 2026-10-07
applies_to: LUX-302 typed source-provider and private-bytecode boundary
---

# Typed source 与 binary I/O 边界

## 结论

`LUX-302` 的产品路径已经完成。公开 C++23 API 以 move-only `SourceProvider`、borrowed `SourceChunk`、`std::span<const std::byte>` 和 move-only `BinarySink` 表达输入输出，不公开 reader userdata、writer userdata、VM state、栈索引或内部 `Proto`。宿主可以：

- 通过 `Isolate::compile(SourceProvider, chunkName)` 分片提供开发期源码；
- 通过 `Isolate::loadBytecode(span/provider, chunkName)` 加载受 profile、资源与 verifier 约束的私有 LUX3；
- 通过 `Isolate::writeBytecode(module, BinarySink)` 输出已验证 module 的私有 LUX3。

`compile(std::string_view)` 和 `loadBytecode(std::span<const std::byte>)` 是上述 typed provider 的便利入口，不形成第二套实现。

## 所有权与 callback 规则

`SourceChunk` 的 span 在 provider callback 返回后仍须保持有效且内容不变，直到下一次 provider callback 开始或当前同步 API 调用结束，以先发生者为准。Runtime 在请求下一片之前把当前片复制到使用 isolate allocator 的有界 buffer，因此 provider 可以在下一次 callback 中复用自身持有的 scratch buffer，但不能返回 callback 局部变量的存储。空数据片不是 EOF，只有 `SourceChunk::end()` 表示结束。`SourceProvider::fromBytes` 借用调用方内存，调用方必须让该内存覆盖同步 API 调用。

`BinarySink` 收到的 span 只在 callback 期间有效，若需保留必须复制。writer 会先在有界 runtime buffer 中完成整个 codec 操作，再调用 sink 一次；codec 或 size limit 失败时不会发布部分输出。sink 返回的结构化错误保留 code 与 stop reason，但 phase 被收敛到 loading；抛出的标准、非标准异常及 allocation failure 都被转换为有界公开错误。

所有 provider/sink callback 都在 owner thread、Runtime mutex 内同步调用。同一 Runtime 从 callback 重入任意公开操作会在再次加锁前返回 `invalid_state`，避免递归 VM 进入与死锁。错误线程调用会在 callback 执行前返回 `wrong_thread`。provider 和 sink 均不可复制，可安全移动；配置期负向编译证明带 `void*` 上下文的 callback 不能构造这些类型。

## 格式、profile 与 verifier

产品 codec 由 `Luax::VM` 的 `src/runtime/binary_chunk.cpp` 拥有，只读写 frozen private format 3：固定 `LUX3` header、little-endian 32-bit wire word 与 instruction、64-bit integer/number、32-bit `LanguageProfile` wire ID，以及有界内建 buffer 常量。它不接受 format 0、`LC++`、`LUX1` 或未冻结的 `LUX2`，不进行静默迁移，也不承诺与官方 `luac` 兼容。精确 wire grammar 见 [冻结的 LUX3 bytecode 格式](frozen-bytecode-format.md)。

加载顺序为：收集并限制输入、校验 LUX3 header 与精确 runtime profile、按 count/bytes/depth 上限构造 GC-rooted Proto、拒绝 trailing data、运行 `BytecodeVerifier`，最后才创建拥有 module environment 的 Function 和 handle。失败路径移除临时 root，且不消耗 module slot。输出路径先验证 handle、profile 和 Proto，再进行有界序列化；跨 profile、unknown profile、stale handle、generic userdata 和 unsupported constant 都 fail closed。

`RuntimeConfig` 分别公开 `maxSourceBytes/maxSourcePieces` 与 `maxBytecodeBytes/maxBytecodePieces`。codec 还使用既有 Proto、instruction、constant、string、debug-entry 和 depth 限制。零值或超出实现上限的配置在创建 Runtime 时被拒绝。

## 安全与产品范围

Host bytecode 加载是可信宿主入口，不受脚本可见 `BinaryChunks` capability 控制，但仍始终执行格式、profile、资源与 verifier 门禁。`YanGameStrictV1` 不发布 `load`、`loadstring`、`loadfile`、`dofile` 或 `string.dump`；脚本不能借此绕过 module、filesystem 或生产部署策略。

LUX3 是进程内/受控工具链使用的私有字节码，不是 M5 的生产 Bundle。它没有签名、compiler identity、Host API hash、capability manifest、schema identity 或内容寻址承诺。生产仍必须只接受经过验证、签名、版本化的 Bundle，并在结构加载前验证外层 manifest 与内嵌 profile 一致。

`LUX-305` 已删除 `src/api/lapi.cpp` 的 `lua_load/lua_dump`、旧 reader/writer 兼容图和差分 oracle；产品证据现在只经 typed Runtime contract 与安装 consumer。

## 可执行证据

- 静态合同检查公开类型、操作、资源配置、codec owner、verifier、安装 consumer 和 legacy oracle 隔离，并禁止产品 runtime 使用旧 load/dump callback。
- 配置期负向编译拒绝 raw-pointer reader/writer signature。
- 产品运行合同在每次 callback 开始时覆盖 scratch buffer，并在源码与字节码数据片之间插入空片直至 EOF，证明上一片已被复制；另覆盖完整 64 位 integer、profile identity、异常/结构化错误、reentry、piece/byte limit、畸形/trailing 输入、错误线程、stale handle 和失败事务性。
- 迁移期的同进程 differential 曾要求 typed writer 与 YanLua oracle 对相同 compat Proto 产生逐字节相同 LUX2；旧 oracle 已由 `LUX-305`/`LUX-306` 删除。`LUX-500` 现由 exact LUX3 header/payload、verifier、public load/call/rewrite 与安装消费测试锁定。
- installed SDK consumer 只链接 `Luax::Runtime`，真实完成 provider compile、sink output、verified load、typed Host 注册和两份 module 执行。

这些证据关闭产品 reader/writer 迁移并冻结当前私有格式；`LUX-501`–`LUX-505` 已继续完成分离、verifier、
deterministic tools、manifest 与签名工具，但 production Runtime gate 仍由 `LUX-506` 关闭。
