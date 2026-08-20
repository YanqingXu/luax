# Luax 安全漏洞政策

本政策覆盖 Luax 编译器、VM、GC、C++23 公共接口、字节码与 Bundle 校验、能力隔离、资源治理和并发所有权中的实现缺陷；宿主应用及其部署环境中的独立问题不属于本项目范围。

## 支持范围

| 版本 | 状态 |
|---|---|
| `main` / `0.1.x` 候选 | 接受报告，尚未承诺生产级长期支持 |
| 未标记的旧提交 | 仅在当前分支仍可复现时处理 |

## 私密报告

优先使用仓库的 [GitHub private vulnerability reporting](https://github.com/YanqingXu/luax/security/advisories/new)。如果该入口暂时不可用，可以创建一个不包含漏洞细节的普通 Issue，请求维护者建立私密沟通渠道；不要在公开 Issue、Pull Request、讨论或日志中提交利用样例、凭据或未修补细节。

报告应包含：

- 受影响提交、平台、编译器和配置；
- 最小复现输入或宿主代码；
- 实际结果、期望边界和可重复性；
- sanitizer/crash log、资源上限，以及涉及的语言配置、Bundle 或 Host capability；
- 已知影响和任何临时缓解方式。

维护者应先确认收到，再完成复现、影响分级、修复、回归测试和协调披露。修复发布前不得把未公开利用细节写入普通 changelog。

## 明确边界

- 语言配置与 capability 是脚本能力边界，不是恶意宿主或进程级隔离层。
- instruction、native work、deadline 与 cancellation 依赖统一 safepoint；永久阻塞且不协作的宿主代码仍需由宿主或进程监督器限制。
- `MemoryResource` 与分层账本只约束 Luax 管理的分配；宿主及第三方库的总进程资源仍需由部署环境治理。
- 已记录的产品边界本身不是漏洞；绕过声明的拒绝路径、越界、UAF、双重释放、隔离破坏、签名/兼容性校验绕过或可控资源上限失效属于报告范围。
