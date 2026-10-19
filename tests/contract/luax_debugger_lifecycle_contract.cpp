/**
 * @file luax_debugger_lifecycle_contract.cpp
 * @brief 公开 SDK 调试器行为、所有权、失败恢复及快照生命周期合同。
 */

#include <luax/Debugger.hpp>
#include <luax/Runtime.hpp>

#include <array>
#include <atomic>
#include <bit>
#include <cfenv>
#include <clocale>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <memory_resource>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>

namespace {
[[noreturn]] void fail(std::string_view message) {
    std::cerr << "Luax debugger contract: " << message << '\n';
    std::exit(1);
}
void require(bool condition, std::string_view message) {
    if (!condition)
        fail(message);
}

constexpr std::string_view fixture = R"lua(local exact = 9007199254740993
local captured = 5
local record = {count = 2, label = "hello"}

local function inner(n)
    local doubled = n * 2
    local answer = doubled + captured
    return answer
end

local function outer(n)
    local result = inner(n)
    result = result + 1
    return result
end

local result = outer(record.count)
record.count = result
return result
)lua";

struct Engine {
    std::unique_ptr<luax::Runtime> runtime;
    luax::Isolate isolate;
    luax::ModuleHandle module;

    explicit Engine(std::string_view source = fixture, luax::RuntimeConfig config = {}) {
        auto createdRuntime = luax::Runtime::create(std::move(config));
        require(createdRuntime.has_value(), "runtime creation");
        runtime = std::move(*createdRuntime);
        auto createdIsolate = runtime->createIsolate();
        require(createdIsolate.has_value(), "isolate creation");
        isolate = *createdIsolate;
        auto compiled = isolate.compile(source, "@contract.lua");
        if (!compiled)
            fail(compiled.error().message());
        module = *compiled;
    }

    void close() {
        require(isolate.close().has_value(), "close isolate");
        require(runtime->shutdown().has_value(), "shutdown runtime");
    }
};

const luax::DebugFrame& top(const luax::DebugPause& pause) {
    require(pause.snapshot && !pause.snapshot->frames.empty(), "pause owns a nonempty snapshot");
    return pause.snapshot->frames.front();
}

void expectInteger(const luax::DebugSnapshot& snapshot, std::uint32_t frame,
                   std::string_view expression, std::int64_t expected) {
    auto value = luax::Debugger::evaluate(snapshot, frame, expression);
    if (!value)
        fail(value.error().message());
    require(value->kind == luax::DebugValueKind::integer, "evaluation preserves integer kind");
    require(value->integerValue == expected, "evaluation preserves exact integer payload");
    require(std::string_view(value->display) == std::to_string(expected), "evaluation preserves exact integer display");
}

void expectFloatingLiterals(const luax::DebugSnapshot& snapshot, std::uint32_t frame) {
    const auto exact = [&](std::string_view expression, std::uint64_t bits) {
        auto value = luax::Debugger::evaluate(snapshot, frame, expression);
        require(value && value->kind == luax::DebugValueKind::number &&
                    std::bit_cast<std::uint64_t>(value->numberValue) == bits,
                "debugger floating literal preserves exact binary64 payload");
    };
    const int originalRounding = std::fegetround();
    require(originalRounding != -1 && std::fesetround(FE_UPWARD) == 0, "set debugger host rounding mode");
    exact("0.1", 0x3fb999999999999aULL);
    exact("-0.0", 0x8000000000000000ULL);
    exact("5e-324", 0x0000000000000001ULL);
    exact("1.00000000000000011102230246251565404236316680908203125", 0x3ff0000000000000ULL);
    for (std::string_view expression : {"1.2.3", "1e+", ".", "1e400", "1e-400"}) {
        auto value = luax::Debugger::evaluate(snapshot, frame, expression);
        require(!value && value.error().code() == luax::ErrorCode::invalid_argument,
                "debugger rejects malformed and out-of-range floating literals");
    }
    require(std::fegetround() == FE_UPWARD, "debugger restores host rounding mode");
    require(std::fesetround(originalRounding) == 0, "restore debugger host rounding mode");
    const std::string originalLocale = std::setlocale(LC_NUMERIC, nullptr);
    for (const char* name : {"de_DE.UTF-8", "fr_FR.UTF-8", "German_Germany.1252"}) {
        if (std::setlocale(LC_NUMERIC, name) == nullptr)
            continue;
        require(std::localeconv()->decimal_point[0] == ',', "selected debugger comma-decimal locale");
        exact("1.25", 0x3ff4000000000000ULL);
        exact(".5", 0x3fe0000000000000ULL);
        break;
    }
    require(std::setlocale(LC_NUMERIC, originalLocale.c_str()) != nullptr, "restore debugger numeric locale");
}

