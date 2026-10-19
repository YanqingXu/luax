#pragma once

#include <luax/Debugger.hpp>
#include <luax/Runtime.hpp>

#include "core/function.hpp"
#include "core/gc_string.hpp"
#include "core/table.hpp"
#include "core/thread.hpp"
#include "core/upvalue.hpp"
#include "runtime/lua_allocator.hpp"
#include "vm/state/lua_state.hpp"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cmath>
#include <limits>
#include <thread>

namespace luax::detail {

class DebugSnapshotLimit final {};

/** 即使快照比 Runtime 更长寿，也保持类别感知分配器的所有权。 */
class DebuggerMemoryResource final : public std::pmr::memory_resource {
public:
    explicit DebuggerMemoryResource(luax::core::LuaAllocator allocator,
                                    luax::usize limit = std::numeric_limits<luax::usize>::max()) noexcept
        : allocator_(std::move(allocator)), limit_(limit) {}
    [[nodiscard]] const luax::core::LuaAllocator& allocator() const noexcept { return allocator_; }
    [[nodiscard]] bool isOwnerThread() const noexcept { return owner_ == std::this_thread::get_id(); }
private:
    void* do_allocate(luax::usize bytes, luax::usize alignment) override {
        auto live = liveBytes_.load(std::memory_order_relaxed);
        do {
            if (bytes > limit_ - std::min(live, limit_)) throw DebugSnapshotLimit{};
        } while (!liveBytes_.compare_exchange_weak(live, live + bytes, std::memory_order_relaxed));
        void* result = allocator_.allocate(bytes, alignment);
        if (result == nullptr) {
            liveBytes_.fetch_sub(bytes, std::memory_order_relaxed);
            throw std::bad_alloc();
        }
        return result;
    }
    void do_deallocate(void* pointer, luax::usize bytes, luax::usize alignment) override {
        allocator_.deallocate(pointer, bytes, alignment);
        liveBytes_.fetch_sub(bytes, std::memory_order_relaxed);
    }
    bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override { return this == &other; }
    luax::core::LuaAllocator allocator_;
    std::thread::id owner_ = std::this_thread::get_id();
    luax::usize limit_;
    luax::Atom<luax::usize> liveBytes_{0};
};

inline DebugString normalizedDebugSource(luax::StrView source, std::pmr::memory_resource* memory) {
    if (source.starts_with('@')) source.remove_prefix(1);
    DebugString output(memory);
    output.reserve(source.size());
    const bool windowsPath = source.size() > 1 && source[1] == ':';
    for (char c : source) {
        if (c == '\\') c = '/';
        if (windowsPath && c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (c != '/' || output.empty() || output.back() != '/') output.push_back(c);
    }
    // 按词法移除点路径段，不打开文件，也不在 Debugger 域之外分配内存。
    for (luax::usize offset = 0; offset < output.size();) {
        const auto end = output.find('/', offset);
        const auto size = (end == DebugString::npos ? output.size() : end) - offset;
        if (size == 1 && output[offset] == '.') {
            output.erase(offset, size + (end != DebugString::npos ? 1 : 0));
            continue;
        }
        if (size == 2 && output[offset] == '.' && output[offset + 1] == '.' && offset > 0) {
            const auto preceding = offset > 1 ? output.rfind('/', offset - 2) : DebugString::npos;
            const auto start = preceding == DebugString::npos ? 0 : preceding + 1;
            const auto previous = luax::StrView(output).substr(start, offset - start - 1);
            if (!previous.empty() && previous != ".." && !previous.ends_with(':')) {
                output.erase(start, offset + size + (end != DebugString::npos ? 1 : 0) - start);
                offset = start;
                continue;
            }
        }
        if (end == DebugString::npos) break;
        offset = end + 1;
    }
    return output;
}

inline void setDebugInteger(DebugValue& value, luax::i64 integer) {
    value.kind = DebugValueKind::integer;
    value.integerValue = integer;
    char text[32];
    const auto result = std::to_chars(std::begin(text), std::end(text), integer);
    value.display.assign(text, result.ptr);
}
inline void setDebugNumber(DebugValue& value, luax::f64 number) {
    value.kind = DebugValueKind::number;
    value.numberValue = number;
    char text[64];
    const auto result = std::to_chars(std::begin(text), std::end(text), number, std::chars_format::general,
                                    std::numeric_limits<luax::f64>::max_digits10);
    if (result.ec == std::errc{}) value.display.assign(text, result.ptr);
    else value.display = "number";
}

struct DebugLocation {
    luax::core::LuaState* state = nullptr;
    luax::core::Function* function = nullptr;
    luax::core::Proto* proto = nullptr;
    luax::usize frame = 0;
    luax::usize pc = 0;
    luax::i32 line = 0;
};

inline luax::core::LuaState& activeDebugState(luax::core::LuaState& main) noexcept {
    const auto* running = main.getGlobalState().getRunningThread();
    return running != nullptr && running->getLuaState() != nullptr ? *running->getLuaState() : main;
}

inline DebugLocation currentDebugLocation(luax::core::LuaState& main) noexcept {
    luax::core::LuaState& state = activeDebugState(main);
    const auto& stack = state.getStack();
    auto& frames = state.getCallStack();
    for (luax::usize i = state.getCurrentCI() + 1; i-- > 0;) {
        const auto& frame = frames[i];
        if (frame.func >= stack.size() || !stack[frame.func].isFunction()) continue;
        auto* function = stack[frame.func].asFunction();
        auto* proto = function != nullptr ? function->getProto() : nullptr;
        if (proto == nullptr) continue;
        const auto code = proto->getInstructionSpan();
        if (code.empty()) continue;
        luax::usize pc = frame.savedpc != nullptr ? static_cast<luax::usize>(frame.savedpc - code.data()) : 0;
        if (i != state.getCurrentCI() && pc > 0) --pc;
        pc = std::min(pc, code.size() - 1);
        return {&state, function, proto, i, pc, proto->getLine(pc)};
    }
    return {};
}

class DebugSnapshotBuilder final {
public:
    DebugSnapshotBuilder(const luax::core::LuaAllocator& allocator, const DebuggerConfig& config)
        : config_(config), allocator_(allocator), memory_(std::allocate_shared<DebuggerMemoryResource>(
              luax::core::LuaSnapshotStdAllocator<DebuggerMemoryResource>(&allocator), allocator, config.maxSnapshotBytes)),
          snapshot_(std::allocate_shared<DebugSnapshot>(luax::core::LuaSnapshotStdAllocator<DebugSnapshot>(&allocator), memory_)),
          seen_(memory_.get()), environments_(memory_.get()) {}

    [[nodiscard]] luax::Ptr<const DebugSnapshot> capture(luax::core::LuaState& main) {
        luax::core::LuaState& state = activeDebugState(main);
        auto& stack = state.getStack();
        auto& calls = state.getCallStack();
        try {
            for (luax::usize i = state.getCurrentCI() + 1; i-- > 0;) {
                const auto& call = calls[i];
                if (call.func >= stack.size() || !stack[call.func].isFunction()) continue;
                luax::core::Function* function = stack[call.func].asFunction();
                if (function == nullptr) continue;
                if (snapshot_->frames.size() >= config_.maxFrames) { snapshot_->truncated = true; break; }
                DebugFrame frame(memory_.get());
                frame.id = static_cast<luax::u32>(snapshot_->frames.size() + 1);
                luax::core::Proto* proto = function->getProto();
                if (proto == nullptr) {
                    frame.function = "native function";
                } else {
                    if (proto->getSource() != nullptr) frame.source = normalizedDebugSource(proto->getSource()->view(), memory_.get());
                    if (proto->getDebugName() != nullptr) frame.function = proto->getDebugName()->view();
                    else frame.function = proto->getLineDefined() == 0 ? "main chunk" : "Lua function";
                    if (frame.source.size() > config_.maxSourceBytes) {
                        frame.source.resize(config_.maxSourceBytes);
                        snapshot_->truncated = true;
                    }
                    boundText(frame.function);
                    const auto code = proto->getInstructionSpan();
                    auto pc = call.savedpc != nullptr && !code.empty()
                                  ? static_cast<luax::usize>(call.savedpc - code.data()) : 0;
                    if (i != state.getCurrentCI() && pc > 0) --pc;
                    if (!code.empty()) pc = std::min(pc, code.size() - 1);
                    const auto line = proto->getLine(pc);
                    frame.line = line > 0 ? static_cast<luax::u32>(line) : 0;
                    for (luax::usize local = 0; local < proto->getLocVarCount(); ++local) {
                        const auto& info = proto->getLocVar(local);
                        if (info.reg < 0 || info.startpc > static_cast<luax::i32>(pc) ||
                            info.endpc <= static_cast<luax::i32>(pc) || info.varname == nullptr) continue;
                        const auto index = call.base + static_cast<luax::usize>(info.reg);
                        if (index < stack.size()) addVariable(frame.locals, info.varname->view(), stack[index]);
                    }
                    for (luax::usize upvalue = 0; upvalue < function->getUpvalueCount(); ++upvalue) {
                        const auto* value = function->getUpvalue(upvalue);
                        if (value == nullptr) continue;
                        const auto* name = upvalue < proto->getUpvalueNameCount() ? proto->getUpvalueName(upvalue) : nullptr;
                        addVariable(frame.upvalues, name != nullptr ? name->view() : luax::StrView("upvalue"),
                                    value->getValue(stack));
                    }
                }
                snapshot_->frames.push_back(std::move(frame));
                environments_.push_back(function->getEnv());
            }
            // 局部变量和上值优先于可能更大的环境表。
            for (luax::usize i = 0; i < snapshot_->frames.size(); ++i) {
                auto* environment = environments_[i];
                if (environment == nullptr) continue;
                luax::core::Value key, nextKey, nextValue;
                while (environment->next(key, nextKey, nextValue)) {
                    if (variables_ >= config_.maxVariables) { snapshot_->truncated = true; break; }
                    if (nextKey.isString() && nextKey.asString() != nullptr)
                        addVariable(snapshot_->frames[i].globals, nextKey.asString()->view(), nextValue);
                    key = nextKey;
                }
            }
        } catch (const DebugSnapshotLimit&) {
            snapshot_->truncated = true;
        }
        return snapshot_;
    }

private:
    void boundText(DebugString& text) {
        if (text.size() > config_.maxStringBytes) { text.resize(config_.maxStringBytes); snapshot_->truncated = true; }
    }
    void addVariable(DebugVector<DebugVariable>& output, luax::StrView name, const luax::core::Value& input) {
        if (variables_ >= config_.maxVariables) { snapshot_->truncated = true; return; }
        // 截断绑定名称可能导致快照求值解析到无关标识符。
        if (name.size() > config_.maxStringBytes) { snapshot_->truncated = true; return; }
        DebugVariable variable(memory_);
        variable.name.assign(name);
        variable.value = value(input, 0);
        output.push_back(std::move(variable));
        ++variables_;
    }
    DebugValue value(const luax::core::Value& input, luax::usize depth) {
        DebugValue result(memory_);
        if (input.isNil()) result.display = "nil";
        else if (input.isBoolean()) {
            result.kind = DebugValueKind::boolean;
            result.booleanValue = input.asBoolean();
            result.display = result.booleanValue ? "true" : "false";
        } else if (input.isInteger()) setDebugInteger(result, input.asInteger());
        else if (input.isNumber()) setDebugNumber(result, input.asNumber());
        else if (input.isString() && input.asString() != nullptr) {
            result.kind = DebugValueKind::string;
            const auto text = input.asString()->view();
            result.stringValue = text.substr(0, config_.maxStringBytes);
            result.display = "\"";
            result.display += result.stringValue;
            result.display += "\"";
            result.truncated = text.size() > config_.maxStringBytes;
            snapshot_->truncated |= result.truncated;
        } else if (input.isTable() && input.asTable() != nullptr) {
            result.kind = DebugValueKind::table;
            result.display = "table";
            auto* table = input.asTable();
            for (const auto& item : seen_) {
                if (item.first == table) { result.reference = item.second; return result; }
            }
            if (depth >= config_.maxTableDepth || tableEntries_ >= config_.maxTableEntries) {
                result.truncated = true;
                snapshot_->truncated = true;
                return result;
            }
            const auto index = snapshot_->tables.size();
            const auto id = static_cast<luax::u32>(index + 1);
            seen_.emplace_back(table, id);
            snapshot_->tables.emplace_back(memory_.get());
            snapshot_->tables[index].id = id;
            result.reference = id;
            luax::core::Value key, nextKey, nextValue;
            try {
                while (table->next(key, nextKey, nextValue)) {
                    if (tableEntries_ >= config_.maxTableEntries) {
                        snapshot_->tables[index].truncated = true;
                        snapshot_->truncated = true;
                        break;
                    }
                    ++tableEntries_;
                    DebugTableEntry entry(memory_);
                    entry.key = value(nextKey, depth + 1);
                    entry.value = value(nextValue, depth + 1);
                    snapshot_->tables[index].entries.push_back(std::move(entry));
                    key = nextKey;
                }
            } catch (const DebugSnapshotLimit&) {
                snapshot_->tables[index].truncated = true;
                throw;
            }
        } else if (input.isFunction()) { result.kind = DebugValueKind::function; result.display = "function"; }
        else if (input.isThread()) { result.kind = DebugValueKind::thread; result.display = "thread"; }
        else if (input.isTaggedScalar()) {
            result.kind = DebugValueKind::tagged_scalar;
            const auto scalar = input.asTaggedScalar();
            char text[32];
            result.display = "tagged_scalar(";
            auto converted = std::to_chars(std::begin(text), std::end(text), scalar.type.id);
            result.display.append(text, converted.ptr);
            result.display += ":";
            converted = std::to_chars(std::begin(text), std::end(text), scalar.type.version);
            result.display.append(text, converted.ptr);
            result.display += ", 0x";
            converted = std::to_chars(std::begin(text), std::end(text), scalar.bits, 16);
            result.display.append(text, converted.ptr);
            result.display += ")";
        }
        else { result.kind = DebugValueKind::userdata; result.display = "userdata"; }
        return result;
    }
    const DebuggerConfig& config_;
    luax::core::LuaAllocator allocator_;
    luax::Ptr<DebuggerMemoryResource> memory_;
    luax::Ptr<DebugSnapshot> snapshot_;
    DebugVector<std::pair<const luax::core::Table*, luax::u32>> seen_;
    DebugVector<luax::core::Table*> environments_;
    luax::usize variables_ = 0;
    luax::usize tableEntries_ = 0;
};

struct DebugEvaluationError { ErrorCode code; luax::CharPtr message; };

/** 仅用于快照的小型表达式解析器，不能分配 VM 对象、调用函数或执行元方法。 */
class DebugExpression final {
public:
    DebugExpression(const DebugSnapshot& snapshot, const DebugFrame& frame, luax::StrView expression)
        : snapshot_(snapshot), frame_(frame), expression_(expression) {}
    DebugValue evaluate() {
        if (expression_.size() > 4096) fail(ErrorCode::resource_limit, "Debugger expression exceeds the byte limit");
        auto result = expression(0);
        space();
        if (offset_ != expression_.size()) fail(ErrorCode::invalid_argument, "Only read-only scalar expressions are supported");
        return result;
    }
private:
    [[noreturn]] static void fail(ErrorCode code, luax::CharPtr message) { throw DebugEvaluationError{code, message}; }
    void space() { while (offset_ < expression_.size() && (expression_[offset_] == ' ' || expression_[offset_] == '\t' || expression_[offset_] == '\r' || expression_[offset_] == '\n')) ++offset_; }
    bool consume(char token) {
        space();
        if (offset_ < expression_.size() && expression_[offset_] == token) { ++offset_; return true; }
        return false;
    }
    static bool identifierStart(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
    static bool identifierChar(char c) { return identifierStart(c) || (c >= '0' && c <= '9'); }
    luax::StrView identifier() {
        space();
        const auto begin = offset_;
        if (offset_ == expression_.size() || !identifierStart(expression_[offset_])) fail(ErrorCode::invalid_argument, "Expected a variable or member name");
        while (offset_ < expression_.size() && identifierChar(expression_[offset_])) ++offset_;
        return expression_.substr(begin, offset_ - begin);
    }
    DebugValue lookup(luax::StrView name) {
        for (const auto* scope : {&frame_.locals, &frame_.upvalues, &frame_.globals}) {
            for (auto i = scope->rbegin(); i != scope->rend(); ++i) if (i->name == name) return i->value;
        }
        fail(ErrorCode::symbol_not_found, "Variable is absent from this snapshot");
    }
    static bool equal(const DebugValue& left, const DebugValue& right) {
        if (left.kind == DebugValueKind::integer && right.kind == DebugValueKind::number)
            return std::isfinite(right.numberValue) && right.numberValue >= -0x1p63 && right.numberValue < 0x1p63 &&
                   std::trunc(right.numberValue) == right.numberValue && static_cast<luax::i64>(right.numberValue) == left.integerValue;
        if (right.kind == DebugValueKind::integer && left.kind == DebugValueKind::number) return equal(right, left);
        if (left.kind != right.kind || left.truncated || right.truncated) return false;
        switch (left.kind) {
        case DebugValueKind::nil: return true;
        case DebugValueKind::boolean: return left.booleanValue == right.booleanValue;
        case DebugValueKind::integer: return left.integerValue == right.integerValue;
        case DebugValueKind::number: return left.numberValue == right.numberValue;
        case DebugValueKind::string: return left.stringValue == right.stringValue;
        default: return false;
        }
    }
    DebugValue member(const DebugValue& table, const DebugValue& key) {
        if (table.kind != DebugValueKind::table) fail(ErrorCode::unsupported_value, "Member lookup requires a table");
        for (const auto& item : snapshot_.tables) {
            if (item.id != table.reference) continue;
            for (const auto& entry : item.entries) if (equal(entry.key, key)) return entry.value;
            if (item.truncated) fail(ErrorCode::resource_limit, "Table member is outside the captured snapshot");
            DebugValue nil(snapshot_.memoryOwner);
            nil.display = "nil";
            return nil;
        }
        fail(ErrorCode::resource_limit, "Table contents were not captured within snapshot limits");
    }
    DebugValue atom(luax::usize depth) {
        if (depth > 32 || ++work_ > 1024) fail(ErrorCode::resource_limit, "Debugger expression exceeds the work limit");
        space();
        if (offset_ == expression_.size()) fail(ErrorCode::invalid_argument, "Expected an expression");
        DebugValue result(snapshot_.memoryOwner);
        const char token = expression_[offset_];
        if (token == '(') {
            ++offset_;
            result = expression(depth + 1);
            if (!consume(')')) fail(ErrorCode::invalid_argument, "Expected closing parenthesis");
        } else if (token == '\'' || token == '"') {
            ++offset_;
            result.kind = DebugValueKind::string;
            bool closed = false;
            while (offset_ < expression_.size()) {
                char c = expression_[offset_++];
                if (c == token) { closed = true; break; }
                if (c == '\\') {
                    if (offset_ == expression_.size()) fail(ErrorCode::invalid_argument, "Unterminated string escape");
                    c = expression_[offset_++];
                    if (c == 'n') c = '\n'; else if (c == 't') c = '\t'; else if (c == 'r') c = '\r';
                    else if (c != '\\' && c != '\'' && c != '"') fail(ErrorCode::invalid_argument, "Unsupported string escape");
                }
                result.stringValue.push_back(c);
            }
            if (!closed) fail(ErrorCode::invalid_argument, "Unterminated string literal");
            result.display = "\"";
            result.display += result.stringValue;
            result.display += "\"";
        } else if ((token >= '0' && token <= '9') || token == '.') {
            const auto begin = offset_;
            bool floating = false;
            while (offset_ < expression_.size()) {
                const char c = expression_[offset_];
                if (c >= '0' && c <= '9') { ++offset_; continue; }
                if (c == '.' || c == 'e' || c == 'E') {
                    floating = true;
                    ++offset_;
                    if ((c == 'e' || c == 'E') && offset_ < expression_.size() &&
                        (expression_[offset_] == '+' || expression_[offset_] == '-')) ++offset_;
                    continue;
                }
                break;
            }
            const auto number = expression_.substr(begin, offset_ - begin);
            if (floating) {
                luax::f64 value = 0;
                const auto parsed = std::from_chars(number.data(), number.data() + number.size(), value);
                if (parsed.ec != std::errc{} || parsed.ptr != number.data() + number.size() || !std::isfinite(value))
                    fail(ErrorCode::invalid_argument, "Invalid number literal");
                setDebugNumber(result, value);
            } else {
                luax::i64 value = 0;
                const auto parsed = std::from_chars(number.data(), number.data() + number.size(), value);
                if (parsed.ec == std::errc::result_out_of_range) fail(ErrorCode::integer_overflow, "Integer literal overflows int64");
                if (parsed.ec != std::errc{} || parsed.ptr != number.data() + number.size()) fail(ErrorCode::invalid_argument, "Invalid integer literal");
                setDebugInteger(result, value);
            }
        } else {
            const auto name = identifier();
            if (name == "nil") result.display = "nil";
            else if (name == "true" || name == "false") {
                result.kind = DebugValueKind::boolean;
                result.booleanValue = name == "true";
                result.display = name;
            } else result = lookup(name);
        }
        for (;;) {
            if (consume('.')) {
                DebugValue key(snapshot_.memoryOwner);
                key.kind = DebugValueKind::string;
                key.stringValue = identifier();
                result = member(result, key);
            } else if (consume('[')) {
                auto key = expression(depth + 1);
                if (!consume(']')) fail(ErrorCode::invalid_argument, "Expected closing index bracket");
                result = member(result, key);
            } else break;
        }
        return result;
    }
    DebugValue unary(luax::usize depth) {
        if (depth > 32 || ++work_ > 1024) fail(ErrorCode::resource_limit, "Debugger expression exceeds the work limit");
        if (consume('+')) {
            auto result = unary(depth + 1);
            if (result.kind != DebugValueKind::integer && result.kind != DebugValueKind::number)
                fail(ErrorCode::unsupported_value, "Arithmetic requires scalar numbers");
            return result;
        }
        if (consume('-')) {
            // 保留唯一一个正数绝对值无法表示的 int64 字面量。
            space();
            constexpr luax::StrView minMagnitude = "9223372036854775808";
            if (expression_.substr(offset_).starts_with(minMagnitude) &&
                (offset_ + minMagnitude.size() == expression_.size() ||
                 (!identifierChar(expression_[offset_ + minMagnitude.size()]) &&
                  expression_[offset_ + minMagnitude.size()] != '.'))) {
                offset_ += minMagnitude.size();
                DebugValue result(snapshot_.memoryOwner);
                setDebugInteger(result, std::numeric_limits<luax::i64>::min());
                return result;
            }
            auto result = unary(depth + 1);
            if (result.kind == DebugValueKind::integer) {
                if (result.integerValue == std::numeric_limits<luax::i64>::min()) fail(ErrorCode::integer_overflow, "Integer negation overflows int64");
                setDebugInteger(result, -result.integerValue);
            } else if (result.kind == DebugValueKind::number) setDebugNumber(result, -result.numberValue);
            else fail(ErrorCode::unsupported_value, "Arithmetic requires scalar numbers");
            return result;
        }
        return atom(depth + 1);
    }
    static luax::f64 number(const DebugValue& value) {
        if (value.kind == DebugValueKind::number) return value.numberValue;
        if (value.kind == DebugValueKind::integer) {
            const auto result = static_cast<luax::f64>(value.integerValue);
            if (result < -0x1p63 || result >= 0x1p63 || static_cast<luax::i64>(result) != value.integerValue)
                fail(ErrorCode::precision_loss, "Integer cannot be represented exactly as a number");
            return result;
        }
        fail(ErrorCode::unsupported_value, "Arithmetic requires scalar numbers");
    }
    DebugValue arithmetic(DebugValue left, char operation, const DebugValue& right) {
        if (left.kind == DebugValueKind::integer && right.kind == DebugValueKind::integer && operation != '/') {
            const auto a = left.integerValue, b = right.integerValue;
            const auto min = std::numeric_limits<luax::i64>::min(), max = std::numeric_limits<luax::i64>::max();
            luax::i64 result = 0;
            if (operation == '+') {
                if ((b > 0 && a > max - b) || (b < 0 && a < min - b)) fail(ErrorCode::integer_overflow, "Integer addition overflows int64");
                result = a + b;
            } else if (operation == '-') {
                if ((b < 0 && a > max + b) || (b > 0 && a < min + b)) fail(ErrorCode::integer_overflow, "Integer subtraction overflows int64");
                result = a - b;
            } else if (operation == '*') {
                if ((a > 0 && ((b > 0 && a > max / b) || (b < 0 && b < min / a))) ||
                    (a < 0 && ((b > 0 && a < min / b) || (b < 0 && a < max / b))))
                    fail(ErrorCode::integer_overflow, "Integer multiplication overflows int64");
                result = a * b;
            } else {
                if (b == 0) fail(ErrorCode::division_by_zero, "Integer modulo by zero");
                result = a == min && b == -1 ? 0 : a % b;
                if (result != 0 && ((result < 0) != (b < 0))) result += b;
            }
            setDebugInteger(left, result);
        } else {
            const auto a = number(left), b = number(right);
            if ((operation == '/' || operation == '%') && b == 0) fail(ErrorCode::division_by_zero, "Division by zero");
            luax::f64 result = operation == '+' ? a + b : operation == '-' ? a - b : operation == '*' ? a * b :
                            operation == '/' ? a / b : a - std::floor(a / b) * b;
            if (!std::isfinite(result)) fail(ErrorCode::unsupported_value, "Non-finite arithmetic result");
            setDebugNumber(left, result);
        }
        return left;
    }
    DebugValue product(luax::usize depth) {
        auto result = unary(depth);
        for (;;) {
            space();
            if (offset_ == expression_.size() || (expression_[offset_] != '*' && expression_[offset_] != '/' && expression_[offset_] != '%')) break;
            const char operation = expression_[offset_++];
            result = arithmetic(std::move(result), operation, unary(depth));
        }
        return result;
    }
    DebugValue expression(luax::usize depth) {
        auto result = product(depth);
        for (;;) {
            space();
            if (offset_ == expression_.size() || (expression_[offset_] != '+' && expression_[offset_] != '-')) break;
            const char operation = expression_[offset_++];
            result = arithmetic(std::move(result), operation, product(depth));
        }
        return result;
    }
    const DebugSnapshot& snapshot_;
    const DebugFrame& frame_;
    luax::StrView expression_;
    luax::usize offset_ = 0;
    luax::usize work_ = 0;
};

struct RuntimeControl;

/** 适配 Runtime 所有权检查，不暴露其模块或 Isolate 存储。 */
class DebuggerOwner final {
public:
    DebuggerOwner(const luax::Ptr<RuntimeControl>& control, luax::u64 identity,
                  luax::u32 slot, luax::u32 generation) noexcept
        : control_(control), identity_(identity), slot_(slot), generation_(generation) {}
    [[nodiscard]] Status check() const;
    [[nodiscard]] Status checkIsolate(const luax::core::LuaState& isolate, const RuntimeControl& control) const;

private:
    luax::WPtr<RuntimeControl> control_;
    luax::u64 identity_;
    luax::u32 slot_, generation_;
};

class DebuggerState final {
public:
    struct Breakpoint {
        Breakpoint(luax::StrView name, luax::u32 number, std::pmr::memory_resource* resource)
            : source(name, resource), line(number) {}
        DebugString source;
        luax::u32 line;
    };

    DebuggerState(const luax::core::LuaAllocator& allocator, DebuggerConfig config, DebuggerOwner owner,
                  DebugInterruptHandle interrupt)
        : allocator_(allocator), config_(config), owner_(std::move(owner)), interrupt_(std::move(interrupt)),
          memory_(std::allocate_shared<DebuggerMemoryResource>(
              luax::core::LuaSnapshotStdAllocator<DebuggerMemoryResource>(&allocator_), allocator_)),
          breakpoints_(memory_.get()) {}

    [[nodiscard]] Status replaceBreakpoints(luax::StrView source, luax::Span<const luax::u32> lines) {
        if (auto status = owner_.check(); !status) return status;
        if (source.empty() || source.size() > config_.maxSourceBytes)
            return std::unexpected(Error(ErrorCode::invalid_argument, ErrorPhase::configuration,
                                             "Debugger source is empty or exceeds the source byte limit"));
        for (auto line : lines) if (line == 0)
            return std::unexpected(Error(ErrorCode::invalid_argument, ErrorPhase::configuration,
                                             "Debugger breakpoint lines must be positive"));
        auto normalized = normalizedDebugSource(source, memory_.get());
        DebugVector<Breakpoint> replacement(memory_.get());
        const auto retained = std::ranges::count_if(breakpoints_, [&](const auto& item) { return item.source != normalized; });
        if (lines.size() > config_.maxBreakpoints - static_cast<luax::usize>(retained))
            return std::unexpected(Error(ErrorCode::resource_limit, ErrorPhase::configuration,
                                             "Debugger breakpoint count limit exceeded"));
        replacement.reserve(static_cast<luax::usize>(retained) + lines.size());
        for (const auto& item : breakpoints_) if (item.source != normalized)
            replacement.emplace_back(item.source, item.line, memory_.get());
        for (auto line : lines) {
            if (std::ranges::none_of(replacement, [&](const auto& item) { return item.source == normalized && item.line == line; }))
                replacement.emplace_back(normalized, line, memory_.get());
        }
        breakpoints_.swap(replacement);
        return {};
    }
    [[nodiscard]] Status setHandler(Debugger::PauseHandler handler) {
        if (auto status = owner_.check(); !status) return status;
        if (handlerActive_)
            return std::unexpected(Error(ErrorCode::invalid_state, ErrorPhase::configuration,
                                             "Debugger cannot replace its handler while that handler is running"));
        handler_ = std::move(handler);
        return {};
    }
    void requestPause() noexcept {
        interrupt_.requestInterrupt();
    }
    [[nodiscard]] Status begin(luax::core::LuaState& isolate, const RuntimeControl& control) {
        if (auto status = owner_.checkIsolate(isolate, control); !status) return status;
        if (active_ || !handler_)
            return std::unexpected(Error(ErrorCode::invalid_state, ErrorPhase::execution,
                                             "Debugger is already executing or has no pause handler"));
        active_ = true;
        entryPending_ = config_.stopOnEntry;
        suppressNextInstruction_ = false;
        action_ = DebugResumeAction::continue_execution;
        previous_ = {};
        return {};
    }
    void end() noexcept { active_ = false; }
    [[nodiscard]] Result<SafepointAction> onSafepoint(luax::core::LuaState& main, luax::core::ExecutionSafepointKind kind) {
        if (kind == luax::core::ExecutionSafepointKind::DebugInterrupt) pausePending_ = true;
        const auto location = currentDebugLocation(main);
        if (location.proto == nullptr) return SafepointAction::continue_execution;
        const bool instruction = kind == luax::core::ExecutionSafepointKind::Instruction;
        const bool changed = previous_.state != location.state || previous_.frame != location.frame ||
                             previous_.proto != location.proto || previous_.line != location.line ||
                             location.pc <= previous_.pc;
        luax::Opt<DebugStopReason> reason;
        if (pausePending_) { reason = DebugStopReason::pause; pausePending_ = false; }
        else if (instruction && entryPending_) reason = DebugStopReason::entry;
        else if (instruction && changed) {
            bool breakpoint = false;
            if (location.line > 0 && location.proto->getSource() != nullptr && !breakpoints_.empty()) {
                const auto source = normalizedDebugSource(location.proto->getSource()->view(), memory_.get());
                breakpoint = std::ranges::any_of(breakpoints_, [&](const auto& item) {
                    return item.line == static_cast<luax::u32>(location.line) && item.source == source;
                });
            }
            if (breakpoint) reason = DebugStopReason::breakpoint;
            else if (action_ == DebugResumeAction::step_in ||
                     (action_ == DebugResumeAction::step_over && location.state == origin_.state && location.frame <= origin_.frame) ||
                     (action_ == DebugResumeAction::step_out && location.state == origin_.state && location.frame < origin_.frame))
                reason = DebugStopReason::step;
        }
        if (instruction) previous_ = location;
        if (!reason) return SafepointAction::continue_execution;
        entryPending_ = false;
        DebugSnapshotBuilder builder(allocator_, config_);
        struct HandlerScope {
            bool& active;
            explicit HandlerScope(bool& value) : active(value) { active = true; }
            ~HandlerScope() { active = false; }
        } handlerScope(handlerActive_);
        auto response = handler_(DebugPause{*reason, builder.capture(main)});
        if (!response) return std::unexpected(std::move(response).error());
        action_ = *response;
        origin_ = location;
        previous_ = location;
        // 中断回调返回后，不要在同一条指令上重复暂停。
        suppressNextInstruction_ = !instruction;
        return action_ == DebugResumeAction::cancel_execution ? SafepointAction::cancel_execution
                                                             : SafepointAction::continue_execution;
    }
    [[nodiscard]] Result<SafepointAction> notify(luax::core::LuaState& main, luax::core::ExecutionSafepointKind kind) {
        if (suppressNextInstruction_ && kind == luax::core::ExecutionSafepointKind::Instruction) {
            suppressNextInstruction_ = false;
            const auto location = currentDebugLocation(main);
            if (location.state == previous_.state && location.frame == previous_.frame &&
                location.proto == previous_.proto && location.pc == previous_.pc)
                return SafepointAction::continue_execution;
        }
        return onSafepoint(main, kind);
    }

private:
    luax::core::LuaAllocator allocator_;
    DebuggerConfig config_;
    DebuggerOwner owner_;
    DebugInterruptHandle interrupt_;
    luax::Ptr<DebuggerMemoryResource> memory_;
    DebugVector<Breakpoint> breakpoints_;
    Debugger::PauseHandler handler_;
    bool pausePending_ = false;
    bool active_ = false;
    bool handlerActive_ = false;
    bool entryPending_ = false;
    bool suppressNextInstruction_ = false;
    DebugResumeAction action_ = DebugResumeAction::continue_execution;
    DebugLocation previous_, origin_;
};

} // 命名空间 luax::detail
