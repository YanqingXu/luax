---
status: current
verified_against: include/luax/Bundle.hpp; src/bundle/artifact.cpp; src/bundle/ed25519.cpp; src/tools/luax_bundle_main.cpp; tests/internal/luax_ed25519_bundle_contract.cpp; tests/contract/verify_luax_bundle_tool.py; CMakeLists.txt; cmake/LuaxFacadeTargetGraph.cmake; tools/m5_target_graph.py; tools/test_verify_m5_target_graph.py
last_checked: 2026-10-07
applies_to: LUX-505 deterministic LUXB build inspect sign verify and public-key verification
---

# LUXB build、签名与验证

## 结论

`LUX-505` 交付安装工具 `luax-bundle` 和 `Luax::Bundle` 的 allocation-free 公钥验证 API。流水线明确分成
`build → inspect → sign → verify`：build 只产生 unsigned canonical Bundle；只有离线/CI 的 sign 子命令读取私钥；
verify 与未来 Runtime 只需要 raw public key。相同 source bytes、已验证 LUX3、manifest identity、epoch 和 key 在
Windows/Linux、不同路径与不同工作目录下产生 byte-for-byte 相同的 signed Bundle 与 whole-Bundle SHA-256。

密码学实现固定为 Monocypher 4.0.3 commit `ab2b16dd619ad5f6979a4fbe69cfa324a6fcc35f`，这是包含
2026 EdDSA/Ed25519 timing-leak 修复的发布版本。上游 `.c/.h` 只机械适配为私有 C++23 namespace 与
`.cpp/.hpp`，函数体不改；源码、许可证、上游/本地 SHA-256 均进入 notices、SBOM 和 porting ledger。产品图不启用
C language、不导出 C linkage，也没有平台 crypto 动态依赖。

## 命令与产物状态

```text
luax-bundle build --source SOURCE --bytecode LUX3 --public-key KEY --epoch N --profile strict|lua51
  --bundle-hash HEX --bytecode-hash HEX --compiler-hash HEX --runtime-hash HEX
  --language-hash HEX --host-api-hash HEX --capability-hash HEX
  --state-hash HEX --effect-hash HEX -o OUTPUT

luax-bundle inspect INPUT
luax-bundle sign --secret-key SEED -o OUTPUT INPUT
luax-bundle verify --public-key KEY INPUT
```

- `build` 读取 exact source bytes 只计算审计 digest，source 不进入 Bundle；读取并以 VM reader + bounded verifier
  检查 LUX3，且内嵌 profile 必须等于 `--profile`。九组 identity hash 必须是 64 个 hex digit；版本由当前
  Bundle/LUX3/profile/Host schema 常量提供。public key 生成 key id，输出 signature 全零的 unsigned artifact。
- source 与预编译 LUX3 的对应关系属于受信任离线构建流水线：推荐先用同一 release 的 `luaxc` 产生 payload，
  sign/release job 必须把 source digest、compiler identity 和 payload 作为一个审计输入集。Runtime 不依据 source
  digest 重新编译或执行 source。
- `inspect` 接受结构完整的 unsigned 或 signed artifact，验证 payload digest、LUX3 结构和 profile；它不读取 key，
  因而只输出 `unsigned` 或 `signed-unverified`，绝不把“有 64 个 signature bytes”描述成已验证。
- `sign` 只接受 unsigned、payload digest 正确、LUX3/profile 已验证的输入。它从 32-byte Ed25519 seed 派生 public
  key，先要求 key id 匹配，再对 exact `[0,424)` 签名，自检后以 create-new 发布 signed output；seed buffer 在
  签名后立即显式 wipe。它拒绝重签 signed artifact，且不接受命令行或环境变量内联私钥。
- `verify` 只读取 exact 32-byte public key，依次验证 canonical manifest/required signed state、payload SHA-256、
  key id、Ed25519 signature、LUX3 reader/verifier 和外内 profile equality。成功输出稳定 key id 与
  whole-Bundle SHA-256。

所有 build/sign 输出都使用 OS create-new 语义，不覆盖既有 artifact 或留下部分文件。工具将 source 限制为
1 MiB、LUX3 限制为 16 MiB、LUXB 限制为 `16 MiB + 488 bytes`。usage/data/input/internal/output 分别使用
exit `64/65/66/70/73`；任何验证失败都不发布输出。

## 公钥 Runtime 边界

安装后的 `Luax::Bundle` 公开：

- `bundleDigest(bytes)`：exact bytes 的 SHA-256；
- `bundleKeyId(publicKey)`：raw 32-byte Ed25519 public key 的 SHA-256 前 16 bytes；
- `verifySignedBundle(bundle, publicKey)`：canonical manifest、secure-default signed state、payload digest、key id
  和 Ed25519 的组合 Gate。

public header 没有 seed/private-key 类型或 sign API。私钥 helper 和 Monocypher headers 都留在 `src/`；
`Luax::Bundle` 仍只对外依赖 Common，不链接 VM/Compiler/Runtime/Host。`luax-bundle` 是离线工具，只链接
ToolSupport、Bundle 与 VM，从而复用 reader/verifier，且不带 Compiler/AST/Runtime。`LUX-506` 已把公钥 gate 接到
compiler-free production Runtime，精确比较部署环境的九组 compatibility identity 与 epoch，并正式拒绝 production
source/raw LUX3；CLI verify 仍不声称已检查某个部署环境的 Host/capability/state/effect compatibility。

## 验证与可复现证据

架构 Gate 复用 CMake 生成的当前配置 target graph，以 `Luax::BundleTool` 角色检查 executable、输出名称和
入口源文件，并遍历普通及 interface 依赖，禁止间接带入 Compiler、AST 或 Runtime。Bundle 验签实现与
Monocypher 源文件必须仍由 `Luax::Bundle` 实际编译。独立运行 Gate 时传入
`--target-graph <build>/luax-facade-targets-<config>.json`；CMake 声明可换行或移动到 include 文件。

`luax_ed25519_bundle_contract` 直接锁定 RFC 8032 test 1/2 的 seed→public key、deterministic signature 和 verify，
并拒绝 forgery。它还覆盖 valid signed Bundle、wrong key、payload/signature tamper、missing payload 与 SHA-256
标准向量。

`luax_signed_bundle_tools_contract` 在不同目录重复 `luaxc → build → sign`，逐字节比较 unsigned/signed outputs；
核对 source/payload/key/whole-Bundle digest 与 canonical inspect/verify stdout；拒绝 unsigned verify、wrong seed/public
key、payload/manifest/signature/magic tamper、short key、resign 与 overwrite，并检查命令输出不泄露 seed。
installed consumer 使用 hard-coded independently generated Ed25519 fixture，只链接安装后的 `Luax::Bundle` 完成
成功验证。Windows Release、Linux GCC+ASan、product symbol、zero-C-ABI、package/release 与 SBOM Gate 共同构成
退出证据。

`LUX-507` 已以 corpus、重新签名 mutation 和 production-only libFuzzer 强化该 loader，并收紧认证前 module allocation 与 verifier 总工作量证据，详见 [loader hardening](bundle-loader-hardening.md)。