void breakpointStepOverAndOwnedValues() {
    Engine engine;
    auto debugger = luax::Debugger::create(engine.isolate);
    require(debugger.has_value(), "debugger creation");
    const std::array<std::uint32_t, 1> lines{17};
    require(debugger->setBreakpoints("contract.lua", lines).has_value(), "source breakpoint registration");
    std::shared_ptr<const luax::DebugSnapshot> retained;
    unsigned pauses = 0;
    require(debugger->setPauseHandler([&](const luax::DebugPause& pause) -> luax::Result<luax::DebugResumeAction> {
        const auto& frame = top(pause);
        require(frame.source.ends_with("contract.lua"), "snapshot retains source identity");
        require(frame.id != 0, "frame IDs are positive");
        if (pauses++ == 0) {
            require(pause.reason == luax::DebugStopReason::breakpoint && frame.line == 17,
                    "break before call executes");
            retained = pause.snapshot;
            expectInteger(*pause.snapshot, frame.id, "exact", 9007199254740993LL);
            expectInteger(*pause.snapshot, frame.id, "exact + 2", 9007199254740995LL);
            expectInteger(*pause.snapshot, frame.id, "9223372036854775807", 9223372036854775807LL);
            expectInteger(*pause.snapshot, frame.id, "-9223372036854775808", (-9223372036854775807LL - 1));
            for (auto expression : {"9223372036854775807 + 1", "-9223372036854775808 - 1", "-9223372036854775808 * -1"}) {
                auto overflow = luax::Debugger::evaluate(*pause.snapshot, frame.id, expression);
                require(!overflow && overflow.error().code() == luax::ErrorCode::integer_overflow,
                        "integer expression overflow classified without undefined behavior");
            }
            auto precision = luax::Debugger::evaluate(*pause.snapshot, frame.id, "exact + 1.0");
            require(!precision && precision.error().code() == luax::ErrorCode::precision_loss,
                    "mixed arithmetic rejects precision loss");
            auto zero = luax::Debugger::evaluate(*pause.snapshot, frame.id, "1 / 0");
            require(!zero && zero.error().code() == luax::ErrorCode::division_by_zero, "zero division classified");
            auto nested = luax::Debugger::evaluate(*pause.snapshot, frame.id, std::string(100, '(') + "1" + std::string(100, ')'));
            require(!nested && nested.error().code() == luax::ErrorCode::resource_limit, "evaluation nesting bound");
            expectInteger(*pause.snapshot, frame.id, "record.count", 2);
            expectInteger(*pause.snapshot, frame.id, "record['count']", 2);
            auto record = luax::Debugger::evaluate(*pause.snapshot, frame.id, "record");
            require(record && record->kind == luax::DebugValueKind::table && record->reference > 0,
                    "table values use snapshot references");
            bool foundTable = false;
            for (const auto& table : pause.snapshot->tables) {
                if (table.id == record->reference) {
                    foundTable = true;
                    require(table.entries.size() == 2, "table snapshot contains fields");
                }
            }
            require(foundTable, "snapshot owns referenced table");
            for (auto expression : {"record.count = 100", "outer(2)", "print('changed')", "unknown", "exact +"})
                require(!luax::Debugger::evaluate(*pause.snapshot, frame.id, expression),
                        "readonly evaluation rejects mutation, calls, missing names, and malformed expressions");
            require(!luax::Debugger::evaluate(*pause.snapshot, 99999, "exact"), "unknown frame rejected");
            expectInteger(*pause.snapshot, frame.id, "record.count", 2);
            return luax::DebugResumeAction::step_over;
        }
        require(pauses == 2 && pause.reason == luax::DebugStopReason::step && frame.line == 18,
                "step over skips callee and stops in caller");
        expectInteger(*pause.snapshot, frame.id, "result", 10);
        expectInteger(*retained, retained->frames.front().id, "record.count", 2);
        return luax::DebugResumeAction::continue_execution;
    }).has_value(), "pause handler installation");
    luax::ExecutionOptions options;
    options.debugger = &*debugger;
    auto result = engine.isolate.call(engine.module, {}, std::move(options));
    require(result && result->values.size() == 1 && result->values[0].integerIf() &&
                *result->values[0].integerIf() == 10, "debugging preserves program result");
    require(pauses == 2, "expected breakpoint and step count");
    engine.close();
    expectInteger(*retained, retained->frames.front().id, "exact", 9007199254740993LL);
    expectInteger(*retained, retained->frames.front().id, "record.count", 2);
    expectFloatingLiterals(*retained, retained->frames.front().id);
    bool foreignEvaluationRejected = false;
    std::thread evaluator([&] {
        auto result = luax::Debugger::evaluate(*retained, retained->frames.front().id, "exact");
        foreignEvaluationRejected = !result && result.error().code() == luax::ErrorCode::wrong_thread;
    });
    evaluator.join();
    require(foreignEvaluationRejected, "snapshot evaluation enforces its allocator owner thread");
    debugger->requestPause();
    require(!debugger->setBreakpoints("contract.lua", lines), "closed isolate rejects breakpoint changes");
}

