---
status: current
verified_against: tests/fuzz/; tests/fuzz/corpus/; CMakeLists.txt; .github/workflows/ci.yml; .github/workflows/nightly.yml
last_checked: 2026-08-19
applies_to: bounded PR fuzzing and scheduled long fuzzing
---

# 长稳与 Fuzz 证据合同

快速 required checks 与长时间耐久验证承担不同职责。每个 PR 运行确定有界的 sanitizer fuzz smoke；默认分支运行更长的 fuzz campaign。旧 C API runtime/native-module soak 已随兼容产品图退役，后续必须以 Luax C++23 façade 重新建立长稳合同。

## Fuzz 分层

PR/push 的 `linux-fuzzers` 对 undump、bytecode verifier、parser 和标准库数值参数目标各运行 30 秒，并在 ASan+UBSan 下拒绝 crash、timeout、OOM 与 sanitizer 报告。该门禁适合快速回归，不构成长期稳定性证明。

`.github/workflows/nightly.yml` 默认对六个目标各运行 600 秒，`workflow_dispatch` 最多可提高到
每目标 1200 秒。六目标顺序执行的最大 campaign 为 120 分钟；job timeout 为 160 分钟，另留
40 分钟用于依赖安装、configure/build、证据写入、上传和 runner 抖动，合同测试要求额外预算
不得低于 30 分钟。每个目标使用独立可增长 corpus，并保留 final stats、完整日志、扩展 corpus
和 crash artifact 30 天。发布候选应至少完成一次与候选 SHA 对应的 campaign，不得用其他提交
的 artifact 替代；release verifier 仍要求每目标至少 600 秒，未因 timeout 调整而放松。

## 发布判定

生产候选必须同时满足：

- 当前 SHA 的 required PR/push 矩阵全绿；
- 当前 SHA 长 fuzz 无 crash/sanitizer/timeout；
- 所有失败 artifact 已归因、最小化并加入 corpus/回归测试，或明确阻止发布。

nightly 是持续证据，不等于一次 24–72 小时业务压测。当前还缺 Luax C++ façade 的 soak/canary owner，这一缺口不能由 fuzz 证据替代。
