/**
 * @file test_vm_trace_debug.cpp
 * @brief VM 跟踪及调试钩子事件边界的回归测试。
 */

#include "../framework/test_framework.hpp"
#include "../framework/runtime_fixture.hpp"

#include "compiler/codegen/codegen.hpp"
#include "compiler/parser/parser.hpp"
#include "core/function.hpp"
#include "debug/json_trace_sink.hpp"
#include "debug/ring_trace_sink.hpp"
#include "debug/trace_sink.hpp"
#include "debug/trace_types.hpp"
#include "runtime/runtime_services.hpp"
#include "stdlib/native_call.hpp"
#include "vm/state/lua_state.hpp"
#include "vm/vm.hpp"
#include "vm/vm_dispatch_strategy.hpp"

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using luax::i32;
using luax::u64;
using luax::usize;
using luax::StrView;
using namespace luax::core;
using namespace LuaTest;

namespace {

constexpr const char* kSuiteName = "VM Trace Debug";

struct RecordingTraceSink final : ITraceSink {
    OwnedVec<TraceEvent> events;

    void onInstruction(const TraceEvent& evt) override { events.push_back(evt); }
    void onCall(const TraceEvent& evt) override { events.push_back(evt); }
    void onReturn(const TraceEvent& evt) override { events.push_back(evt); }
    void onError(const TraceEvent& evt) override { events.push_back(evt); }
    void flush() override {}
};

struct HookRecord {
    OwnedStr event;
    i32 line = -1;
};

OwnedVec<HookRecord>* g_hookRecords = nullptr;
i32 g_dispatchYieldCalls = 0;
LuaState* g_dispatchYieldState = nullptr;

void yieldDispatchArgument(NativeCallFrame& frame) {
    ++g_dispatchYieldCalls;
    frame.results().addValue(frame.arguments().value(0));
    // 在此内部回归夹具中直接驱动 VM 的挂起调用边界。
    g_dispatchYieldState->setStatus(ThreadStatus::Yield);
    g_dispatchYieldState->setYieldResults(1);
}

Proto* compileChunk(RuntimeServices& services, const char* source, const char* sourceName) {
    Parser parser(source, services);
    auto parsed = parser.parse();
    if (!parsed) {
        throw parsed.error();
    }
    Chunk chunk = std::move(*parsed);

    CodeGenerator codegen(services);
    return codegen.generate(chunk, sourceName);
}

bool runLuaChunk(RuntimeServices& services, LuaState* L, const char* source,
                 const char* sourceName, ITraceSink* traceSink = nullptr, bool traceDiff = false) {
    Proto* proto = nullptr;

    try {
        proto = compileChunk(services, source, sourceName);
        if (proto == nullptr) {
            return false;
        }

        Function* func = services.gc.create<Function>(proto);
        func->setEnv(L->getGlobalTable());

        VM::setTraceDiffEnabled(services, traceDiff);
        VM::setTraceSink(services, traceSink);
        VM::execute(services, L, func);
        VM::setTraceSink(services, nullptr);
        VM::setTraceDiffEnabled(services, false);

        return true;
    } catch (...) {
        VM::setTraceSink(services, nullptr);
        VM::setTraceDiffEnabled(services, false);
        return false;
    }
}

usize firstTraceIndex(const RecordingTraceSink& sink, TraceEventKind kind) {
    for (usize index = 0; index < sink.events.size(); ++index) {
        if (sink.events[index].kind == kind) {
            return index;
        }
    }

    return sink.events.size();
}

usize firstHookIndex(const OwnedVec<HookRecord>& records, const OwnedStr& event) {
    for (usize index = 0; index < records.size(); ++index) {
        if (records[index].event == event) {
            return index;
        }
    }

    return records.size();
}

void captureDebugHook(NativeCallFrame& frame) {
    if (g_hookRecords == nullptr) return;
    const Value& event = frame.arguments().value(0);
    const Value& line = frame.arguments().value(1);
    HookRecord record;
    record.event = event.isString() ? event.asString()->view() : StrView{};
    if (line.isNumber()) record.line = static_cast<i32>(line.asNumber());
    g_hookRecords->push_back(std::move(record));
}

OwnedStr readTextFile(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return OwnedStr(
        std::istreambuf_iterator<char>(input),
        std::istreambuf_iterator<char>()
    );
}

OwnedStr normalizeLineEndings(OwnedStr text) {
    usize pos = 0;
    while ((pos = text.find("\r\n", pos)) != OwnedStr::npos) {
        text.replace(pos, 2, "\n");
        pos += 1;
    }
    return text;
}

OwnedStr writeTraceGoldenJsonl(const std::filesystem::path& path,
                          const char* sourceName,
                          bool traceDiff) {
    std::filesystem::remove(path);

    EngineContext context(testMemoryResource());
    RuntimeServices services = context.services();
    auto state = LuaState::create(context);
    LuaState* L = state.get();

    bool ok = false;
    {
        JsonTraceSink sink(OwnedStr(path.string().c_str()), 64);
        ok = sink.isOpen()
          && runLuaChunk(
                 services,
                 L,
                 "local x = 1\n"
                 "x = x + 2\n"
                 "return x\n",
                 sourceName,
                 &sink,
                 traceDiff);
        sink.flush();
    }

    state.reset();
    if (!ok) {
        return "";
    }

    return normalizeLineEndings(readTextFile(path));
}

}  // 命名空间

