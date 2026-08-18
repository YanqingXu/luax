# Benchmark 状态

LUX-307 已删除依赖退役 C API、内部 debugger 和旧 callback allocator 的 benchmark executable。
当前仓库不把历史 policy-only 合同误报为可运行的 Luax 性能证据。

新的 benchmark 由 M10 建立，必须只通过 `Luax::Runtime`/`Luax::Host` C++23 API，覆盖 typed Host
调用、VM 指令、GC、Isolate 密度和 Actor turn，并把 exact commit、工具链、硬件及统计方法写入证据。
