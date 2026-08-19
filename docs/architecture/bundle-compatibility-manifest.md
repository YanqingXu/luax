---
status: current
verified_against: include/luax/Bundle.hpp; src/bundle/manifest.cpp; tests/contract/luax_bundle_manifest_contract.cpp; tests/packaging/consumer/bundle_main.cpp; CMakeLists.txt
last_checked: 2026-08-19
applies_to: LUX-504 LUXB v1 compatibility manifest and Luax::Bundle component
---

# LUXB v1 Bundle compatibility manifest

## 结论

`LUX-504` 定义并实现独立、可安装的 `Luax::Bundle` 组件。LUXB v1 以固定 488-byte manifest 为文件前缀，
后接一个原样 LUX3 payload 直到 EOF；source 不进入生产 Bundle，只保留 source digest 作为构建审计身份。
manifest 不含变长字符串、宿主宽度、时间戳、路径或 native struct dump，所有整数固定 little-endian。相同字段产生
相同 canonical bytes，Windows 与 Linux 必须 byte-for-byte 一致。

`LUX-504` 本身只冻结 manifest、canonical codec、字段验证与 compatibility equality，当时不实现私钥读取、
Ed25519、Bundle CLI 或 Runtime production loader。`LUX-505` 现已补齐前三者的离线工具与公钥 gate；
production loader 仍属于 `LUX-506`。不能仅因结构中已有 signature 字段就宣称 Bundle 经过密码学验证；只有
`verifySignedBundle`/`luax-bundle verify` 成功后的 artifact 才通过密码学层，仍不等于通过部署环境 compatibility。

## 文件和签名布局

```text
LUXB file := manifest[488] || lux3-bytecode[remaining bytes]
signed message := manifest[0..424)  # exact 424-byte prefix
signature := manifest[424..488)
```

| Offset | Bytes | Field | Encoding |
|---:|---:|---|---|
| 0 | 4 | magic | ASCII `LUXB` |
| 4 | 2 | manifest encoding | little-endian `1` |
| 6 | 2 | manifest bytes | little-endian `488` |
| 8 | 2 | signature algorithm | Ed25519 = `1` |
| 10 | 2 | reserved | must be zero |
| 12 | 36 | Bundle identity | `u32 version` + SHA-256 hash |
| 48 | 36 | bytecode identity | `u32 version` + SHA-256 hash |
| 84 | 36 | compiler identity | `u32 version` + SHA-256 hash |
| 120 | 36 | Runtime identity | `u32 version` + SHA-256 hash |
| 156 | 36 | language identity | stable profile ID + SHA-256 spec hash |
| 192 | 36 | Host API identity | `u32 version` + SHA-256 registry hash |
| 228 | 36 | capability identity | `u32 version` + SHA-256 manifest hash |
| 264 | 36 | state schema identity | `u32 version` + SHA-256 schema hash |
| 300 | 36 | Effect schema identity | `u32 version` + SHA-256 schema hash |
| 336 | 8 | module epoch | nonzero little-endian `u64` |
| 344 | 32 | source digest | SHA-256 of exact trusted source input |
| 376 | 32 | bytecode digest | SHA-256 of exact trailing LUX3 payload |
| 408 | 16 | key id | first 16 bytes of SHA-256 over the canonical raw 32-byte Ed25519 public key |
| 424 | 64 | signature | Ed25519 signature over bytes `[0,424)` |

`bundleManifestSignatureOffset` makes the signing boundary an API constant. signature 自身不进入 signed message；key id、
algorithm、epoch、全部 compatibility identity 和 payload digest 都在签名覆盖内。payload 通过已签名的 bytecode digest
绑定，不需要重复进入 Ed25519 message。完整 signed Bundle 的外部 Bundle digest 由 `LUX-505` 对
`manifest || payload` 计算，不能放回 manifest 形成自引用。

## 九组 compatibility identity

每组 identity 都是 nonzero `version` 与 32-byte SHA-256 `hash` 的二元组。version 负责快速、可治理的 schema
世代；hash 负责精确内容身份。只比较 version 或只比较 hash 都不充分。v1 含义如下：

- **Bundle**：LUXB container/manifest 规范；当前 version `1`。
- **bytecode**：LUX3 wire/opcode ABI 规范；当前 version `3`。它不是 payload digest。
- **compiler**：compiler semantic/config contract；hash 必须包含 compiler build identity 以及 optimization、debug、
  coverage 等影响产物的离线配置，不能包含 workspace path 或 build time。
- **Runtime**：VM/stdlib/loading compatibility contract，不是 C++ STL ABI 或进程地址。
- **language**：version 直接复用 `Lua51CompatV1=0x00010001` 或
  `YanGameStrictV1=0x00020001`；hash 对应冻结语言规范。
- **Host API**：同一 binding registry 的名称、signature shape、TypeTag、capability 与 compatibility identity 按
  canonical 排序编码后的 hash；不能取注册顺序或 pointer。
- **capabilities**：授权 capability 名称/稳定 ID/version/约束的 canonical sorted manifest hash。
- **state schema / Effect schema**：各自 versioned canonical schema hash；它们保持独立，禁止用一个“业务版本”
  掩盖状态迁移或副作用语义变化。

`checkBundleCompatibility` 对九组 identity 做逐字段 exact equality，并返回首个稳定 field identity。epoch、source/
bytecode digest 和 key id 不属于运行环境 compatibility，它们分别用于 generation、内容完整性与 keyring 选择。

## 三层门禁

API 有意拆成三层，调用者不能跳过后两层后宣称 Bundle 可执行：

1. `decodeBundleManifest` 只解析精确 488 bytes，并拒绝 magic/encoding/size/algorithm/reserved 漂移；它允许解析
   unsigned construction artifact。
2. `validateBundleManifest` 检查受支持的 Bundle/LUX3/language version、九个 nonzero hash、nonzero epoch、两个
   digest、key id 和 signature state。默认是 `require_signed`；只有离线构建流程可以显式选择
   `allow_unsigned` 或 `require_unsigned`。
3. `checkBundleCompatibility` 在 validation 后与运行环境的九组 expected identity 全量比较。`LUX-505` 已增加
   Ed25519、payload digest、内嵌 LUX3 profile 与 bounded verifier 工具 Gate；`LUX-506` 仍须在 production mode
   拒绝 source/unknown key/version/hash mismatch。

encode 函数本身不隐式验证，便于离线构建先生成 unsigned canonical bytes，也允许负向合同构造每个损坏字段；
任何生产消费必须走 secure-default validation 和后续密码学 gate。

## 证据与范围

`luax_bundle_manifest_contract` 只链接 `Luax::Bundle`，逐 offset 锁定 488/424 布局、little-endian、九组顺序、
round trip 与 signing prefix；逐字段拒绝 unknown/zero version、zero hash/digest/key、unknown language/algorithm、
reserved/truncation/trailing data、signed/unsigned state，并对九组 version/hash 各做 mismatch。installed consumer 只链接
安装后的 `Luax::Bundle` 重复 encode/decode/unsigned construction gate。静态 Gate 证明 Bundle 组件只依赖 Common，
不反向链接 VM、Compiler、Runtime、Host 或 AST，并锁定 public/install/release/provenance/plan 证据。

`LUX-505` 已在此格式上实现 `luax-bundle build/inspect/sign/verify`、真实 SHA-256 payload binding、Ed25519
key handling 和 whole-Bundle reproducibility，且私钥只进入离线/CI signing path。下一步 `LUX-506` 接入
compiler-free production Runtime gate。
