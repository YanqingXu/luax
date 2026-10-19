# Third-Party Notices

本项目的自有代码使用根目录 [MIT License](LICENSE)。以下材料保留其各自的许可证与版权声明。

## Monocypher 4.0.3

- 范围：`src/third_party/monocypher/monocypher.cpp/.hpp` 与
  `src/third_party/monocypher/monocypher-ed25519.cpp/.hpp`，编入 `Luax::Bundle` 的 Ed25519/SHA-512 实现。
- 来源：`https://github.com/LoupVaillant/Monocypher.git`，tag `4.0.3`，提交
  `ab2b16dd619ad5f6979a4fbe69cfa324a6fcc35f`。
- 修改：只把 `.c/.h` 改为 `.cpp/.hpp`、更新私有 include 名，并固定到
  `luax::core::Crypto::Monocypher` C++ namespace；密码学函数体未改。逐文件上游 SHA-256 与验证记录见
  `upstream/porting-ledger.md`。
- 许可证：本项目选择 BSD-2-Clause；上游同时提供 CC0-1.0 选择。

Copyright (c) 2017-2020, Loup Vaillant

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice,
   this list of conditions and the following disclaimer.

2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

## Luau reference implementation

- 范围：Luax 的设计、选择性测试移植与按文件登记的实现参考；没有把 Luau 源文件复制进产品树，已适配的行为 case 由移植账本逐文件记录。
- 来源：`https://github.com/luau-lang/luau.git`，提交 `6dafc0dd9909efe534c825d1b1184644e1f7a4e4`。
- 修改与追溯：每次代码或测试采纳必须在 `upstream/porting-ledger.md` 逐文件登记来源、方式和验证；Luau 不是 Luax 的构建或运行时依赖。
- 许可证：MIT。

Copyright (c) 2019-2025 Roblox Corporation

Copyright (c) 1994-2019 Lua.org, PUC-Rio.

## Lua 5.1 official materials

- 范围：`tests/lua/official/**`（项目添加的空目录占位文件除外），以及为兼容 Lua 5.1.5 而采用的公开 API 名称、常量和 REPL 版本标识。
- 来源：Lua 5.1 官方测试套件 `https://www.lua.org/tests/lua5.1-tests.tar.gz`，发布于 2016-01-18，SHA-256 `49e4ca6561f82ea605908c5041ab5fad66ed9930fa0686675bd51b02767f18ad`。
- 参考实现：Lua 5.1.5 源码包 `https://www.lua.org/ftp/lua-5.1.5.tar.gz`，SHA-256 `2640fc56a795f29d28ef15e13c34a47e223960b0240e8cb0a82d9b0738695333`。
- 修改：仓库中的官方测试文件由 `tests/compatibility/lua51-official-sources.json` 逐文件锁定，不直接改写。测试 harness 会按已登记清单创建临时副本、缩减压力，或在内存中应用 Lua 5.1.5 oracle 校正；这些变更不会覆盖上游 fixture。
- 许可证：https://www.lua.org/license.html

Copyright (C) 1994-2012 Lua.org, PUC-Rio.

## Alien Signals Lua test material

- 范围：`tests/lua/alien_signals/**`。
- 直接来源：`https://github.com/YanqingXu/alien-signals-in-lua`，提交 `3996d71d0a0e6ca393d6c50fbd92d17654f14374`；来源项目声明兼容 `alien-signals` v3.2.1。
- 上游算法与 TypeScript 实现：`https://github.com/stackblitz/alien-signals`，版本 v3.2.1。
- 修改：`constants.lua`、`engine.lua`、`graph.lua`、`init.lua`、`primitives.lua`、`scheduler.lua`、`tracer.lua` 和 `bit.lua` 与上述直接来源提交的对应 blob 一致；本仓库的 `example.lua` 是用于解释器集成验证的适配入口。
- 许可证：两个来源项目均为 MIT。

Copyright (c) 2025 YanqingXu

Copyright (c) 2024-present Johnson Chu

## MIT license terms for the materials above

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