void stepInOutAndLexicalValues() {
    Engine engine;
    auto debugger = luax::Debugger::create(engine.isolate);
    require(debugger.has_value(), "stepping debugger creation");
    const std::array<std::uint32_t, 1> lines{12};
    require(debugger->setBreakpoints("@contract.lua", lines).has_value(), "chunk-style source registration");
    unsigned pauses = 0;
    std::size_t outerDepth = 0;
    require(debugger->setPauseHandler([&](const luax::DebugPause& pause) -> luax::Result<luax::DebugResumeAction> {
        const auto& frame = top(pause);
        switch (pauses++) {
        case 0:
            require(pause.reason == luax::DebugStopReason::breakpoint && frame.line == 12, "pause at outer call");
            outerDepth = pause.snapshot->frames.size();
            require(outerDepth >= 2, "callee snapshot includes caller");
            expectInteger(*pause.snapshot, frame.id, "n", 2);
            return luax::DebugResumeAction::step_in;
        case 1:
            require(pause.reason == luax::DebugStopReason::step && frame.line == 6, "step into first callee line");
            require(pause.snapshot->frames.size() == outerDepth + 1, "step in adds callee frame");
            expectInteger(*pause.snapshot, frame.id, "n", 2);
            expectInteger(*pause.snapshot, pause.snapshot->frames[1].id, "n", 2);
            expectInteger(*pause.snapshot, frame.id, "captured", 5);
            return luax::DebugResumeAction::step_over;
        case 2:
            require(frame.line == 7, "next stops at following executable line");
            expectInteger(*pause.snapshot, frame.id, "doubled", 4);
            return luax::DebugResumeAction::step_out;
        case 3:
            require(frame.line == 13 && pause.snapshot->frames.size() == outerDepth, "step out returns to caller");
            expectInteger(*pause.snapshot, frame.id, "result", 9);
            return luax::DebugResumeAction::continue_execution;
        default:
            fail("unexpected stepping pause");
        }
    }).has_value(), "stepping handler installation");
    luax::ExecutionOptions options;
    options.debugger = &*debugger;
    require(engine.isolate.call(engine.module, {}, std::move(options)).has_value(), "stepped call completion");
    require(pauses == 4, "step in/over/out pause count");
    engine.close();
}