void testTraceEventsKeepInstructionCallReturnOrder(TestSuite& suite) {
    EngineContext context(testMemoryResource());
    RuntimeServices services = context.services();
    auto state = LuaState::create(context);
    LuaState* L = state.get();
    RecordingTraceSink sink;

    bool ok = runLuaChunk(
        services,
        L,
        "local function plus_one(x)\n"
        "    return x + 1\n"
        "end\n"
        "local result = plus_one(41)\n"
        "return result\n",
        "test_vm_trace_order.lua",
        &sink);

    ASSERT_TRUE(suite, ok, "trace target chunk runs");
    ASSERT_TRUE(suite, !sink.events.empty(), "trace sink captured events");

    usize firstInstruction = firstTraceIndex(sink, TraceEventKind::Instruction);
    usize firstCall = firstTraceIndex(sink, TraceEventKind::Call);
    usize firstReturn = firstTraceIndex(sink, TraceEventKind::Return);

    ASSERT_EQ(suite, static_cast<usize>(0), firstInstruction, "trace starts with instruction event");
    ASSERT_TRUE(suite, firstCall < sink.events.size(), "trace captures call event");
    ASSERT_TRUE(suite, firstReturn < sink.events.size(), "trace captures return event");
    ASSERT_TRUE(suite, firstInstruction < firstCall, "instruction event precedes call event");
    ASSERT_TRUE(suite, firstCall < firstReturn, "call event precedes return event");

    for (usize index = 0; index < sink.events.size(); ++index) {
        ASSERT_EQ(suite, static_cast<u64>(index), sink.events[index].seq, "trace sequence is monotonic");
    }

    if (firstCall < sink.events.size()) {
        ASSERT_TRUE(suite, sink.events[firstCall].callDepth > 0, "call trace records call depth");
    }

    for (const TraceEvent& event : sink.events) {
        ASSERT_TRUE(suite, !event.funcName.empty(), "trace event records a function name");
        ASSERT_TRUE(suite, event.funcName != "?", "trace event function name is resolved");
    }

    ASSERT_EQ(suite, OwnedStr("test_vm_trace_order.lua"), sink.events[firstInstruction].funcName,
              "instruction trace uses current proto name");
    ASSERT_EQ(suite, OwnedStr("test_vm_trace_order.lua:1"), sink.events[firstCall].funcName,
              "call trace uses callee proto name");
    ASSERT_EQ(suite, OwnedStr("test_vm_trace_order.lua:1"), sink.events[firstReturn].funcName,
              "return trace uses returning proto name");

    state.reset();
}

