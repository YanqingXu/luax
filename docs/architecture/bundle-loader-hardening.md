---
status: current
owner: LUX-507
verified_against: include/luax/Runtime.hpp; src/luax/runtime.cpp; src/runtime/resource_policy.hpp; src/runtime/chunk_reader_limits.hpp; tests/internal/luax_bundle_loader_hardening_contract.cpp; tests/fuzz/fuzz_bundle_loader.cpp; tests/fuzz/corpus/bundle_loader/; tools/verify_m5_bundle_loader_hardening.py; CMakeLists.txt; .github/workflows/ci.yml; .github/workflows/nightly.yml
last_checked: 2026-10-10
---

# Production Bundle/LUX3 loader hardening

## 结论

`LUX-507` 关闭 signed Bundle 从不可信 provider 到 VM 执行前的资源与 mutation 边界。生产
`Luax::Runtime` 仍是唯一被测入口；fuzzer 不链接 `Luax::DevelopmentRuntime`，因此不能绕过签名、
compatibility 或 production language-version gate。

## pre-authentication 顺序与上限

production `loadBundle` 固定按以下顺序执行：

1. 在 `maxBytecodeBytes + 488` bytes 和 `maxBytecodePieces` 次有效读取内收集 provider；
2. 校验 canonical manifest、payload digest、key id 和 Ed25519 signature；
3. 校验九组 compatibility identity 与部署 epoch；
4. 认证成功后才创建 module ledger attribution，并把 payload 交给 bounded LUX3 reader/verifier；
5. reader、verifier 与 profile 全部成功后才事务发布 module handle。

因此 pre-authentication 只有 Runtime-domain 的有界输入 buffer、SHA-256 线性扫描和定长 Ed25519 验证；
签名或 compatibility 失败不会创建 module ledger，也不会消耗 module slot。动态合同把 module hard limit
设为 0：坏签名仍必须返回 `bundle_rejected`，而合法签名必须在认证后命中 module memory limit，从运行结果
锁定该顺序。piece limit 在第 `maxPieces + 1` 次读取立即停止；byte limit 在认证前拒绝超限输入。

## authenticated LUX3 工作量

认证后的 reader 继续应用 depth、Proto、instruction、constant、string/buffer、debug 和 stack 固定上限。
`RuntimeConfig::maxBytecodeVerificationWork` 将 verifier 总工作量公开为可部署边界：默认 4,100,000，配置必须
非零且不超过 67,108,864。该值经 `ResourcePolicy` 精确传播到 `ChunkReaderLimits`，所有辅助扫描共用
overflow-safe budget；超限在 VM dispatch 前以 verifier rejection 失败。

## mutation 与 libFuzzer 证据

确定性合同逐 byte 翻转完整 signed Bundle，要求全部被认证层拒绝，随后合法 Bundle 仍能占用唯一 module
slot。第二组 corpus 逐 byte 修改 LUX3 payload 并重新签名，使 mutation 穿过认证层；合法重写可以加载并卸载，
结构损坏必须在 verifier 边界拒绝，两类结果都必须出现且不得污染后续加载。

`fuzz_bundle_loader` 有四种输入模式：直接解析任意 Bundle、把任意 payload 签名、修改固定合法 LUX3 后重新
签名，以及修改九组 compatibility/version/hash/epoch 后重新签名并通过分片 provider 加载。单输入限制 64 KiB，
pieces 限制 256，verifier work 限制 64 Ki；六个 seed 覆盖四种模式的 valid/invalid 起点。成功加载立即卸载，
所有异常与资源失败都 fail closed。

CI 对 `undump`、`bytecode_verifier`、`parser`、`stdlib_numeric_arguments`、`gc_lifecycle` 和
`bundle_loader` 六个 target 各运行 30 秒 smoke；nightly 对相同 exact set 各运行 600–1200 秒，并把 target set、
时长、SHA 和 corpus/artifact 写入 release evidence。长时 release-candidate campaign 与 endurance 仍属于 M10。
