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

/** Owns the category-aware allocator even when a snapshot outlives its Runtime. */
class DebuggerMemoryResource final : public std::pmr::memory_resource {
public:
    explicit DebuggerMemoryResource(Lua::LuaAllocator allocator,
                                    std::size_t limit = std::numeric_limits<std::size_t>::max()) noexcept
        : allocator_(std::move(allocator)), limit_(limit) {}
    [[nodiscard]] const Lua::LuaAllocator& allocator() const noexcept { return allocator_; }
    [[nodiscard]] bool isOwnerThread() const noexcept { return owner_ == std::this_thread::get_id(); }
private:
    void* do_allocate(std::size_t bytes, std::size_t alignment) override {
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
    void do_deallocate(void* pointer, std::size_t bytes, std::size_t alignment) override {
        allocator_.deallocate(pointer, bytes, alignment);
        liveBytes_.fetch_sub(bytes, std::memory_order_relaxed);
    }
    bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override { return this == &other; }
    Lua::LuaAllocator allocator_;
    std::thread::id owner_ = std::this_thread::get_id();
    std::size_t limit_;
    std::atomic<std::size_t> liveBytes_{0};
};

inline DebugString normalizedDebugSource(std::string_view source, std::pmr::memory_resource* memory) {
    if (source.starts_with('@')) source.remove_prefix(1);
    DebugString output(memory);
    output.reserve(source.size());
    const bool windowsPath = source.size() > 1 && source[1] == ':';
    for (char c : source) {
        if (c == '\\') c = '/';
        if (windowsPath && c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (c != '/' || output.empty() || output.back() != '/') output.push_back(c);
    }
    // Lexically remove dot segments without opening files or allocating outside Debugger.
    for (std::size_t offset = 0; offset < output.size();) {
        const auto end = output.find('/', offset);
        const auto size = (end == DebugString::npos ? output.size() : end) - offset;
        if (size == 1 && output[offset] == '.') {
            output.erase(offset, size + (end != DebugString::npos ? 1 : 0));
            continue;
        }
        if (size == 2 && output[offset] == '.' && output[offset + 1] == '.' && offset > 0) {
            const auto preceding = offset > 1 ? output.rfind('/', offset - 2) : DebugString::npos;
            const auto start = preceding == DebugString::npos ? 0 : preceding + 1;
            const auto previous = std::string_view(output).substr(start, offset - start - 1);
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

inline void setDebugInteger(DebugValue& value, std::int64_t integer) {
    value.kind = DebugValueKind::integer;
    value.integerValue = integer;
    char text[32];
    const auto result = std::to_chars(std::begin(text), std::end(text), integer);
    value.display.assign(text, result.ptr);
}
inline void setDebugNumber(DebugValue& value, double number) {
    value.kind = DebugValueKind::number;
    value.numberValue = number;
    char text[64];
    const auto result = std::to_chars(std::begin(text), std::end(text), number, std::chars_format::general,
                                    std::numeric_limits<double>::max_digits10);
    if (result.ec == std::errc{}) value.display.assign(text, result.ptr);
    else value.display = "number";
}

struct DebugLocation {
    Lua::LuaState* state = nullptr;
    Lua::Function* function = nullptr;
    Lua::Proto* proto = nullptr;
    std::size_t frame = 0;
    std::size_t pc = 0;
    std::int32_t line = 0;
};

inline Lua::LuaState& activeDebugState(Lua::LuaState& main) noexcept {
    const auto* running = main.getGlobalState().getRunningThread();
    return running != nullptr && running->getLuaState() != nullptr ? *running->getLuaState() : main;
}

inline DebugLocation currentDebugLocation(Lua::LuaState& main) noexcept {
    Lua::LuaState& state = activeDebugState(main);
    const auto& stack = state.getStack();
    auto& frames = state.getCallStack();
    for (std::size_t i = state.getCurrentCI() + 1; i-- > 0;) {
        const auto& frame = frames[i];
        if (frame.func >= stack.size() || !stack[frame.func].isFunction()) continue;
        auto* function = stack[frame.func].asFunction();
        auto* proto = function != nullptr ? function->getProto() : nullptr;
        if (proto == nullptr) continue;
        const auto code = proto->getInstructionSpan();
        if (code.empty()) continue;
        std::size_t pc = frame.savedpc != nullptr ? static_cast<std::size_t>(frame.savedpc - code.data()) : 0;
        if (i != state.getCurrentCI() && pc > 0) --pc;
        pc = std::min(pc, code.size() - 1);
        return {&state, function, proto, i, pc, proto->getLine(pc)};
    }
    return {};
}

class DebugSnapshotBuilder final {
public:
    DebugSnapshotBuilder(const Lua::LuaAllocator& allocator, const DebuggerConfig& config)
        : config_(config), allocator_(allocator), memory_(std::allocate_shared<DebuggerMemoryResource>(
              Lua::LuaSnapshotStdAllocator<DebuggerMemoryResource>(&allocator), allocator, config.maxSnapshotBytes)),
          snapshot_(std::allocate_shared<DebugSnapshot>(Lua::LuaSnapshotStdAllocator<DebugSnapshot>(&allocator), memory_)),
          seen_(memory_.get()), environments_(memory_.get()) {}

    [[nodiscard]] std::shared_ptr<const DebugSnapshot> capture(Lua::LuaState& main) {
        Lua::LuaState& state = activeDebugState(main);
        auto& stack = state.getStack();
        auto& calls = state.getCallStack();
        try {
            for (std::size_t i = state.getCurrentCI() + 1; i-- > 0;) {
                const auto& call = calls[i];
                if (call.func >= stack.size() || !stack[call.func].isFunction()) continue;
                Lua::Function* function = stack[call.func].asFunction();
                if (function == nullptr) continue;
                if (snapshot_->frames.size() >= config_.maxFrames) { snapshot_->truncated = true; break; }
                DebugFrame frame(memory_.get());
                frame.id = static_cast<std::uint32_t>(snapshot_->frames.size() + 1);
                Lua::Proto* proto = function->getProto();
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
                                  ? static_cast<std::size_t>(call.savedpc - code.data()) : 0;
                    if (i != state.getCurrentCI() && pc > 0) --pc;
                    if (!code.empty()) pc = std::min(pc, code.size() - 1);
                    const auto line = proto->getLine(pc);
                    frame.line = line > 0 ? static_cast<std::uint32_t>(line) : 0;
                    for (std::size_t local = 0; local < proto->getLocVarCount(); ++local) {
                        const auto& info = proto->getLocVar(local);
                        if (info.reg < 0 || info.startpc > static_cast<std::int32_t>(pc) ||
                            info.endpc <= static_cast<std::int32_t>(pc) || info.varname == nullptr) continue;
                        const auto index = call.base + static_cast<std::size_t>(info.reg);
                        if (index < stack.size()) addVariable(frame.locals, info.varname->view(), stack[index]);
                    }
                    for (std::size_t upvalue = 0; upvalue < function->getUpvalueCount(); ++upvalue) {
                        const auto* value = function->getUpvalue(upvalue);
                        if (value == nullptr) continue;
                        const auto* name = upvalue < proto->getUpvalueNameCount() ? proto->getUpvalueName(upvalue) : nullptr;
                        addVariable(frame.upvalues, name != nullptr ? name->view() : std::string_view("upvalue"),
                                    value->getValue(stack));
                    }
                }
                snapshot_->frames.push_back(std::move(frame));
                environments_.push_back(function->getEnv());
            }
            // Locals and upvalues take priority over the potentially larger environment.
            for (std::size_t i = 0; i < snapshot_->frames.size(); ++i) {
                auto* environment = environments_[i];
                if (environment == nullptr) continue;
                Lua::Value key, nextKey, nextValue;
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
    void addVariable(DebugVector<DebugVariable>& output, std::string_view name, const Lua::Value& input) {
        if (variables_ >= config_.maxVariables) { snapshot_->truncated = true; return; }
        // Truncating a binding name could make snapshot evaluation resolve an unrelated identifier.
        if (name.size() > config_.maxStringBytes) { snapshot_->truncated = true; return; }
        DebugVariable variable(memory_);
        variable.name.assign(name);
        variable.value = value(input, 0);
        output.push_back(std::move(variable));
        ++variables_;
    }
    DebugValue value(const Lua::Value& input, std::size_t depth) {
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
            const auto id = static_cast<std::uint32_t>(index + 1);
            seen_.emplace_back(table, id);
            snapshot_->tables.emplace_back(memory_.get());
            snapshot_->tables[index].id = id;
            result.reference = id;
            Lua::Value key, nextKey, nextValue;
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
    Lua::LuaAllocator allocator_;
    std::shared_ptr<DebuggerMemoryResource> memory_;
    std::shared_ptr<DebugSnapshot> snapshot_;
    DebugVector<std::pair<const Lua::Table*, std::uint32_t>> seen_;
    DebugVector<Lua::Table*> environments_;
    std::size_t variables_ = 0;
    std::size_t tableEntries_ = 0;
};

struct DebugEvaluationError { ErrorCode code; const char* message; };

/** A small snapshot-only expression parser: it cannot allocate VM objects, invoke functions, or run metamethods. */
class DebugExpression final {
public:
    DebugExpression(const DebugSnapshot& snapshot, const DebugFrame& frame, std::string_view expression)
        : snapshot_(snapshot), frame_(frame), expression_(expression) {}
    DebugValue evaluate() {
        if (expression_.size() > 4096) fail(ErrorCode::resource_limit, "Debugger expression exceeds the byte limit");
        auto result = expression(0);
        space();
        if (offset_ != expression_.size()) fail(ErrorCode::invalid_argument, "Only read-only scalar expressions are supported");
        return result;
    }
private:
    [[noreturn]] static void fail(ErrorCode code, const char* message) { throw DebugEvaluationError{code, message}; }
    void space() { while (offset_ < expression_.size() && (expression_[offset_] == ' ' || expression_[offset_] == '\t' || expression_[offset_] == '\r' || expression_[offset_] == '\n')) ++offset_; }
    bool consume(char token) {
        space();
        if (offset_ < expression_.size() && expression_[offset_] == token) { ++offset_; return true; }
        return false;
    }
    static bool identifierStart(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
    static bool identifierChar(char c) { return identifierStart(c) || (c >= '0' && c <= '9'); }
    std::string_view identifier() {
        space();
        const auto begin = offset_;
        if (offset_ == expression_.size() || !identifierStart(expression_[offset_])) fail(ErrorCode::invalid_argument, "Expected a variable or member name");
        while (offset_ < expression_.size() && identifierChar(expression_[offset_])) ++offset_;
        return expression_.substr(begin, offset_ - begin);
    }
    DebugValue lookup(std::string_view name) {
        for (const auto* scope : {&frame_.locals, &frame_.upvalues, &frame_.globals}) {
            for (auto i = scope->rbegin(); i != scope->rend(); ++i) if (i->name == name) return i->value;
        }
        fail(ErrorCode::symbol_not_found, "Variable is absent from this snapshot");
    }
    static bool equal(const DebugValue& left, const DebugValue& right) {
        if (left.kind == DebugValueKind::integer && right.kind == DebugValueKind::number)
            return std::isfinite(right.numberValue) && right.numberValue >= -0x1p63 && right.numberValue < 0x1p63 &&
                   std::trunc(right.numberValue) == right.numberValue && static_cast<std::int64_t>(right.numberValue) == left.integerValue;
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
    DebugValue atom(std::size_t depth) {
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
                double value = 0;
                const auto parsed = std::from_chars(number.data(), number.data() + number.size(), value);
                if (parsed.ec != std::errc{} || parsed.ptr != number.data() + number.size() || !std::isfinite(value))
                    fail(ErrorCode::invalid_argument, "Invalid number literal");
                setDebugNumber(result, value);
            } else {
                std::int64_t value = 0;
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
    DebugValue unary(std::size_t depth) {
        if (depth > 32 || ++work_ > 1024) fail(ErrorCode::resource_limit, "Debugger expression exceeds the work limit");
        if (consume('+')) {
            auto result = unary(depth + 1);
            if (result.kind != DebugValueKind::integer && result.kind != DebugValueKind::number)
                fail(ErrorCode::unsupported_value, "Arithmetic requires scalar numbers");
            return result;
        }
        if (consume('-')) {
            // Preserve the one int64 literal whose positive magnitude is not representable.
            space();
            constexpr std::string_view minMagnitude = "9223372036854775808";
            if (expression_.substr(offset_).starts_with(minMagnitude) &&
                (offset_ + minMagnitude.size() == expression_.size() ||
                 (!identifierChar(expression_[offset_ + minMagnitude.size()]) &&
                  expression_[offset_ + minMagnitude.size()] != '.'))) {
                offset_ += minMagnitude.size();
                DebugValue result(snapshot_.memoryOwner);
                setDebugInteger(result, std::numeric_limits<std::int64_t>::min());
                return result;
            }
            auto result = unary(depth + 1);
            if (result.kind == DebugValueKind::integer) {
                if (result.integerValue == std::numeric_limits<std::int64_t>::min()) fail(ErrorCode::integer_overflow, "Integer negation overflows int64");
                setDebugInteger(result, -result.integerValue);
            } else if (result.kind == DebugValueKind::number) setDebugNumber(result, -result.numberValue);
            else fail(ErrorCode::unsupported_value, "Arithmetic requires scalar numbers");
            return result;
        }
        return atom(depth + 1);
    }
    static double number(const DebugValue& value) {
        if (value.kind == DebugValueKind::number) return value.numberValue;
        if (value.kind == DebugValueKind::integer) {
            const auto result = static_cast<double>(value.integerValue);
            if (result < -0x1p63 || result >= 0x1p63 || static_cast<std::int64_t>(result) != value.integerValue)
                fail(ErrorCode::precision_loss, "Integer cannot be represented exactly as a number");
            return result;
        }
        fail(ErrorCode::unsupported_value, "Arithmetic requires scalar numbers");
    }
    DebugValue arithmetic(DebugValue left, char operation, const DebugValue& right) {
        if (left.kind == DebugValueKind::integer && right.kind == DebugValueKind::integer && operation != '/') {
            const auto a = left.integerValue, b = right.integerValue;
            const auto min = std::numeric_limits<std::int64_t>::min(), max = std::numeric_limits<std::int64_t>::max();
            std::int64_t result = 0;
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
            double result = operation == '+' ? a + b : operation == '-' ? a - b : operation == '*' ? a * b :
                            operation == '/' ? a / b : a - std::floor(a / b) * b;
            if (!std::isfinite(result)) fail(ErrorCode::unsupported_value, "Non-finite arithmetic result");
            setDebugNumber(left, result);
        }
        return left;
    }
    DebugValue product(std::size_t depth) {
        auto result = unary(depth);
        for (;;) {
            space();
            if (offset_ == expression_.size() || (expression_[offset_] != '*' && expression_[offset_] != '/' && expression_[offset_] != '%')) break;
            const char operation = expression_[offset_++];
            result = arithmetic(std::move(result), operation, unary(depth));
        }
        return result;
    }
    DebugValue expression(std::size_t depth) {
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
    std::string_view expression_;
    std::size_t offset_ = 0;
    std::size_t work_ = 0;
};

struct RuntimeControl;

/** Adapts Runtime ownership checks without exposing its module or Isolate storage. */
class DebuggerOwner final {
public:
    DebuggerOwner(const std::shared_ptr<RuntimeControl>& control, std::uint64_t identity,
                  std::uint32_t slot, std::uint32_t generation) noexcept
        : control_(control), identity_(identity), slot_(slot), generation_(generation) {}
    [[nodiscard]] Status check() const;
    [[nodiscard]] Status checkIsolate(const Lua::LuaState& isolate, const RuntimeControl& control) const;

private:
    std::weak_ptr<RuntimeControl> control_;
    std::uint64_t identity_;
    std::uint32_t slot_, generation_;
};

class DebuggerState final {
public:
    struct Breakpoint {
        Breakpoint(std::string_view name, std::uint32_t number, std::pmr::memory_resource* resource)
            : source(name, resource), line(number) {}
        DebugString source;
        std::uint32_t line;
    };

    DebuggerState(const Lua::LuaAllocator& allocator, DebuggerConfig config, DebuggerOwner owner,
                  DebugInterruptHandle interrupt)
        : allocator_(allocator), config_(config), owner_(std::move(owner)), interrupt_(std::move(interrupt)),
          memory_(std::allocate_shared<DebuggerMemoryResource>(
              Lua::LuaSnapshotStdAllocator<DebuggerMemoryResource>(&allocator_), allocator_)),
          breakpoints_(memory_.get()) {}

    [[nodiscard]] Status replaceBreakpoints(std::string_view source, std::span<const std::uint32_t> lines) {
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
        if (lines.size() > config_.maxBreakpoints - static_cast<std::size_t>(retained))
            return std::unexpected(Error(ErrorCode::resource_limit, ErrorPhase::configuration,
                                             "Debugger breakpoint count limit exceeded"));
        replacement.reserve(static_cast<std::size_t>(retained) + lines.size());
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
    [[nodiscard]] Status begin(Lua::LuaState& isolate, const RuntimeControl& control) {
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
    [[nodiscard]] Result<SafepointAction> onSafepoint(Lua::LuaState& main, Lua::ExecutionSafepointKind kind) {
        if (kind == Lua::ExecutionSafepointKind::DebugInterrupt) pausePending_ = true;
        const auto location = currentDebugLocation(main);
        if (location.proto == nullptr) return SafepointAction::continue_execution;
        const bool instruction = kind == Lua::ExecutionSafepointKind::Instruction;
        const bool changed = previous_.state != location.state || previous_.frame != location.frame ||
                             previous_.proto != location.proto || previous_.line != location.line ||
                             location.pc <= previous_.pc;
        std::optional<DebugStopReason> reason;
        if (pausePending_) { reason = DebugStopReason::pause; pausePending_ = false; }
        else if (instruction && entryPending_) reason = DebugStopReason::entry;
        else if (instruction && changed) {
            bool breakpoint = false;
            if (location.line > 0 && location.proto->getSource() != nullptr && !breakpoints_.empty()) {
                const auto source = normalizedDebugSource(location.proto->getSource()->view(), memory_.get());
                breakpoint = std::ranges::any_of(breakpoints_, [&](const auto& item) {
                    return item.line == static_cast<std::uint32_t>(location.line) && item.source == source;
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
        // Do not stop twice at the same instruction after an interrupt callback returns.
        suppressNextInstruction_ = !instruction;
        return action_ == DebugResumeAction::cancel_execution ? SafepointAction::cancel_execution
                                                             : SafepointAction::continue_execution;
    }
    [[nodiscard]] Result<SafepointAction> notify(Lua::LuaState& main, Lua::ExecutionSafepointKind kind) {
        if (suppressNextInstruction_ && kind == Lua::ExecutionSafepointKind::Instruction) {
            suppressNextInstruction_ = false;
            const auto location = currentDebugLocation(main);
            if (location.state == previous_.state && location.frame == previous_.frame &&
                location.proto == previous_.proto && location.pc == previous_.pc)
                return SafepointAction::continue_execution;
        }
        return onSafepoint(main, kind);
    }

private:
    Lua::LuaAllocator allocator_;
    DebuggerConfig config_;
    DebuggerOwner owner_;
    DebugInterruptHandle interrupt_;
    std::shared_ptr<DebuggerMemoryResource> memory_;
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

} // namespace luax::detail