void testDebugHooksKeepCountLineCallReturnOrder(TestSuite& suite) {
    EngineContext context(testMemoryResource());
    RuntimeServices services = context.services();
    auto state = LuaState::create(context);
    LuaState* L = state.get();

    OwnedVec<HookRecord> records;
    g_hookRecords = &records;

    Function* hookFunc = services.gc.create<Function>(captureDebugHook);
    L->setDebugHook(hookFunc, HookMaskCall | HookMaskReturn | HookMaskLine, 1);

    bool ok = runLuaChunk(
        services,
        L,
        "local function target()\n"
        "    local x = 1\n"
        "    x = x + 1\n"
        "    return x\n"
        "end\n"
        "return target()\n",
        "test_vm_debug_hook_order.lua");

    L->setDebugHook(nullptr, 0, 0);
    g_hookRecords = nullptr;

    ASSERT_TRUE(suite, ok, "debug hook target chunk runs");
    ASSERT_TRUE(suite, !records.empty(), "debug hook captured events");

    usize firstCall = firstHookIndex(records, "call");
    usize firstCount = firstHookIndex(records, "count");
    usize firstLine = firstHookIndex(records, "line");
    usize firstReturn = firstHookIndex(records, "return");

    ASSERT_TRUE(suite, firstCall < records.size(), "debug hook captures call event");
    ASSERT_TRUE(suite, firstCount < records.size(), "debug hook captures count event");
    ASSERT_TRUE(suite, firstLine < records.size(), "debug hook captures line event");
    ASSERT_TRUE(suite, firstReturn < records.size(), "debug hook captures return event");
    ASSERT_TRUE(suite, firstCall < firstCount, "call hook precedes instruction count hook");
    ASSERT_TRUE(suite, firstCount < firstLine, "count hook precedes line hook for first instruction");
    ASSERT_TRUE(suite, firstLine < firstReturn, "line hook precedes return hook");

    if (firstLine < records.size()) {
        ASSERT_TRUE(suite, records[firstLine].line > 0, "line hook includes source line");
    }

    state.reset();
}