void boundedSnapshotsAndCancellation() {
    Engine engine(R"lua(local function descend(depth)
    local record = {alpha = 1, beta = 2, gamma = 3, nested = {value = 4}}
    local text = "abcdefghijklmnopqrstuvwxyz"
    if depth == 0 then
        return record -- line 5
    end
    local result = descend(depth - 1)
    return result
end
return descend(6)
)lua");
    luax::DebuggerConfig config;
    config.maxFrames = 2;
    config.maxVariables = 6;
    config.maxTableEntries = 2;
    config.maxStringBytes = 8;
    config.maxTableDepth = 1;
    config.maxSnapshotBytes = 64 * 1024;
    auto debugger = luax::Debugger::create(engine.isolate, config);
    require(debugger.has_value(), "bounded debugger creation");
    const std::array<std::uint32_t, 1> lines{5};
    require(debugger->setBreakpoints("contract.lua", lines).has_value(), "bounded breakpoint registration");
    unsigned pauses = 0;
    require(debugger->setPauseHandler([&](const luax::DebugPause& pause) -> luax::Result<luax::DebugResumeAction> {
        ++pauses;
        const auto& frame = top(pause);
        require(frame.line == 5, "recursive leaf breakpoint");
        require(pause.snapshot->truncated, "snapshot reports logical truncation");
        require(pause.snapshot->frames.size() == config.maxFrames, "frame count bounded");
        std::size_t variables = 0;
        for (const auto& current : pause.snapshot->frames)
            variables += current.locals.size() + current.upvalues.size() + current.globals.size();
        require(variables <= config.maxVariables, "snapshot variable count bounded");
        std::size_t entries = 0;
        for (const auto& table : pause.snapshot->tables)
            entries += table.entries.size();
        require(entries <= config.maxTableEntries, "snapshot table entry count bounded");
        return luax::DebugResumeAction::cancel_execution;
    }).has_value(), "bounded handler installation");
    luax::ExecutionOptions options;
    options.debugger = &*debugger;
    auto result = engine.isolate.call(engine.module, {}, std::move(options));
    require(!result && result.error().stopReason() == luax::StopReason::cancelled, "cancel from pause terminates call");
    require(pauses == 1, "cancel prevents later pauses");
    engine.close();
}

void foreignPauseAndOwnerChecks() {
    using namespace std::chrono_literals;
    Engine engine("local count = 0\nwhile true do\n count = count + 1\nend\n");
    auto debugger = luax::Debugger::create(engine.isolate);
    require(debugger.has_value(), "interrupt debugger creation");
    unsigned pauses = 0;
    require(debugger->setPauseHandler([&](const luax::DebugPause& pause) -> luax::Result<luax::DebugResumeAction> {
        ++pauses;
        require(pause.reason == luax::DebugStopReason::pause, "foreign request yields pause stop reason");
        top(pause);
        return luax::DebugResumeAction::cancel_execution;
    }).has_value(), "interrupt handler installation");
    std::atomic<bool> running = false;
    std::atomic<bool> ownerChecked = false;
    std::thread requester([&] {
        const std::array<std::uint32_t, 1> lines{3};
        auto foreignCommand = debugger->setBreakpoints("contract.lua", lines);
        ownerChecked = !foreignCommand && foreignCommand.error().code() == luax::ErrorCode::wrong_thread;
        const auto deadline = std::chrono::steady_clock::now() + 2s;
        while (!running && std::chrono::steady_clock::now() < deadline)
            std::this_thread::yield();
        debugger->requestPause();
    });
    luax::ExecutionOptions options;
    options.debugger = &*debugger;
    options.observerInterval = 64;
    options.limits.deadline = std::chrono::steady_clock::now() + 5s;
    options.observer = [&](const luax::Safepoint&) -> luax::Result<luax::SafepointAction> {
        running = true;
        return luax::SafepointAction::continue_execution;
    };
    auto result = engine.isolate.call(engine.module, {}, std::move(options));
    requester.join();
    require(ownerChecked, "foreign mutation rejected with wrong-thread error");
    require(!result && result.error().stopReason() == luax::StopReason::cancelled, "foreign interrupt reaches live execution");
    require(pauses == 1, "foreign pause handled once");
    engine.close();
    debugger->requestPause();
}

