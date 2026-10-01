---
status: current
verified_against: include/luax/TransferCodec.hpp; include/luax/Async.hpp; src/luax/transfer_codec.cpp; examples/game_reference/records.hpp
last_checked: 2026-10-01
---

# Detached value 的规范二进制编码

`<luax/TransferCodec.hpp>` 在 `Luax::Host` 提供 `encodeTransferValue` / `decodeTransferValue`，均返回
`Result`，复用 `TransferValueLimits`。这是一种不依赖 VM 的数据编码；没有 ObjectHandle、callback、地址
或 GC 对象，也不替代 LUX3 字节码或 LUXB 签名。TypeTag 在编码中保留；类型 registry 和 bit width 的
授权校验继续在 Runtime materialization 边界完成。

## LXT version 1

开头四 bytes 为 `4c 58 54 01`。随后恰有一个 value，无 padding；所有定宽字段和长度均为小端。

| Tag | 数据 |
|---:|---|
| 0 | nil，无 payload |
| 1 | boolean，单 byte 0 或 1 |
| 2 | double，8 bytes 原始 IEEE-754 位模式，包括 NaN payload 和负零 |
| 3 | string，uint64 byte length + 原始 bytes |
| 4 | int64，8 bytes 二进制补码位模式 |
| 5 | tagged scalar，uint32 type id + uint32 type version + uint64 bits |
| 6 | buffer，uint64 byte length + 原始 bytes |
| 7 | array，uint64 count + 顺序编码的 children |
| 8 | object，uint64 count + 每项 uint64 key byte length / key bytes / encoded value |

对象键以 byte order 严格递增，不接受重复键或乱序。数组顺序保留，string 可含零字节。
type id/version 均必须非零。未知版本或 tag、非规范 boolean、截断、尾随数据和超限输入均拒绝。
这些 tags 是 LXT v1 的 wire 合同；改变它们必须升级 format version。

Limits 同时覆盖节点、depth、logical bytes、累计 string/buffer bytes、array elements、object entries 和
每个 key bytes。`maxTotalBytes` 不含四 byte header；允许 `maxDepth` 在 1–256 内。decoder 在 reserve
或构造容器前检查长度、剩余输入和预算，并捕获分配失败。codec 的分配属于显式宿主工作；宿主需要
为存储的记录和队列另设容量，不能把 codec 调用视作自动计入 VM native-work 的执行。

参考宿主的 `codec` 和 `record/replay/tamper` 命令提供短演示；正式 codec fuzz、跨平台浮点位模式及
全边界矩阵留在后续验证阶段。业务参考记录 schema 另有版本，见 [参考宿主](game-reference-host.md)。