void testBackendsPreserveCallYieldHookAndTraceBoundaries(TestSuite& suite) {
    constexpr const char* source =
        "local function leaf(x)\n"
        "    return x + 1\n"
        "end\n"
        "local function relay(x)\n"
        "    return leaf(x)\n"
        "end\n"
        "local function worker()\n"
        "    local resumed = pause_dispatch(40)\n"
        "    return relay(resumed) + 1\n"
        "end\n"
        "return worker()\n";

    std::vector<std::pair<OwnedStr, i32>> expectedHooks;
    for (bool traceDiff : {false, true}) {
        OwnedVec<OwnedStr> expectedTrace;
        for (VM::DispatchStrategy* strategy : {&VM::defaultDispatchStrategy(), &VM::tableDispatchStrategy()}) {
            EngineContext context(testMemoryResource());
            RuntimeServices services = context.services(strategy);
            auto state = LuaState::create(context);
            LuaState* L = state.get();
            RecordingTraceSink sink;
            OwnedVec<HookRecord> records;
            g_hookRecords = &records;
            g_dispatchYieldCalls = 0;
            g_dispatchYieldState = L;

            Function* hook = services.gc.create<Function>(captureDebugHook);
            Function* pause = services.gc.create<Function>(yieldDispatchArgument);
            L->setGlobal("pause_dispatch", Value(pause));
            L->setDebugHook(hook, HookMaskCall | HookMaskReturn | HookMaskLine, 1);
            VM::setTraceSink(services, &sink);
            VM::setTraceDiffEnabled(services, traceDiff);

            bool completed = false;
            try {
                Proto* proto = compileChunk(services, source, "dispatch_boundaries.lua");
                Function* function = services.gc.create<Function>(proto);
                function->setEnv(L->getGlobalTable());
                const usize prefixTop = L->getAbsoluteTop();
                L->pushFunction(function);
                VM::call(services, L, 0, 1);

                ASSERT_EQ(suite, ThreadStatus::Yield, L->getStatus(), "both backends surface the native yield");
                ASSERT_EQ(suite, 1, L->getSavedNexeccalls(), "tailcall reentry preserves depth at the yield");
                ASSERT_TRUE(suite, L->top().isInteger() && L->top().asInteger() == 40,
                            "native yield keeps its result visible");
                ASSERT_EQ(suite, static_cast<usize>(3), L->getCallStackSize(),
                          "yield keeps the root Lua frame and native frame");

                const CallInfo& caller = L->getCallStack()[1];
                Proto* callerProto = L->getStack()[caller.func].asFunction()->getProto();
                const auto code = callerProto->getInstructionSpan();
                ASSERT_TRUE(suite, caller.savedpc > code.data() && caller.savedpc < code.data() + code.size(),
                            "yield saves the next instruction in the Lua caller");
                if (caller.savedpc > code.data() && caller.savedpc < code.data() + code.size()) {
                    ASSERT_EQ(suite, OpCode::CALL, GET_OPCODE(*(caller.savedpc - 1)),
                              "the suspended caller resumes after its CALL");
                }

                L->pushNumber(40.0);
                ASSERT_EQ(suite, ExecResult::Returned, VM::resumeSuspendedCall(services, L, 1),
                          "both backends finish after resume");
                ASSERT_EQ(suite, ThreadStatus::OK, L->getStatus(), "resume clears yielded status");
                ASSERT_EQ(suite, 1, g_dispatchYieldCalls, "resume does not repeat the yielding native call");
                ASSERT_EQ(suite, static_cast<usize>(1), L->getCallStackSize(), "return unwinds all Lua frames");
                ASSERT_EQ(suite, prefixTop + 1, L->getAbsoluteTop(), "resume publishes exactly one result");
                ASSERT_TRUE(suite, L->top().isNumber() && L->top().asNumber() == 42.0,
                            "nested calls and tailcalls preserve the resumed result");
                completed = true;
            } catch (...) {
                VM::abortSuspendedCall(L);
            }
            L->setDebugHook(nullptr, 0, 0);
            g_hookRecords = nullptr;
            g_dispatchYieldState = nullptr;
            VM::setTraceSink(services, nullptr);
            VM::setTraceDiffEnabled(services, false);
            ASSERT_TRUE(suite, completed, "backend boundary scenario completes");

            std::vector<std::pair<OwnedStr, i32>> hooks;
            usize countHooks = 0;
            for (const HookRecord& record : records) {
                hooks.emplace_back(record.event, record.line);
                countHooks += record.event == "count" ? 1 : 0;
            }
            ASSERT_TRUE(suite, firstHookIndex(records, "tail return") < records.size(),
                        "tailcall completion emits tail return hooks");
            if (expectedHooks.empty()) {
                expectedHooks = hooks;
            } else {
                ASSERT_EQ(suite, expectedHooks, hooks, "dispatch and trace mode preserve the complete hook sequence");
            }

            OwnedVec<OwnedStr> trace;
            usize instructions = 0;
            bool sawCall = false;
            bool sawTailCall = false;
            bool sawReturn = false;
            bool sawNumberChange = false;
            for (const TraceEvent& event : sink.events) {
                ASSERT_EQ(suite, static_cast<u64>(trace.size()), event.seq, "trace sequence has no duplicate epilogue");
                OwnedStr signature = integerToStr(static_cast<i32>(event.kind)) + ":" + event.funcName + ":" +
                                integerToStr(event.pc) + ":" + integerToStr(event.line) + ":" +
                                integerToStr(event.callDepth) + ":" + integerToStr(static_cast<i32>(event.op));
                if (event.kind == TraceEventKind::Instruction) {
                    ++instructions;
                    sawCall |= event.op == OpCode::CALL;
                    sawTailCall |= event.op == OpCode::TAILCALL;
                    sawReturn |= event.op == OpCode::RETURN;
                    ASSERT_EQ(suite, traceDiff, event.includeChangedRegisters,
                              "every instruction uses the selected trace mode");
                    for (const TraceRegisterChange& change : event.changedRegisters) {
                        signature += ":" + integerToStr(change.slot) + ":" + change.oldType + ":" + change.newType;
                        // 隔离运行之间的对象地址会变化；基本类型值必须完全一致。
                        if (OwnedStr(change.oldType) != "function") {
                            signature += ":" + change.oldValue;
                        }
                        if (OwnedStr(change.newType) != "function") {
                            signature += ":" + change.newValue;
                        }
                        sawNumberChange |= OwnedStr(change.newType) == "number";
                    }
                }
                trace.push_back(std::move(signature));
            }
            ASSERT_TRUE(suite, sawCall && sawTailCall && sawReturn, "trace covers CALL, TAILCALL and RETURN");
            ASSERT_EQ(suite, instructions, countHooks, "each executed instruction has one trace and one count hook");
            ASSERT_TRUE(suite, !traceDiff || sawNumberChange, "diff trace retains arithmetic register changes");
            if (expectedTrace.empty()) {
                expectedTrace = std::move(trace);
            } else {
                ASSERT_EQ(suite, expectedTrace, trace, "both backends preserve trace events and register differences");
            }
        }
    }
}