void invalidConfigurationAndClearBreakpoints() {
    static_assert(!std::is_copy_constructible_v<luax::Debugger>);
    static_assert(std::is_nothrow_move_constructible_v<luax::Debugger>);
    require(!luax::Debugger::create(luax::Isolate{}), "invalid isolate debugger creation rejected");
    Engine engine;
    luax::DebuggerConfig invalid;
    invalid.maxFrames = 0;
    require(!luax::Debugger::create(engine.isolate, invalid), "zero snapshot frame limit rejected");
    luax::DebuggerConfig config;
    config.maxBreakpoints = 1;
    config.stopOnEntry = true;
    auto debugger = luax::Debugger::create(engine.isolate, config);
    require(debugger.has_value(), "entry debugger creation");
    const std::array<std::uint32_t, 1> zero{0};
    const std::array<std::uint32_t, 2> tooMany{12, 17};
    const std::array<std::uint32_t, 1> valid{17};
    require(!debugger->setBreakpoints("contract.lua", zero), "zero breakpoint line rejected");
    require(!debugger->setBreakpoints("contract.lua", tooMany), "breakpoint count limit enforced");
    require(debugger->setBreakpoints("contract.lua", valid).has_value(), "one breakpoint accepted");
    require(debugger->setBreakpoints("contract.lua", {}).has_value(), "empty list clears source breakpoints");
    unsigned pauses = 0;
    require(debugger->setPauseHandler([&](const luax::DebugPause& pause) -> luax::Result<luax::DebugResumeAction> {
        ++pauses;
        require(pause.reason == luax::DebugStopReason::entry && top(pause).line == 1, "entry stops at first source line");
        return luax::DebugResumeAction::continue_execution;
    }).has_value(), "entry handler installation");
    luax::ExecutionOptions options;
    options.debugger = &*debugger;
    require(engine.isolate.call(engine.module, {}, std::move(options)).has_value(), "entry resumed execution");
    require(pauses == 1, "cleared breakpoint does not stop execution");
    engine.close();
}

