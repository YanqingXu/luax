/**
 * @file vm_ops.cpp
 * @brief VM 表、算术、比较、一元运算与拼接辅助函数
 */

#include "vm/vm_internal.hpp"

#include "common/lua_error.hpp"
#include "common/config.hpp"
#include "common/number_conversion.hpp"
#include "core/gc_string.hpp"
#include "core/metatable.hpp"
#include "core/table.hpp"
#include "core/userdata.hpp"
#include "vm/state/lua_state.hpp"
#include "vm/host_object_access.hpp"
#include "vm/vm_constants.hpp"
#include "vm/numeric_semantics.hpp"

#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>

namespace Lua {
namespace {

bool tryToNumber(LuaState* L, const Value& val, f64& result, bool allowString) {
    if (val.isNumber()) {
        result = val.asNumber();
        return true;
    }
    if (allowString && val.isString()) {
        GCString* str = val.asString();
        L->consumeNativeWork(str->getLength());
        return luaStringToNumber(str->view(), result, L->getGlobalState().getAllocator());
    }
    return false;
}

bool tryArithmeticNumber(LuaState* L, const Value& value, f64& result, bool allowString, bool& lossyInteger) {
    if (value.isInteger()) {
        lossyInteger = !VM::numeric::exactlyRepresentableAsNumber(value.asInteger());
        result = static_cast<LuaNumber>(value.asInteger());
        return true;
    }
    return tryToNumber(L, value, result, allowString);
}

struct ConcatOperandText {
    std::array<char, 64> numberBuffer{};
    StrView view;
};

bool concatOperandText(const Value& value, ConcatOperandText& text) {
    if (value.isString()) {
        text.view = value.asString()->view();
        return true;
    }
    if (value.isInteger()) {
        const auto result = std::to_chars(text.numberBuffer.data(), text.numberBuffer.data() + text.numberBuffer.size(),
                                          value.asInteger());
        if (result.ec != std::errc{}) {
            throw RuntimeError("failed to format Luax integer");
        }
        text.view = StrView(text.numberBuffer.data(), static_cast<usize>(result.ptr - text.numberBuffer.data()));
        return true;
    }
    if (value.isNumber()) {
        text.view = luaNumberToView(value.asNumber(), text.numberBuffer);
        return true;
    }
    return false;
}

f64 luaModulo(f64 left, f64 right) {
    return left - std::floor(left / right) * right;
}

void checkStringConcatLength(usize left, usize right) {
    if (left > LUA_MAX_STRING_LENGTH || right > LUA_MAX_STRING_LENGTH || left > LUA_MAX_STRING_LENGTH - right) {
        throw RuntimeError("string length overflow");
    }
}

int luaStringCompare(const GCString* left, const GCString* right) {
    const char* l = left->c_str();
    const char* r = right->c_str();
    usize ll = left->getLength();
    usize lr = right->getLength();

    for (;;) {
        int cmp = std::strcoll(l, r);
        if (cmp != 0) {
            return cmp;
        }

        usize len = std::strlen(l);
        if (len == lr) {
            return (len == ll) ? 0 : 1;
        }
        if (len == ll) {
            return -1;
        }

        len++;
        l += len;
        r += len;
        ll -= len;
        lr -= len;
    }
}

} // namespace

namespace VM::detail {

void gettable(LuaState* L, Value t, const Value& key, Value& result) {
    for (i32 loop = 0; loop < MAXTAGLOOP; loop++) {
        if (t.isUserdata()) {
            if (HostObjectAccess* access = L->getGlobalState().getHostObjectAccess();
                access != nullptr && access->get(*L, *t.asUserdata(), key, result)) {
                return;
            }
        }
        if (t.isTable()) {
            Table* h = t.asTable();
            Value res = h->get(key);
            if (!res.isNil()) {
                result = res;
                return;
            }

            Value tm = getMetamethodByObject(L, t, TMS::TM_INDEX);
            if (tm.isNil()) {
                result = Value();
                return;
            }
            if (tm.isFunction()) {
                callTMWithResult(L, result, tm, t, key);
                return;
            }
            t = tm;
        } else {
            Value tm = getMetamethodByObject(L, t, TMS::TM_INDEX);
            if (tm.isNil()) {
                throw RuntimeError("VM: attempt to index a non-table value");
            }
            if (tm.isFunction()) {
                callTMWithResult(L, result, tm, t, key);
                return;
            }
            t = tm;
        }
    }
    throw RuntimeError("VM: loop in gettable");
}

void settable(LuaState* L, Value t, const Value& key, const Value& val) {
    for (i32 loop = 0; loop < MAXTAGLOOP; loop++) {
        if (t.isUserdata()) {
            if (HostObjectAccess* access = L->getGlobalState().getHostObjectAccess();
                access != nullptr && access->set(*L, *t.asUserdata(), key, val)) {
                return;
            }
        }
        if (t.isTable()) {
            Table* h = t.asTable();
            Value oldval = h->get(key);
            if (!oldval.isNil()) {
                h->set(key, val);
                return;
            }

            Value tm = getMetamethodByObject(L, t, TMS::TM_NEWINDEX);
            if (tm.isNil()) {
                h->set(key, val);
                return;
            }
            if (tm.isFunction()) {
                callTM(L, tm, t, key, val);
                return;
            }
            t = tm;
        } else {
            Value tm = getMetamethodByObject(L, t, TMS::TM_NEWINDEX);
            if (tm.isNil()) {
                throw RuntimeError("VM: attempt to index a non-table value");
            }
            if (tm.isFunction()) {
                callTM(L, tm, t, key, val);
                return;
            }
            t = tm;
        }
    }
    throw RuntimeError("VM: loop in settable");
}

void arith(LuaState* L, Value& result, const Value& left, const Value& right, OpCode op) {
    if (left.isTaggedScalar() || right.isTaggedScalar()) {
        throw RuntimeError("VM: TaggedScalar values do not support arithmetic");
    }

    if (left.isInteger() && right.isInteger()) {
        const LuaInteger lval = left.asInteger();
        const LuaInteger rval = right.asInteger();
        switch (op) {
        case OpCode::ADD:
            result = Value(numeric::checkedAdd(lval, rval));
            return;
        case OpCode::SUB:
            result = Value(numeric::checkedSub(lval, rval));
            return;
        case OpCode::MUL:
            result = Value(numeric::checkedMul(lval, rval));
            return;
        case OpCode::DIV:
            result = Value(static_cast<LuaNumber>(lval) / static_cast<LuaNumber>(rval));
            return;
        case OpCode::MOD:
            result = Value(numeric::floorModulo(lval, rval));
            return;
        case OpCode::POW:
            result = Value(std::pow(static_cast<LuaNumber>(lval), static_cast<LuaNumber>(rval)));
            return;
        case OpCode::IDIV:
            result = Value(numeric::floorDivide(lval, rval));
            return;
        default:
            throw RuntimeError("VM::arith: invalid integer opcode");
        }
    }

    const bool allowString = L->getGlobalState().getLanguageProfile() == LanguageProfile::Lua51CompatV1;
    f64 lval, rval;
    bool leftLossyInteger = false;
    bool rightLossyInteger = false;
    const bool leftConvertible = tryArithmeticNumber(L, left, lval, allowString, leftLossyInteger);
    const bool rightConvertible = tryArithmeticNumber(L, right, rval, allowString, rightLossyInteger);
    if (leftConvertible && rightConvertible) {
        if (leftLossyInteger || rightLossyInteger) {
            numeric::precisionLoss("mixed arithmetic");
        }
        f64 res = 0.0;
        switch (op) {
        case OpCode::ADD:
            res = lval + rval;
            break;
        case OpCode::SUB:
            res = lval - rval;
            break;
        case OpCode::MUL:
            res = lval * rval;
            break;
        case OpCode::DIV:
            res = lval / rval;
            break;
        case OpCode::MOD:
            res = luaModulo(lval, rval);
            break;
        case OpCode::POW:
            res = std::pow(lval, rval);
            break;
        case OpCode::IDIV:
            res = std::floor(lval / rval);
            break;
        default:
            throw RuntimeError("VM::arith: invalid opcode");
        }
        result = Value(res);
        return;
    }

    TMS tmEvent;
    switch (op) {
    case OpCode::ADD:
        tmEvent = TMS::TM_ADD;
        break;
    case OpCode::SUB:
        tmEvent = TMS::TM_SUB;
        break;
    case OpCode::MUL:
        tmEvent = TMS::TM_MUL;
        break;
    case OpCode::DIV:
        tmEvent = TMS::TM_DIV;
        break;
    case OpCode::MOD:
        tmEvent = TMS::TM_MOD;
        break;
    case OpCode::POW:
        tmEvent = TMS::TM_POW;
        break;
    case OpCode::IDIV:
        tmEvent = TMS::TM_IDIV;
        break;
    default:
        throw RuntimeError("VM::arith: invalid opcode for metamethod");
    }

    Value tmResult;
    if (callBinaryTM(L, left, right, tmResult, tmEvent)) {
        result = tmResult;
        return;
    }
    throw RuntimeError("VM: attempt to perform arithmetic on non-number values");
}

bool equal(LuaState* L, const Value& left, const Value& right) {
    if (left.isTaggedScalar() && right.isTaggedScalar()) {
        if (left.asTaggedScalar().type != right.asTaggedScalar().type) {
            throw RuntimeError("VM: cannot compare TaggedScalar values with different type tags");
        }
        return left.asTaggedScalar().bits == right.asTaggedScalar().bits;
    }
    if (left.isNumeric() && right.isNumeric())
        return left == right;
    if (left.getType() != right.getType())
        return false;
    if (left.isNil())
        return true;
    if (left.isNumber())
        return left.asNumber() == right.asNumber();
    if (left.isBoolean())
        return left.asBoolean() == right.asBoolean();
    if (left.isString())
        return left.asString()->getData() == right.asString()->getData();

    if (left.isTable()) {
        if (left.asTable() == right.asTable())
            return true;
        Table* mt1 = left.asTable()->getMetatable();
        Table* mt2 = right.asTable()->getMetatable();
        Value tm = getComparisonTM(L, mt1, mt2, TMS::TM_EQ);
        if (!tm.isNil()) {
            Value r;
            callTMWithResult(L, r, tm, left, right);
            return !(r.isNil() || (r.isBoolean() && !r.asBoolean()));
        }
        return false;
    }
    if (left.isUserdata()) {
        if (left.asUserdata() == right.asUserdata())
            return true;
        Table* mt1 = left.asUserdata()->getMetatable();
        Table* mt2 = right.asUserdata()->getMetatable();
        Value tm = getComparisonTM(L, mt1, mt2, TMS::TM_EQ);
        if (!tm.isNil()) {
            Value r;
            callTMWithResult(L, r, tm, left, right);
            return !(r.isNil() || (r.isBoolean() && !r.asBoolean()));
        }
        return false;
    }
    return left == right;
}

bool lessThan(LuaState* L, const Value& left, const Value& right) {
    if (left.isTaggedScalar() || right.isTaggedScalar()) {
        throw RuntimeError("VM: TaggedScalar values do not support ordering");
    }
    if (left.isNumeric() && right.isNumeric()) {
        return numeric::compare(left, right) == numeric::Order::Less;
    }
    if (left.getType() != right.getType()) {
        throw RuntimeError("VM: attempt to compare two different types");
    }
    if (left.isNumber())
        return left.asNumber() < right.asNumber();
    if (left.isString())
        return luaStringCompare(left.asString(), right.asString()) < 0;

    i32 tmResult = callOrderTM(L, left, right, TMS::TM_LT);
    if (tmResult == -1) {
        throw RuntimeError("VM: attempt to compare without __lt metamethod");
    }
    return tmResult != 0;
}

bool lessEqual(LuaState* L, const Value& left, const Value& right) {
    if (left.isTaggedScalar() || right.isTaggedScalar()) {
        throw RuntimeError("VM: TaggedScalar values do not support ordering");
    }
    if (left.isNumeric() && right.isNumeric()) {
        const numeric::Order order = numeric::compare(left, right);
        return order == numeric::Order::Less || order == numeric::Order::Equal;
    }
    if (left.getType() != right.getType()) {
        throw RuntimeError("VM: attempt to compare two different types");
    }
    if (left.isNumber())
        return left.asNumber() <= right.asNumber();
    if (left.isString())
        return luaStringCompare(left.asString(), right.asString()) <= 0;

    i32 tmResult = callOrderTM(L, left, right, TMS::TM_LE);
    if (tmResult != -1)
        return tmResult != 0;

    tmResult = callOrderTM(L, right, left, TMS::TM_LT);
    if (tmResult == -1) {
        throw RuntimeError("VM: attempt to compare without __le or __lt metamethod");
    }
    return tmResult == 0;
}

void unaryMinus(LuaState* L, Value& result, const Value& val) {
    if (val.isTaggedScalar()) {
        throw RuntimeError("VM: TaggedScalar values do not support arithmetic");
    }
    if (val.isInteger()) {
        result = Value(numeric::checkedNegate(val.asInteger()));
        return;
    }

    const bool allowString = L->getGlobalState().getLanguageProfile() == LanguageProfile::Lua51CompatV1;
    f64 num;
    if (tryToNumber(L, val, num, allowString)) {
        result = Value(-num);
        return;
    }

    Value tmResult;
    if (callBinaryTM(L, val, Value(), tmResult, TMS::TM_UNM)) {
        result = tmResult;
        return;
    }
    throw RuntimeError("VM: attempt to perform arithmetic on a non-number value");
}

void length(LuaState* L, Value& result, const Value& val) {
    if (val.isTaggedScalar()) {
        throw RuntimeError("VM: TaggedScalar values do not support length");
    }
    if (val.isString()) {
        const LuaInteger length = static_cast<LuaInteger>(val.asString()->getLength());
        result = L->getGlobalState().getLanguageProfile() == LanguageProfile::YanGameStrictV1
                     ? Value(length)
                     : Value(static_cast<LuaNumber>(length));
        return;
    }
    if (val.isTable()) {
        const LuaInteger length = static_cast<LuaInteger>(val.asTable()->length());
        result = L->getGlobalState().getLanguageProfile() == LanguageProfile::YanGameStrictV1
                     ? Value(length)
                     : Value(static_cast<LuaNumber>(length));
        return;
    }

    Value tm = getMetamethodByObject(L, val, TMS::TM_LEN);
    if (!tm.isNil() && tm.isFunction()) {
        Value r;
        callTMWithResult(L, r, tm, val, Value());
        if (r.isNumeric()) {
            result = r;
            return;
        }
        throw RuntimeError("VM: __len metamethod must return a number");
    }
    throw RuntimeError("VM: attempt to get length of a value without __len metamethod");
}

void concat(RuntimeServices& services, LuaState* L, Value* base, i32 a, i32 b, i32 c) {
    Stack& stack = L->getStack();
    const usize baseIndex = static_cast<usize>(base - &stack[0]);
    i32 total = c - b + 1;
    i32 last = c;
    StringPool& pool = services.strings;

    while (total > 1) {
        base = &stack[baseIndex];
        Value& top1 = base[last];
        Value& top2 = base[last - 1];

        ConcatOperandText text1;
        ConcatOperandText text2;
        const bool canConcat = concatOperandText(top2, text2) && concatOperandText(top1, text1);

        if (!canConcat) {
            if (top2.isTaggedScalar() || top1.isTaggedScalar()) {
                throw RuntimeError("VM: TaggedScalar values do not support concatenation");
            }
            Value result;
            if (!callBinaryTM(L, top2, top1, result, TMS::TM_CONCAT)) {
                throw RuntimeError("VM: attempt to concatenate non-string/number values");
            }
            base = &stack[baseIndex];
            base[last - 1] = result;
            total--;
            last--;
            continue;
        }

        checkStringConcatLength(text2.view.size(), text1.view.size());
        LuaReallocVector<char> result(services.globalState.getAllocator());
        result.resize(text2.view.size() + text1.view.size());
        std::memcpy(result.data(), text2.view.data(), text2.view.size());
        std::memcpy(result.data() + text2.view.size(), text1.view.data(), text1.view.size());
        const StrView resultView = result.empty() ? StrView("") : StrView(result.data(), result.size());
        base[last - 1] = Value(pool.intern(resultView));
        [[maybe_unused]] const usize collected = L->runAutomaticGcAssist();
        total--;
        last--;
    }
    base = &stack[baseIndex];
    base[a] = base[b];
}

} // namespace VM::detail
} // namespace Lua