void testJsonTraceSinkWritesStableJsonLines(TestSuite& suite) {
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "lua_cpp_trace_json_sink_test.jsonl";
    std::filesystem::remove(path);

    {
        JsonTraceSink sink(OwnedStr(path.string().c_str()), 4);
        ASSERT_TRUE(suite, sink.isOpen(), "json trace sink opens temp file");

        TraceEvent instruction;
        instruction.seq = 7;
        instruction.kind = TraceEventKind::Instruction;
        instruction.pc = 3;
        instruction.op = OpCode::LOADK;
        instruction.a = 1;
        instruction.b = 2;
        instruction.c = 3;
        instruction.bx = 4;
        instruction.sbx = -5;
        instruction.line = 99;
        instruction.source = "trace \"src\"\n.lua";
        instruction.callDepth = 2;
        instruction.funcName = "trace\"fn";
        instruction.includeChangedRegisters = true;
        TraceRegisterChange change;
        change.slot = 1;
        change.hasName = true;
        change.name = "x";
        change.oldValue = "null";
        change.newValue = "42";
        change.oldType = "nil";
        change.newType = "number";
        instruction.changedRegisters.push_back(change);
        sink.onInstruction(instruction);

        TraceEvent call;
        call.seq = 8;
        call.kind = TraceEventKind::Call;
        call.funcName = "fn\"name";
        call.source = "call.lua";
        call.line = 12;
        call.callDepth = 3;
        sink.onCall(call);

        TraceEvent ret;
        ret.seq = 9;
        ret.kind = TraceEventKind::Return;
        ret.funcName = "ret\"fn";
        ret.source = "return.lua";
        ret.line = 13;
        ret.callDepth = 2;
        sink.onReturn(ret);

        TraceEvent error;
        error.seq = 10;
        error.kind = TraceEventKind::Error;
        error.funcName = "err\"fn";
        error.errorMsg = "bad\tthing";
        error.source = "err.lua";
        error.line = 14;
        error.callDepth = 1;
        sink.onError(error);

        sink.flush();
        ASSERT_EQ(suite, static_cast<u64>(4), sink.getEventCount(), "json trace sink records four events");
    }

    const OwnedStr content = readTextFile(path);
    ASSERT_TRUE(suite, content.find(
        "{\"seq\":7,\"kind\":\"instruction\",\"funcName\":\"trace\\\"fn\",\"pc\":3,\"op\":\"LOADK\","
        "\"a\":1,\"b\":2,\"c\":3,\"bx\":4,\"sbx\":-5,\"line\":99,"
        "\"source\":\"trace \\\"src\\\"\\n.lua\",\"callDepth\":2,"
        "\"changedRegisters\":[{\"slot\":1,\"name\":\"x\",\"old\":null,"
        "\"new\":42,\"oldType\":\"nil\",\"newType\":\"number\"}]}"
    ) != OwnedStr::npos, "instruction trace JSON line is stable");
    ASSERT_TRUE(suite, content.find(
        "{\"seq\":8,\"kind\":\"call\",\"funcName\":\"fn\\\"name\","
        "\"source\":\"call.lua\",\"line\":12,\"callDepth\":3}"
    ) != OwnedStr::npos, "call trace JSON line is stable");
    ASSERT_TRUE(
        suite,
        content.find(
            "{\"seq\":9,\"kind\":\"return\",\"funcName\":\"ret\\\"fn\","
            "\"source\":\"return.lua\",\"line\":13,\"callDepth\":2}"
        ) != OwnedStr::npos,
        "return trace JSON line is stable"
    );
    ASSERT_TRUE(suite, content.find(
        "{\"seq\":10,\"kind\":\"error\",\"funcName\":\"err\\\"fn\",\"message\":\"bad\\tthing\","
        "\"source\":\"err.lua\",\"line\":14,\"callDepth\":1}"
    ) != OwnedStr::npos, "error trace JSON line is stable");

    std::filesystem::remove(path);
}