void movedStaleAndForeignDebuggerLifecycle() {
    Engine engine;
    Engine foreign;
    luax::DebuggerConfig config;
    config.stopOnEntry = true;
    auto created = luax::Debugger::create(engine.isolate, config);
    require(created.has_value(), "lifecycle debugger creation");
    luax::Debugger debugger = std::move(*created);
    const std::array<std::uint32_t, 1> lines{17};
    auto movedBreakpoints = created->setBreakpoints("contract.lua", lines);
    auto movedHandler = created->setPauseHandler({});
    require(!movedBreakpoints && movedBreakpoints.error().code() == luax::ErrorCode::stale_handle,
            "moved debugger rejects breakpoint mutation");
    require(!movedHandler && movedHandler.error().code() == luax::ErrorCode::stale_handle,
            "moved debugger rejects handler mutation");
    created->requestPause();
    luax::ExecutionOptions movedOptions;
    movedOptions.debugger = &*created;
    auto movedCall = engine.isolate.call(engine.module, {}, std::move(movedOptions));
    require(!movedCall && movedCall.error().code() == luax::ErrorCode::stale_handle,
            "moved debugger rejects execution attachment");

    unsigned pauses = 0;
    require(debugger.setPauseHandler([&](const luax::DebugPause&) -> luax::Result<luax::DebugResumeAction> {
        ++pauses;
        auto replaceHandler = debugger.setPauseHandler({});
        require(!replaceHandler && replaceHandler.error().code() == luax::ErrorCode::invalid_state,
                "running pause handler cannot replace itself");
        require(debugger.setBreakpoints("contract.lua", {}).has_value(),
                "owner debugger commands remain available inside the pause handler");
        auto execution = engine.isolate.executionSnapshot();
        auto memory = engine.isolate.memorySnapshot();
        auto exportLookup = engine.isolate.findFunction(foreign.module, "missing");
        auto unload = engine.isolate.unload(foreign.module);
        require(!execution && execution.error().code() == luax::ErrorCode::invalid_state &&
                    execution.error().phase() == luax::ErrorPhase::execution,
                "execution guard rejects callback reentry before locking");
        require(!memory && memory.error().code() == luax::ErrorCode::invalid_state &&
                    memory.error().phase() == luax::ErrorPhase::lifecycle,
                "snapshot guard preserves callback error phase");
        require(!exportLookup && exportLookup.error().code() == luax::ErrorCode::invalid_state &&
                    exportLookup.error().phase() == luax::ErrorPhase::loading &&
                    !unload && unload.error().code() == luax::ErrorCode::invalid_state,
                "callback reentry takes precedence over a foreign module");
        return luax::DebugResumeAction::continue_execution;
    }).has_value(), "moved debugger keeps a usable state");
    luax::ExecutionOptions foreignOptions;
    foreignOptions.debugger = &debugger;
    auto foreignCall = foreign.isolate.call(foreign.module, {}, std::move(foreignOptions));
    require(!foreignCall && foreignCall.error().code() == luax::ErrorCode::stale_handle && pauses == 0,
            "debugger cannot attach to another isolate");
    auto sibling = engine.runtime->createIsolate();
    require(sibling.has_value(), "create sibling isolate in the debugger runtime");
    auto siblingModule = sibling->compile("return 7", "@sibling.lua");
    require(siblingModule.has_value(), "compile sibling module");
    luax::ExecutionOptions siblingOptions;
    siblingOptions.debugger = &debugger;
    auto siblingCall = sibling->call(*siblingModule, {}, std::move(siblingOptions));
    require(!siblingCall && siblingCall.error().code() == luax::ErrorCode::stale_handle && pauses == 0,
            "debugger ownership includes the isolate slot within one runtime");
    require(sibling->close().has_value(), "close sibling isolate");
    luax::ExecutionOptions ownOptions;
    ownOptions.debugger = &debugger;
    require(engine.isolate.call(engine.module, {}, std::move(ownOptions)).has_value() && pauses == 1,
            "failed foreign attachment leaves owner debugger usable");

    require(engine.isolate.close().has_value(), "close debugger owner isolate");
    auto replacement = engine.runtime->createIsolate();
    require(replacement.has_value(), "recreate isolate after debugger owner closes");
    auto staleBreakpoints = debugger.setBreakpoints("contract.lua", lines);
    auto staleHandler = debugger.setPauseHandler({});
    require(!staleBreakpoints && staleBreakpoints.error().code() == luax::ErrorCode::stale_handle &&
                !staleHandler && staleHandler.error().code() == luax::ErrorCode::stale_handle,
            "old debugger remains stale after isolate slot reuse");
    debugger.requestPause();
    bool wrongThreadFirst = false;
    std::thread ownerCheck([&] {
        auto snapshot = engine.isolate.memorySnapshot();
        wrongThreadFirst = !snapshot && snapshot.error().code() == luax::ErrorCode::wrong_thread;
    });
    ownerCheck.join();
    require(wrongThreadFirst, "owner guard checks thread before stale isolate generation");
    require(replacement->close().has_value(), "close replacement isolate");
    require(engine.runtime->shutdown().has_value(), "shutdown debugger owner runtime");
    foreign.close();
}

void pauseHandlerFailureResetsDebuggerTurn() {
    Engine engine;
    luax::DebuggerConfig config;
    config.stopOnEntry = true;
    auto debugger = luax::Debugger::create(engine.isolate, config);
    require(debugger.has_value(), "throwing handler debugger creation");
    unsigned failures = 0;
    require(debugger->setPauseHandler([&](const luax::DebugPause&) -> luax::Result<luax::DebugResumeAction> {
        ++failures;
        throw std::runtime_error("pause handler failure");
    }).has_value(), "throwing pause handler installation");
    luax::ExecutionOptions failedOptions;
    failedOptions.debugger = &*debugger;
    auto failed = engine.isolate.call(engine.module, {}, std::move(failedOptions));
    require(!failed && failed.error().code() == luax::ErrorCode::internal_error &&
                failed.error().stopReason() == luax::StopReason::runtime_fault && failures == 1,
            "throwing pause handler returns a classified execution failure");
    require(debugger->setPauseHandler({}).has_value(), "handler-active state resets after throwing");
    luax::ExecutionOptions emptyOptions;
    emptyOptions.debugger = &*debugger;
    auto empty = engine.isolate.call(engine.module, {}, std::move(emptyOptions));
    require(!empty && empty.error().code() == luax::ErrorCode::invalid_state,
            "empty debugger handler rejects a new turn");
    unsigned resumed = 0;
    require(debugger->setPauseHandler([&](const luax::DebugPause& pause) -> luax::Result<luax::DebugResumeAction> {
        ++resumed;
        require(pause.reason == luax::DebugStopReason::entry, "new debugger turn resets entry state");
        return luax::DebugResumeAction::continue_execution;
    }).has_value(), "replace handler after rejected turn");
    luax::ExecutionOptions recoveredOptions;
    recoveredOptions.debugger = &*debugger;
    auto recovered = engine.isolate.call(engine.module, {}, std::move(recoveredOptions));
    require(recovered && recovered->values.size() == 1 && recovered->values[0].integerIf() &&
                *recovered->values[0].integerIf() == 10 && resumed == 1,
            "debugger and isolate execute normally after handler failure and reset");
    engine.close();
}

