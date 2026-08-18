#!/usr/bin/env python3
"""Verify migrated LUX-301 product libraries use typed native call frames."""

from __future__ import annotations

import argparse
import re
from pathlib import Path


EXPECTED_INTEGER_FUNCTIONS = {
    "create", "fromstring", "tonumber", "neg", "add", "sub", "mul", "div", "idiv", "rem", "mod",
    "udiv", "urem", "min", "max", "clamp", "band", "bor", "bxor", "bnot", "btest", "lt", "le",
    "gt", "ge", "ult", "ule", "ugt", "uge", "lshift", "rshift", "arshift", "lrotate", "rrotate",
    "extract", "replace", "countlz", "countrz", "byteswap",
}
EXPECTED_BIT32_FUNCTIONS = {
    "band", "bor", "bxor", "bnot", "btest", "lshift", "rshift", "arshift", "lrotate", "rrotate",
    "extract", "replace", "countlz", "countrz", "byteswap",
}
EXPECTED_BASE_FUNCTIONS = {
    "type", "tonumber", "assert", "setmetatable", "getmetatable", "next", "pairs", "ipairs",
    "rawget", "rawset", "rawequal", "select", "unpack", "tostring", "error", "pcall", "xpcall",
}
EXPECTED_MATH_FUNCTIONS = {
    "abs", "floor", "ceil", "sqrt", "pow", "fmod", "mod", "modf", "sin", "cos", "tan", "sinh",
    "cosh", "tanh", "asin", "acos", "atan", "atan2", "exp", "log", "log10", "ldexp", "frexp", "min",
    "max", "random", "randomseed", "deg", "rad",
}
EXPECTED_STRING_FUNCTIONS = {
    "len", "sub", "upper", "lower", "reverse", "rep", "byte", "char", "find", "gsub", "match", "gmatch",
    "format",
}
EXPECTED_TABLE_FUNCTIONS = {
    "insert", "remove", "concat", "sort", "foreach", "foreachi", "maxn", "getn", "pack", "unpack", "move",
}


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def read(root: Path, relative: str) -> str:
    path = root / relative
    require(path.is_file(), f"missing LUX-301 artifact: {relative}")
    return path.read_text(encoding="utf-8")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=Path, required=True)
    args = parser.parse_args()
    root = args.root.resolve()

    native_function = read(root, "src/stdlib/native_function.hpp")
    native_call = read(root, "src/stdlib/native_call.hpp")
    native_call_implementation = read(root, "src/stdlib/native_call.cpp")
    integer_library = read(root, "src/stdlib/integer_library.cpp")
    bit32_library = read(root, "src/stdlib/bit32_library.cpp")
    base_library = read(root, "src/stdlib/base_library.cpp")
    math_library = read(root, "src/stdlib/math_library.cpp")
    string_library = read(root, "src/stdlib/string_library.cpp")
    table_library = read(root, "src/stdlib/table_library.cpp")
    runtime_diagnostics = read(root, "src/vm/runtime_diagnostics.cpp")
    standard_library = read(root, "src/stdlib/standard_library.cpp")
    function = read(root, "src/core/function.hpp")
    global_state = read(root, "src/vm/state/global_state.hpp")
    vm_call = read(root, "src/vm/vm_call.cpp")
    runtime = read(root, "src/luax/runtime.cpp")
    cmake = read(root, "CMakeLists.txt")

    require("using NativeFunction = void (*)(NativeCallFrame& frame)" in native_function,
            "NativeFunction must publish results through a typed frame instead of an integer count")
    for token in ("class NativeCallFrame", "class NativeArgumentReader", "class NativeResultBuilder",
                  "const NativeArgumentReader& arguments()", "NativeResultBuilder& results()",
                  "void consumeNativeWork", "void addString", "void addNativeFunction", "usize resultLimit",
                  "class NativeProtectedCallResult", "protectedCall", "raiseError", "randomUnitInterval",
                  "randomBounded", "nextRandomU64", "seedRandom", "addNativeClosure", "stringOutputLimit",
                  "patternStepLimit", "Value index", "Value upvalue", "setUpvalue", "NativeValueRootScope",
                  "makeValueBuffer", "makeByteBuffer", "addTable", "lessThan", "sortElementLimit",
                  "sortComparisonLimit"):
        require(token in native_call, f"typed native call boundary is missing: {token}")
    require("LuaState" not in native_function, "NativeFunction exposes LuaState")

    callback_region = integer_library[integer_library.index("void integerCreate"):
                                      integer_library.index("constexpr std::array")]
    for forbidden in (r"\bLuaState\b", r"\bgetTop\s*\(", r"\bpush(?:Value|Nil|Boolean|Number|String)\s*\(",
                      r"\breturn\s+[01]\s*;"):
        require(re.search(forbidden, callback_region) is None,
                f"typed integer callback region contains legacy stack/count protocol: {forbidden}")
    require(re.search(r"\bi32\s+integer[A-Z]\w*\s*\(\s*NativeCallFrame", callback_region) is None,
            "an integer callback still returns a stack result count")
    registered = set(re.findall(r'\{"([a-z]+)",\s*integer[A-Za-z]+\}', integer_library))
    require(registered == EXPECTED_INTEGER_FUNCTIONS,
            f"integer typed registration mismatch; missing={sorted(EXPECTED_INTEGER_FUNCTIONS - registered)}, "
            f"extra={sorted(registered - EXPECTED_INTEGER_FUNCTIONS)}")
    require("maxsigned" in integer_library and "minsigned" in integer_library,
            "integer typed constants are incomplete")

    bit32_callback_region = bit32_library[bit32_library.index("void bit32Band"):
                                          bit32_library.index("constexpr std::array")]
    for forbidden in (r"\bLuaState\b", r"\bgetTop\s*\(", r"\bpush(?:Value|Nil|Boolean|Number|String)\s*\(",
                      r"\breturn\s+[01]\s*;"):
        require(re.search(forbidden, bit32_callback_region) is None,
                f"typed bit32 callback region contains legacy stack/count protocol: {forbidden}")
    require(re.search(r"\bi32\s+bit32[A-Z]\w*\s*\(\s*NativeCallFrame", bit32_callback_region) is None,
            "a bit32 callback still returns a stack result count")
    bit32_registered = set(re.findall(r'\{"([a-z0-9]+)",\s*bit32[A-Za-z]+\}', bit32_library))
    require(bit32_registered == EXPECTED_BIT32_FUNCTIONS,
            f"bit32 typed registration mismatch; missing={sorted(EXPECTED_BIT32_FUNCTIONS - bit32_registered)}, "
            f"extra={sorted(bit32_registered - EXPECTED_BIT32_FUNCTIONS)}")

    base_callback_region = base_library[base_library.index("void baseType"):
                                        base_library.index("constexpr std::array")]
    for forbidden in (r"\bLuaState\b", r"\bgetTop\s*\(",
                      r"\bpush(?:Value|Nil|Boolean|Number|String|Function)\s*\(", r"\breturn\s+[01]\s*;"):
        require(re.search(forbidden, base_callback_region) is None,
                f"typed base callback region contains legacy stack/count protocol: {forbidden}")
    require(re.search(r"\bi32\s+base[A-Z]\w*\s*\(\s*NativeCallFrame", base_callback_region) is None,
            "a base callback still returns a stack result count")
    base_registered = set(re.findall(r'\{"([a-z]+)",\s*base[A-Za-z]+\}', base_library))
    require(base_registered == EXPECTED_BASE_FUNCTIONS,
            f"base typed registration mismatch; missing={sorted(EXPECTED_BASE_FUNCTIONS - base_registered)}, "
            f"extra={sorted(base_registered - EXPECTED_BASE_FUNCTIONS)}")
    for deferred in ("print", "newproxy", "loadstring", "load", "loadfile", "dofile", "gcinfo", "getfenv",
                     "setfenv", "collectgarbage"):
        require(f'{{"{deferred}",' not in base_library,
                f"deferred base function was published without its required service/capability gate: {deferred}")
    for token in ("NativeStackCheckpoint", "NativeProtectedCallResult", "gc.addRoot", "gc.removeRoot",
                  "state_->pcall", "errorSourcePrefix"):
        require(token in native_call_implementation, f"typed protected-call implementation is missing: {token}")
    require("sourcePrefixForFrame" in runtime_diagnostics and "runtimeErrorWithLocation" in runtime_diagnostics,
            "shared VM source diagnostics are incomplete")

    math_callback_region = math_library[math_library.index("void mathAbs"):
                                        math_library.index("constexpr std::array")]
    for forbidden in (r"\bLuaState\b", r"\bgetTop\s*\(",
                      r"\bpush(?:Value|Nil|Boolean|Number|String|Function)\s*\(", r"\breturn\s+[012]\s*;"):
        require(re.search(forbidden, math_callback_region) is None,
                f"typed math callback region contains legacy stack/count protocol: {forbidden}")
    require(re.search(r"\bi32\s+math[A-Z]\w*\s*\(\s*NativeCallFrame", math_callback_region) is None,
            "a math callback still returns a stack result count")
    math_registered = set(re.findall(r'\{"([a-z0-9]+)",\s*math[A-Za-z0-9]+\}', math_library))
    require(math_registered == EXPECTED_MATH_FUNCTIONS,
            f"math typed registration mismatch; missing={sorted(EXPECTED_MATH_FUNCTIONS - math_registered)}, "
            f"extra={sorted(math_registered - EXPECTED_MATH_FUNCTIONS)}")
    require('intern("pi")' in math_library and 'intern("huge")' in math_library,
            "typed math constants are incomplete")

    string_callback_region = string_library[string_library.index("void stringLen"):
                                            string_library.index("constexpr std::array")]
    for forbidden in (r"\bLuaState\b", r"\bgetTop\s*\(",
                      r"\bpush(?:Value|Nil|Boolean|Number|String|Function)\s*\(", r"\breturn\s+[012]\s*;"):
        require(re.search(forbidden, string_callback_region) is None,
                f"typed string callback region contains legacy stack/count protocol: {forbidden}")
    require(re.search(r"\bi32\s+string[A-Z]\w*\s*\(\s*NativeCallFrame", string_callback_region) is None,
            "a string callback still returns a stack result count")
    string_registered = set(re.findall(r'\{"([a-z0-9]+)",\s*string[A-Za-z0-9]+\}', string_library))
    require(string_registered == EXPECTED_STRING_FUNCTIONS,
            f"string typed registration mismatch; missing={sorted(EXPECTED_STRING_FUNCTIONS - string_registered)}, "
            f"extra={sorted(string_registered - EXPECTED_STRING_FUNCTIONS)}")
    require('intern("gfind")' in string_library and 'intern("gmatch")' in string_library,
            "typed string gfind alias is missing")
    require('"dump"' not in string_callback_region and "stringDump" not in string_library,
            "strict product string library must not expose bytecode dumping before LUX-302/M5")
    require("MaxPatternRecursion" in string_library and "patternStepLimit" in string_library,
            "typed string pattern engine lacks explicit recursion/work limits")

    table_callback_region = table_library[table_library.index("void tableInsert"):
                                          table_library.index("constexpr std::array")]
    for forbidden in (r"\bLuaState\b", r"\bgetTop\s*\(",
                      r"\bpush(?:Value|Nil|Boolean|Number|String|Function)\s*\(", r"\breturn\s+[012]\s*;"):
        require(re.search(forbidden, table_callback_region) is None,
                f"typed table callback region contains legacy stack/count protocol: {forbidden}")
    require(re.search(r"\bi32\s+table[A-Z]\w*\s*\(\s*NativeCallFrame", table_callback_region) is None,
            "a table callback still returns a stack result count")
    table_registered = set(re.findall(r'\{"([a-z0-9]+)",\s*table[A-Za-z0-9]+\}', table_library))
    require(table_registered == EXPECTED_TABLE_FUNCTIONS,
            f"table typed registration mismatch; missing={sorted(EXPECTED_TABLE_FUNCTIONS - table_registered)}, "
            f"extra={sorted(table_registered - EXPECTED_TABLE_FUNCTIONS)}")
    for token in ("rootValues", "sortElementLimit", "sortComparisonLimit", "protectedCall", "consumeNativeWork",
                  "tryGetExactInteger", "addTable"):
        require(token in table_library, f"typed table library is missing required boundary: {token}")

    require("isNativeFunction" in function and "NativeFunction nativeFunction_" in function,
            "Function lacks an independent typed-native alternative")
    require("std::uintptr_t legacyCallbackStorage_[2]" in function,
            "product/compat Function layout reserve is missing during in-process differential migration")
    require("std::uintptr_t debuggerStorage_[1]" in global_state,
            "product/compat GlobalState layout reserve is missing during in-process differential migration")
    require("func->isNativeFunction()" in vm_call and "NativeCallFrame frame" in vm_call,
            "VM does not dispatch typed-native functions through NativeCallFrame")
    require(all(token in standard_library for token in
                ("installBaseLibrary", "installIntegerLibrary", "installBit32Library", "installMathLibrary",
                 "installStringLibrary", "installTableLibrary", "YanGameStrictV1")),
            "profile-scoped base/integer/bit32/math/string/table installation is missing")
    require("installProductStandardLibraries" in runtime,
            "product module environments do not install typed standard libraries")
    for source in ("src/stdlib/base_library.cpp", "src/stdlib/integer_library.cpp",
                   "src/stdlib/bit32_library.cpp", "src/stdlib/native_call.cpp", "src/stdlib/standard_library.cpp",
                   "src/stdlib/math_library.cpp", "src/stdlib/string_library.cpp", "src/stdlib/table_library.cpp",
                   "src/vm/runtime_diagnostics.cpp"):
        require(source in cmake, f"Luax::VM does not own product stdlib source: {source}")
    require("src/lib/intlib.cpp" in cmake and "set(LUA_LEGACY_HOST_SOURCES" in cmake,
            "YanLua integer differential baseline was removed before LUX-305/306")
    require("src/lib/bitlib.cpp" in cmake,
            "YanLua bit32 differential baseline was removed before LUX-305/306")
    require("luax_typed_integer_stdlib_contract" in cmake,
            "typed integer runtime contract target is missing")
    require("luax_typed_bit32_stdlib_contract" in cmake and "luax_bit32_differential" in cmake,
            "typed bit32 runtime/differential contract targets are missing")
    require("luax_typed_base_core_contract" in cmake and "luax_base_core_differential" in cmake,
            "typed base core runtime/differential contract targets are missing")
    require("luax_typed_math_stdlib_contract" in cmake and "luax_math_differential" in cmake,
            "typed math runtime/differential contract targets are missing")
    require("luax_typed_string_stdlib_contract" in cmake and "luax_string_differential" in cmake,
            "typed string runtime/differential contract targets are missing")
    require("luax_typed_table_stdlib_contract" in cmake and "luax_table_differential" in cmake,
            "typed table runtime/differential contract targets are missing")

    print("Luax LUX-301 contract passed: base, integer, bit32, math, string and table use typed frames and scoped results.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