void testTraceDiffWritesChangedRegisters(TestSuite& suite) {
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "lua_cpp_trace_diff_test.jsonl";
    std::filesystem::remove(path);

    EngineContext context(testMemoryResource());
    RuntimeServices services = context.services();
    auto state = LuaState::create(context);
    LuaState* L = state.get();

    bool ok = false;
    {
        JsonTraceSink sink(OwnedStr(path.string().c_str()), 64);
        ASSERT_TRUE(suite, sink.isOpen(), "json trace diff sink opens temp file");

        ok = runLuaChunk(
            services,
            L,
            "local x = 1\n"
            "x = x + 2\n"
            "return x\n",
            "test_vm_trace_diff.lua",
            &sink,
            true);
        sink.flush();
    }

    ASSERT_TRUE(suite, ok, "trace diff target chunk runs");

    const OwnedStr content = readTextFile(path);
    ASSERT_TRUE(suite, content.find("\"changedRegisters\"") != OwnedStr::npos,
                "trace diff writes changedRegisters");
    ASSERT_TRUE(suite, content.find("\"funcName\":\"test_vm_trace_diff.lua\"") != OwnedStr::npos,
                "trace diff writes instruction function names");
    ASSERT_TRUE(suite, content.find("\"registers\"") == OwnedStr::npos,
                "trace diff omits full register snapshots");
    ASSERT_TRUE(suite, content.find("\"old\":null") != OwnedStr::npos,
                "trace diff records old nil value");
    ASSERT_TRUE(suite, content.find("\"new\":1") != OwnedStr::npos,
                "trace diff records first assigned value");
    ASSERT_TRUE(suite, content.find("\"new\":3") != OwnedStr::npos,
                "trace diff records updated value");

    std::filesystem::remove(path);
    state.reset();
}