void cyclicTablesUseStableSnapshotReferences() {
    Engine engine("local record = {value = 3}\nrecord.self = record\nlocal alias = record\nlocal marker = 1\nreturn true\n");
    auto debugger = luax::Debugger::create(engine.isolate);
    require(debugger.has_value(), "cycle debugger creation");
    const std::array<std::uint32_t, 1> lines{4};
    require(debugger->setBreakpoints("contract.lua", lines).has_value(), "cycle breakpoint registration");
    unsigned pauses = 0;
    require(debugger->setPauseHandler([&](const luax::DebugPause& pause) -> luax::Result<luax::DebugResumeAction> {
        ++pauses;
        const auto& frame = top(pause);
        const auto record = luax::Debugger::evaluate(*pause.snapshot, frame.id, "record");
        const auto alias = luax::Debugger::evaluate(*pause.snapshot, frame.id, "alias");
        const auto self = luax::Debugger::evaluate(*pause.snapshot, frame.id, "record.self");
        require(record && alias && self && record->reference > 0 && record->reference == alias->reference &&
                    record->reference == self->reference, "table cycles and aliases retain snapshot identity");
        expectInteger(*pause.snapshot, frame.id, "record.self.self.value", 3);
        return luax::DebugResumeAction::continue_execution;
    }).has_value(), "cycle handler installation");
    luax::ExecutionOptions options;
    options.debugger = &*debugger;
    require(engine.isolate.call(engine.module, {}, std::move(options)).has_value() && pauses == 1,
            "cyclic snapshot finishes with one pause");
    engine.close();
}

class FaultResource final : public std::pmr::memory_resource {
public:
    void failAllocation(std::size_t nth) noexcept { remaining_ = nth; }
    std::size_t liveBytes() const noexcept { return bytes_; }
private:
    void* do_allocate(std::size_t bytes, std::size_t alignment) override {
        if (remaining_ != 0 && --remaining_ == 0)
            throw std::bad_alloc();
        void* result = std::pmr::new_delete_resource()->allocate(bytes, alignment);
        bytes_ += bytes;
        return result;
    }
    void do_deallocate(void* pointer, std::size_t bytes, std::size_t alignment) override {
        bytes_ -= bytes;
        std::pmr::new_delete_resource()->deallocate(pointer, bytes, alignment);
    }
    bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override { return this == &other; }
    std::size_t remaining_ = 0;
    std::size_t bytes_ = 0;
};

