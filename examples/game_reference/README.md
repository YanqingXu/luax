# 玩家奖励参考宿主

完整构建、演示命令、资源边界与 YanGameServer 接入清单见
[RuntimeV2 参考宿主](../../docs/architecture/game-reference-host.md)。

| 文件 | 职责 |
|---|---|
| `common.hpp` | typed ID codec、同一 Bind descriptor factory、Host catalog 与示例 Bundle 身份 |
| `build_assets.cpp` | 离线编译、示例签名和 catalog 导出 |
| `reward_v1.lua` / `reward_v2.lua` | 行为相同的奖励脚本与重构版本 |
| `main.cpp` | 本地请求输入、完成队列、owner resume、Effect 提交和代际管理 |
| `records.hpp` | 业务记录、精确字段比较与 LXT 存取 |
| `lint_bad.lua` | 预期失败的 capability、Await、ID 算术与参数类型演示 |

单个构建目标：`cmake --build build-fast --target luax_reference_demo --parallel`。
产物位于 `build-fast/reference-assets`。签名 seed 是公开可推导的示范输入，不能用于生产授权。