void testTraceJsonlPlainGolden(TestSuite& suite) {
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "lua_cpp_trace_plain_golden_test.jsonl";

    const OwnedStr actual = writeTraceGoldenJsonl(path, "trace_plain_golden.lua", false);
    const OwnedStr expected = "{\"seq\":0,\"kind\":\"instruction\",\"funcName\":\"trace_plain_golden.lua\",\"pc\":0,\"op\":"
                         "\"LOADK\",\"a\":0,\"b\":0,\"c\":0,\"bx\":0,\"sbx\":-131071,\"line\":1,\"source\":\"trace_"
                         "plain_golden.lua\",\"callDepth\":1,\"registers\":[{\"slot\":0,\"name\":null,\"value\":null,"
                         "\"type\":\"nil\"},{\"slot\":1,\"name\":null,\"value\":null,\"type\":\"nil\"}]}\n"
                         "{\"seq\":1,\"kind\":\"instruction\",\"funcName\":\"trace_plain_golden.lua\",\"pc\":1,\"op\":"
                         "\"ADD\",\"a\":0,\"b\":0,\"c\":257,\"bx\":257,\"sbx\":-130814,\"line\":2,\"source\":\"trace_"
                         "plain_golden.lua\",\"callDepth\":1,\"registers\":[{\"slot\":0,\"name\":\"x\",\"value\":1,"
                         "\"type\":\"integer\"},{\"slot\":1,\"name\":null,\"value\":null,\"type\":\"nil\"}]}\n"
                         "{\"seq\":2,\"kind\":\"instruction\",\"funcName\":\"trace_plain_golden.lua\",\"pc\":2,\"op\":"
                         "\"RETURN\",\"a\":0,\"b\":2,\"c\":0,\"bx\":1024,\"sbx\":-130047,\"line\":3,\"source\":\"trace_"
                         "plain_golden.lua\",\"callDepth\":1,\"registers\":[{\"slot\":0,\"name\":\"x\",\"value\":3,"
                         "\"type\":\"integer\"},{\"slot\":1,\"name\":null,\"value\":null,\"type\":\"nil\"}]}\n"
                         "{\"seq\":3,\"kind\":\"return\",\"funcName\":\"trace_plain_golden.lua\",\"source\":\"trace_"
                         "plain_golden.lua\",\"line\":3,\"callDepth\":1}\n";

    ASSERT_EQ(suite, expected, actual, "plain trace JSONL matches golden output");
    std::filesystem::remove(path);
}

void testTraceJsonlDiffGolden(TestSuite& suite) {
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "lua_cpp_trace_diff_golden_test.jsonl";

    const OwnedStr actual = writeTraceGoldenJsonl(path, "trace_diff_golden.lua", true);
    const OwnedStr expected = "{\"seq\":0,\"kind\":\"instruction\",\"funcName\":\"trace_diff_golden.lua\",\"pc\":0,\"op\":"
                         "\"LOADK\",\"a\":0,\"b\":0,\"c\":0,\"bx\":0,\"sbx\":-131071,\"line\":1,\"source\":\"trace_"
                         "diff_golden.lua\",\"callDepth\":1,\"changedRegisters\":[{\"slot\":0,\"name\":null,\"old\":"
                         "null,\"new\":1,\"oldType\":\"nil\",\"newType\":\"integer\"}]}\n"
                         "{\"seq\":1,\"kind\":\"instruction\",\"funcName\":\"trace_diff_golden.lua\",\"pc\":1,\"op\":"
                         "\"ADD\",\"a\":0,\"b\":0,\"c\":257,\"bx\":257,\"sbx\":-130814,\"line\":2,\"source\":\"trace_"
                         "diff_golden.lua\",\"callDepth\":1,\"changedRegisters\":[{\"slot\":0,\"name\":\"x\",\"old\":1,"
                         "\"new\":3,\"oldType\":\"integer\",\"newType\":\"integer\"}]}\n"
                         "{\"seq\":2,\"kind\":\"return\",\"funcName\":\"trace_diff_golden.lua\",\"source\":\"trace_"
                         "diff_golden.lua\",\"line\":3,\"callDepth\":1}\n"
                         "{\"seq\":3,\"kind\":\"instruction\",\"funcName\":\"trace_diff_golden.lua\",\"pc\":2,\"op\":"
                         "\"RETURN\",\"a\":0,\"b\":2,\"c\":0,\"bx\":1024,\"sbx\":-130047,\"line\":3,\"source\":\"trace_"
                         "diff_golden.lua\",\"callDepth\":1,\"changedRegisters\":[{\"slot\":0,\"name\":\"x\",\"old\":3,"
                         "\"new\":null,\"oldType\":\"integer\",\"newType\":\"nil\"}]}\n";

    ASSERT_EQ(suite, expected, actual, "trace-diff JSONL matches golden output");
    std::filesystem::remove(path);
}