void allocationFailureAndSnapshotByteLimit() {
    auto memory = std::make_shared<FaultResource>();
    luax::RuntimeConfig runtimeConfig;
    runtimeConfig.memoryResource = memory;
    Engine engine(fixture, runtimeConfig);
    const auto baseline = memory->liveBytes();
    for (std::size_t allocation = 1; allocation <= 8; ++allocation) {
        std::cout << "  fail allocation " << allocation << '\n' << std::flush;
        memory->failAllocation(allocation);
        {
            auto attempted = luax::Debugger::create(engine.isolate);
            if (!attempted)
                require(attempted.error().code() == luax::ErrorCode::resource_limit,
                        "debugger allocation failure uses resource-limit classification");
        }
        memory->failAllocation(0);
        require(memory->liveBytes() == baseline, "failed debugger creation leaves no allocated state");
    }
    std::cout << "  snapshot byte limit\n" << std::flush;
    luax::DebuggerConfig config;
    config.stopOnEntry = true;
    config.maxSnapshotBytes = 256;
    auto debugger = luax::Debugger::create(engine.isolate, config);
    require(debugger.has_value(), "byte-bounded debugger creation");
    unsigned pauses = 0;
    require(debugger->setPauseHandler([&](const luax::DebugPause& pause) -> luax::Result<luax::DebugResumeAction> {
        ++pauses;
        require(pause.snapshot && pause.snapshot->truncated, "snapshot byte cap reports truncation");
        return luax::DebugResumeAction::continue_execution;
    }).has_value(), "byte-bounded handler installation");
    luax::ExecutionOptions options;
    options.debugger = &*debugger;
    std::cout << "  calling with snapshot byte limit\n" << std::flush;
    require(engine.isolate.call(engine.module, {}, std::move(options)).has_value() && pauses == 1,
            "snapshot byte cap does not prevent resumed program execution");
    auto ledger = engine.isolate.memorySnapshot();
    require(ledger && ledger->generation.categories[luax::memoryCategoryIndex(luax::MemoryCategory::debugger)].successfulAllocations > 0,
            "debugger allocations recorded in debugger memory category");
    std::cout << "  closing byte-bounded isolate\n" << std::flush;
    engine.close();
}

void snapshotAllocationFailuresReleaseState() {
    for (std::size_t allocation = 1; allocation <= 24; ++allocation) {
        auto memory = std::make_shared<FaultResource>();
        {
            luax::RuntimeConfig runtimeConfig;
            runtimeConfig.memoryResource = memory;
            Engine engine(fixture, runtimeConfig);
            luax::DebuggerConfig config;
            config.stopOnEntry = true;
            auto debugger = luax::Debugger::create(engine.isolate, config);
            require(debugger.has_value(), "allocation-fault debugger creation");
            require(debugger->setPauseHandler([](const luax::DebugPause&) -> luax::Result<luax::DebugResumeAction> {
                return luax::DebugResumeAction::continue_execution;
            }).has_value(), "allocation-fault handler installation");
            luax::ExecutionOptions options;
            options.debugger = &*debugger;
            memory->failAllocation(allocation);
            auto attempted = engine.isolate.call(engine.module, {}, std::move(options));
            memory->failAllocation(0);
            if (!attempted)
                require(attempted.error().code() == luax::ErrorCode::resource_limit,
                        "execution snapshot allocation failure remains a resource-limit error");
            require(engine.isolate.call(engine.module).has_value(), "isolate remains usable after snapshot allocation failure");
            engine.close();
        }
        require(memory->liveBytes() == 0, "snapshot allocation failure releases all owned state after shutdown");
    }
}
} // 命名空间

int main() {
    std::cout << "entry/configuration\n" << std::flush;
    invalidConfigurationAndClearBreakpoints();
    std::cout << "breakpoint/owned values\n" << std::flush;
    breakpointStepOverAndOwnedValues();
    std::cout << "stepping/lexical values\n" << std::flush;
    stepInOutAndLexicalValues();
    std::cout << "snapshot bounds/cancellation\n" << std::flush;
    boundedSnapshotsAndCancellation();
    std::cout << "foreign pause/ownership\n" << std::flush;
    foreignPauseAndOwnerChecks();
    std::cout << "moved/stale/foreign debugger lifecycle\n" << std::flush;
    movedStaleAndForeignDebuggerLifecycle();
    std::cout << "pause handler failure/reset\n" << std::flush;
    pauseHandlerFailureResetsDebuggerTurn();
    std::cout << "cyclic tables\n" << std::flush;
    cyclicTablesUseStableSnapshotReferences();
    std::cout << "allocation failures/byte bounds\n" << std::flush;
    allocationFailureAndSnapshotByteLimit();
    std::cout << "snapshot allocation failures/recovery\n" << std::flush;
    snapshotAllocationFailuresReleaseState();
    std::cout << "Luax debugger contract passed\n";
}
