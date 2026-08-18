---
status: current
verified_against: src/stdlib/; src/luax/runtime.cpp; src/lib/lib_catalog.cpp; src/lib/lib_manager.cpp; src/lib/lib_registry.hpp; src/lib/numeric_args.hpp; src/lib/baselib.cpp; src/gc/gc_strategy.hpp; src/lib/mathlib.cpp; src/lib/intlib.cpp; src/lib/bitlib.cpp; src/lib/iolib.cpp; src/lib/stringlib.cpp; src/lib/tablelib.cpp; src/lib/oslib.cpp; src/lib/coroutinelib.cpp; src/lib/debuglib.cpp; src/lib/packagelib.cpp; tests/contract/luax_typed_base_core_contract.cpp; tests/contract/luax_typed_integer_stdlib_contract.cpp; tests/contract/luax_typed_bit32_stdlib_contract.cpp; tests/contract/luax_bit32_differential.cpp; tests/contract/luax_typed_math_stdlib_contract.cpp; tests/contract/luax_math_differential.cpp; tests/contract/luax_typed_string_stdlib_contract.cpp; tests/contract/luax_string_differential.cpp; tests/contract/luax_typed_table_stdlib_contract.cpp; tests/contract/luax_table_differential.cpp; tests/unit/stdlib/test_lib_catalog.cpp; tests/unit/stdlib/test_integerlib.cpp; tests/unit/stdlib/; tests/unit/gc/test_gc.cpp; src/lib/; src/api/; tests/lua/stdlib/
last_checked: 2026-08-18
applies_to: current standard library implementation overview
---

# 标准库总览

Luax 产品与 YanLua 兼容单体仍处于显式双路径期，但 `LUX-301` 产品范围已经完成。产品 `src/stdlib` 已用 [typed call frame](../architecture/typed-standard-library-frames.md) 实现完整 `integer`、`bit32`、17 函数 strict base、完整 math、strict string 与完整 table，并按 strict profile 安装到独立 module 环境；下述 `StandardLibrary`、目录和 `src/lib` 注册模型只描述兼容单体与仍保留作差分基线的实现。

标准库通过 `StandardLibrary` 和 `src/lib/lib_catalog.cpp` 中的目录进行注册。

当前目录加载顺序：

1. `base`
2. `math`
3. `integer`
4. `bit32`
5. `io`
6. `string`
7. `table`
8. `os`
9. `coroutine`
10. `debug`
11. `package`

`StandardLibrary::openAll()` 遍历此目录；`Lua51CompatV1` 自动跳过 `integer` 与 `bit32`，`YanGameStrictV1` 在 sandbox 许可时发布两者。单库加载应使用 `StandardLibrary::openCatalogLibrary(L, "<id>")`；旧有的 `openMath()` / `openPackage()` 等便捷包装函数是同一路径上已弃用的兼容垫片。

没有采用 `LibRegistrar` 自注册层。显式的 `constexpr` 目录是标准库装配的权威来源，因为它使加载顺序可见、保持测试直接，并避免静态初始化和 MSVC 链接器保活带来的隐式行为。

## 兼容注册模型

每个库通常遵循以下形态：

```cpp
class XxxLibModule : public LibModule {
public:
    void registerFunctions(LuaState* L) override;
    void initialize(LuaState* L) override;
};
```

`FunctionRegistrar` 为全局函数和表函数提供了流畅的辅助方法。

## 库文件

| 库 | 文件 | 备注 |
|---|---|---|
| base | `baselib.hpp/.cpp` | YanLua 完整兼容面与差分基线；产品 strict owner 是 `src/stdlib/base_library.cpp` 的 17 函数确定性/安全子集 |
| math | `mathlib.hpp/.cpp` | YanLua 兼容/差分基线；产品完整 owner 是 `src/stdlib/math_library.cpp` |
| integer | `intlib.hpp/.cpp` | YanLua 兼容/差分基线；产品 owner 是 `src/stdlib/integer_library.cpp` |
| bit32 | `bitlib.hpp/.cpp` | 仅接收 integer alternative 的 UB-free 32 位位操作 |
| io | `iolib.hpp/.cpp` | 文件 userdata，`io` 表，文件方法，`io.lines/file:lines` 读取格式 |
| string | 产品 `src/stdlib/string_library.hpp/.cpp`；兼容 `stringlib.hpp/.cpp` | strict 字节串/pattern/format（拒绝 `dump`）；兼容完整 Lua 5.1 面 |
| table | 产品 `src/stdlib/table_library.hpp/.cpp`；兼容 `tablelib.hpp/.cpp` | strict exact-index/rooted callback 操作；兼容栈协议基线 |
| os | `oslib.hpp/.cpp` | 日期/时间、环境变量、命令执行、remove/rename/tmpname |
| coroutine | `coroutinelib.hpp/.cpp` | `create`、`resume`、`yield`、`status`、`running`、`wrap` |
| debug | `debuglib.hpp/.cpp` | 栈/上值/调试 hook/traceback 功能面 |
| package | `packagelib.hpp/.cpp` | `require`、`module`、`package.*`、Lua 和 C 加载器路径 |

## 兼容与验证边界

兼容库注册、栈 delta 和参数错误由 `tests/unit/stdlib/` 锁定，语言组合行为由 `tests/lua/stdlib/` 与 official scripts 验证。产品 integer/bit32/base/math/string/table 由 runtime/static/install 合同锁定，bit32、base、math、string 和 table 另有同进程 differential。整数转换与格式化合同见 [精确整数标准库语义](../architecture/integer-standard-library-semantics.md)，产品边界见 [typed math](../architecture/typed-math-library-migration.md)、[typed string](../architecture/typed-string-library-migration.md)与[typed table](../architecture/typed-table-library-migration.md)；其余兼容性差异只在 [Lua 5.1 兼容边界](../compatibility/lua51/overview.md) 维护。
