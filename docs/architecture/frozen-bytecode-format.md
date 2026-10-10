---
status: current
verified_against: include/luax/ByteIo.hpp; src/runtime/binary_chunk_format.hpp; src/runtime/binary_chunk.hpp; src/runtime/binary_chunk.cpp; src/runtime/chunk_reader_limits.hpp; src/runtime/bytecode_verifier.cpp; src/luax/runtime.cpp; tests/internal/luax_bytecode_format_contract.cpp; tests/contract/luax_typed_byte_io_contract.cpp; tests/fuzz/fuzz_bytecode_verifier.cpp; tools/verify_m5_bytecode_format_contract.py; CMakeLists.txt
last_checked: 2026-10-10
applies_to: LUX-500 frozen private LUX3 bytecode wire format
---

# 冻结的 Luax LUX3 bytecode 格式

## 结论

`LUX-500` 将 Luax 私有 bytecode 冻结为 format `3` / marker `LUX3`。格式始终按 little-endian 编码，不序列化宿主的 `size_t`、指针宽度或 native endianness。所有 count、length、instruction、line、PC 与 register 元数据使用 32-bit wire word；`integer` 使用 64-bit two's-complement bits，`number` 使用 64-bit IEEE 754 bits。公开稳定常量位于 `include/luax/ByteIo.hpp`，已经发布的 format 值不得重新赋义。

LUX3 是经过 profile 与结构 verifier 约束的私有字节码，不是签名 Bundle。它不包含 compiler/runtime/Host API/capability/schema digest、key id 或 signature，因此不能单独满足生产只加载签名 Bundle 的长期门禁。

## 固定 header

header 恰好为 20 bytes：

| Offset | Bytes | 固定值 | 含义 |
|---:|---:|---:|---|
| 0 | 4 | `1b 4c 75 61` | `\x1bLua` discriminator |
| 4 | 1 | `51` | Lua 5.1 instruction-lineage identity |
| 5 | 1 | `03` | Luax private format version |
| 6 | 1 | `01` | little-endian identity |
| 7 | 1 | `08` | integer payload bytes |
| 8 | 1 | `04` | wire word bytes |
| 9 | 1 | `04` | instruction bytes |
| 10 | 1 | `08` | number payload bytes |
| 11 | 1 | `03` | required features: exact integer `0x01` + buffer constant `0x02` |
| 12 | 4 | `4c 55 58 33` | ASCII `LUX3` marker |
| 16 | 4 | `01 00 00 00` | Luax language version 1 as little-endian `u32` |

reader 对每个固定字段执行精确相等检查。format `0`、`1`/`LUX1`、`2`/`LUX2`、`LC++`、未知 feature/width/endian/marker，以及未知或 unsupported Luax language version 均 fail closed。没有 byte-level 自动迁移；可信工具必须在Luax 语言规则下重新编译源文件。

## Wire primitives

| Primitive | Encoding |
|---|---|
| `u8` | one byte |
| `u32` / word | four little-endian bytes |
| `i32` | two's-complement bits encoded as `u32` |
| `u64` | eight little-endian bytes |
| `integer` | signed 64-bit two's-complement bits encoded as `u64` |
| `number` | IEEE 754 binary64 bits encoded as `u64` |
| optional string | `u32` byte length + raw bytes; `UINT32_MAX` means inherited/absent |

所有容器数量与 byte length 必须可表示为 `u32`。writer 在缩窄前拒绝越界；reader 在分配或发布对象前检查 input、Proto depth/count、instruction、constant、string bytes、buffer bytes 与 debug-entry aggregate limits。

## Proto grammar

header 后紧跟一个 root Proto。每个 Proto 按下列顺序编码：

```text
optional-source
i32 line-defined
i32 last-line-defined
u8 parameter-count
u8 vararg-flags
u8 max-stack-size
u8 upvalue-count
u32 instruction-count
instruction[instruction-count]       # each u32
u32 constant-count
constant[constant-count]
u32 child-proto-count
proto[child-proto-count]
u32 line-info-count
i32 line-info[line-info-count]
u32 local-count
(optional-name, i32 start-pc, i32 end-pc, i32 register)[local-count]
u32 upvalue-name-count
optional-name[upvalue-name-count]
```

嵌套 Proto 继承省略的 source，但每个 Proto 都被赋予 header 的语言版本。load 完成后必须恰好消费全部输入，trailing data 被拒绝；整个 Proto 树随后仍须通过 `BytecodeVerifier` 才能发布为 module。

## 常量编码

| Tag | Kind | Payload |
|---:|---|---|
| `0` | nil | none |
| `1` | boolean | one byte, only `0` or `1` |
| `3` | number | IEEE binary64 raw bits, little-endian |
| `4` | string | non-null optional-string encoding |
| `9` | integer | signed 64-bit two's-complement raw bits, little-endian |
| `11` | buffer | `u32` byte length + raw bytes |

tag `11` 只接受由 `BufferTypeTag` 与 `BufferCapability` 识别的内建 buffer userdata。writer 与 verifier 都拒绝 generic/Host userdata；reader 只重建该内建 buffer 身份，不从 wire 接受任意 type tag、capability、destructor 或 mark callback。buffer payload 受 aggregate `maxBufferBytes` 限制，zero byte、embedded NUL 与 `0x80`–`0xff` 均按原始 bytes 保留。

## 确定性与兼容边界

相同已验证 Proto、profile 与 debug 数据在相同 LUX3 writer 下产生相同 bytes；load 后未修改的 module 再次 write 必须 byte-for-byte 相同。host architecture、`sizeof(size_t)` 和 `std::endian::native` 不参与结果。

这种确定性只冻结 bytecode payload。compiler/VM 物理分离、[有界 verifier](bounded-bytecode-verifier.md)、[确定性工具](deterministic-bytecode-tools.md)、[LUXB manifest](bundle-compatibility-manifest.md)与[签名工具](signed-bundle-tools.md)已分别由 LUX-501–505 完成；M5 后续仍须把公钥、compatibility 和 source 拒绝接入 production Runtime。Bundle 必须在结构加载前把外层 compatibility 元数据与内嵌 LUX3 language version 对齐，不能把“可重复私有 chunk”或“带 signature 槽的 manifest”描述成“已签名生产 artifact”。

## 可执行证据

- `luax_bytecode_format_contract` 精确比较 header 与 integer/buffer payload，覆盖 `2^53+1`、`INT64_MIN/MAX`、buffer binary bytes、公开 load/call/rewrite、旧 LUX2/header tamper、generic userdata 与 buffer limit 拒绝。
- `luax_typed_byte_io_contract` 与 installed SDK consumer 从 public header/Runtime 路径锁定公开 format 常量与真实往返。
- `fuzz_bytecode_verifier` 生成 integer、string 与内建 buffer 常量，保持 verifier 对新常量面的持续输入覆盖。
- `verify_m5_bytecode_format_contract.py` 检查 public/internal 单一常量源、禁止 host-width/native-endian codec、文档、计划、provenance 与 CTest 注册。