void testTraceConfigurationIsIsolatedPerContext(TestSuite& suite) {
    EngineContext firstContext(testMemoryResource());
    EngineContext secondContext(testMemoryResource());
    RuntimeServices first = firstContext.services();
    RuntimeServices second = secondContext.services();
    RecordingTraceSink firstSink;
    RecordingTraceSink secondSink;

    VM::setTraceSink(first, &firstSink);
    VM::setTraceDiffEnabled(first, true);
    ASSERT_TRUE(suite, VM::getTraceSink(first) == &firstSink,
                "first context retains its trace sink");
    ASSERT_TRUE(suite, VM::getTraceSink(second) == nullptr,
                "second context does not inherit another context trace sink");
    ASSERT_TRUE(suite, VM::isTraceDiffEnabled(first),
                "first context retains its trace diff switch");
    ASSERT_FALSE(suite, VM::isTraceDiffEnabled(second),
                 "second context does not inherit another context trace switch");

    VM::setTraceSink(second, &secondSink);
    ASSERT_TRUE(suite, VM::getTraceSink(first) == &firstSink && VM::getTraceSink(second) == &secondSink,
                "contexts can hold distinct sinks concurrently");
    ASSERT_EQ(suite, static_cast<u64>(0), firstContext.trace().nextSequence(),
              "first context sequence starts independently");
    ASSERT_EQ(suite, static_cast<u64>(0), secondContext.trace().nextSequence(),
              "second context sequence starts independently");
}

void testRingTraceSinkIsCapacityBounded(TestSuite& suite) {
    RingTraceSink sink(3);
    for (u64 sequence = 0; sequence < 5; ++sequence) {
        TraceEvent event;
        event.seq = sequence;
        sink.onInstruction(event);
    }
    ASSERT_EQ(suite, static_cast<usize>(3), sink.size(),
              "trace ring never grows beyond its configured capacity");
    ASSERT_EQ(suite, static_cast<u64>(5), sink.totalEvents(),
              "trace ring reports all observed events");
    ASSERT_EQ(suite, static_cast<u64>(2), sink.at(0).seq,
              "trace ring evicts the oldest event first");
    ASSERT_EQ(suite, static_cast<u64>(4), sink.at(2).seq,
              "trace ring preserves chronological order");
}

void registerVMTraceDebugTests() {
    auto& registry = TestRegistry::getInstance();

    registry.registerTest(kSuiteName, "Trace Events Keep Instruction Call Return Order",
                          testTraceEventsKeepInstructionCallReturnOrder);
    registry.registerTest(kSuiteName, "Debug Hooks Keep Count Line Call Return Order",
                          testDebugHooksKeepCountLineCallReturnOrder);
    registry.registerTest(kSuiteName, "Backends Preserve Call Yield Hook And Trace Boundaries",
                          testBackendsPreserveCallYieldHookAndTraceBoundaries);
    registry.registerTest(kSuiteName, "JsonTraceSink Writes Stable Json Lines",
                          testJsonTraceSinkWritesStableJsonLines);
    registry.registerTest(kSuiteName, "Trace Diff Writes Changed Registers",
                          testTraceDiffWritesChangedRegisters);
    registry.registerTest(kSuiteName, "Trace JSONL Plain Golden",
                          testTraceJsonlPlainGolden);
    registry.registerTest(kSuiteName, "Trace JSONL Diff Golden",
                          testTraceJsonlDiffGolden);
    registry.registerTest(kSuiteName, "Trace Configuration Context Isolation",
                          testTraceConfigurationIsIsolatedPerContext);
    registry.registerTest(kSuiteName, "Ring Trace Sink Capacity",
                          testRingTraceSinkIsCapacityBounded);
}

