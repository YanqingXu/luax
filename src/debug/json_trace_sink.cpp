/**
 * @file json_trace_sink.cpp
 * @brief JSONL 追踪输出端实现
 */

#include "debug/json_trace_sink.hpp"
#include "debug/value_serializer.hpp"
#include "bytecode/opcode.hpp"
#include <iostream>

namespace luax::core {

namespace {

OwnedStr serializeChangedRegisters(const OwnedVec<TraceRegisterChange>& changes) {
    OwnedStr out = "[";

    for (usize i = 0; i < changes.size(); ++i) {
        if (i > 0) {
            out += ",";
        }

        const TraceRegisterChange& change = changes[i];
        out += "{\"slot\":";
        out += integerToStr(change.slot);
        out += ",\"name\":";
        if (change.hasName) {
            out += "\"" + Trace::jsonEscape(change.name) + "\"";
        } else {
            out += "null";
        }
        out += ",\"old\":";
        out += change.oldValue.empty() ? "null" : change.oldValue;
        out += ",\"new\":";
        out += change.newValue.empty() ? "null" : change.newValue;
        out += ",\"oldType\":\"";
        out += Trace::jsonEscape(change.oldType ? change.oldType : "unknown");
        out += "\",\"newType\":\"";
        out += Trace::jsonEscape(change.newType ? change.newType : "unknown");
        out += "\"}";
    }

    out += "]";
    return out;
}

void writeText(std::ofstream& file, const OwnedStr& text) {
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
}

} // 命名空间

// =========================================================================
// 构造 / 析构
// =========================================================================

JsonTraceSink::JsonTraceSink(const OwnedStr& filePath, u64 maxEvents) : maxEvents_(maxEvents) {
    file_.open(filePath.c_str(), std::ios::out | std::ios::trunc);
    if (!file_.is_open()) {
        std::cerr << "[TRACE] Warning: cannot open trace file: " << filePath.c_str() << std::endl;
    }
}

JsonTraceSink::~JsonTraceSink() {
    if (file_.is_open()) {
        file_.flush();
        file_.close();
    }
}

// =========================================================================
// 事件处理
// =========================================================================

void JsonTraceSink::onInstruction(const TraceEvent& evt) {
    if (!file_.is_open() || reachedLimit())
        return;

    OwnedStr registers;
    if (evt.base && evt.maxStack > 0) {
        registers = ",\"registers\":" + Trace::serializeRegisters(evt.base, evt.maxStack, evt.proto, evt.pc);
    }

    OwnedStr changedRegisters;
    if (evt.includeChangedRegisters) {
        changedRegisters = ",\"changedRegisters\":" + serializeChangedRegisters(evt.changedRegisters);
    }

    OwnedStr line = "{\"seq\":" + integerToStr(evt.seq) + ",\"kind\":\"instruction\",\"funcName\":\"";
    line += Trace::jsonEscape(evt.funcName);
    line += "\",\"pc\":" + integerToStr(evt.pc) + ",\"op\":\"";
    line += getOpName(evt.op);
    line += "\",\"a\":" + integerToStr(evt.a) + ",\"b\":" + integerToStr(evt.b) +
            ",\"c\":" + integerToStr(evt.c) + ",\"bx\":" + integerToStr(evt.bx) +
            ",\"sbx\":" + integerToStr(evt.sbx) + ",\"line\":" + integerToStr(evt.line) +
            ",\"source\":\"";
    line += Trace::jsonEscape(evt.source ? evt.source : "?");
    line += "\",\"callDepth\":" + integerToStr(evt.callDepth) + registers + changedRegisters + "}\n";
    writeText(file_, line);
    ++eventCount_;
}

void JsonTraceSink::onCall(const TraceEvent& evt) {
    if (!file_.is_open() || reachedLimit())
        return;

    OwnedStr line = "{\"seq\":" + integerToStr(evt.seq) + ",\"kind\":\"call\",\"funcName\":\"";
    line += Trace::jsonEscape(evt.funcName);
    line += "\",\"source\":\"" + Trace::jsonEscape(evt.source ? evt.source : "?") +
            "\",\"line\":" + integerToStr(evt.line) + ",\"callDepth\":" + integerToStr(evt.callDepth) + "}\n";
    writeText(file_, line);
    ++eventCount_;
}

void JsonTraceSink::onReturn(const TraceEvent& evt) {
    if (!file_.is_open() || reachedLimit())
        return;

    OwnedStr line = "{\"seq\":" + integerToStr(evt.seq) + ",\"kind\":\"return\",\"funcName\":\"";
    line += Trace::jsonEscape(evt.funcName);
    line += "\",\"source\":\"" + Trace::jsonEscape(evt.source ? evt.source : "?") +
            "\",\"line\":" + integerToStr(evt.line) + ",\"callDepth\":" + integerToStr(evt.callDepth) + "}\n";
    writeText(file_, line);
    ++eventCount_;
}

void JsonTraceSink::onError(const TraceEvent& evt) {
    if (!file_.is_open() || reachedLimit())
        return;

    OwnedStr line = "{\"seq\":" + integerToStr(evt.seq) + ",\"kind\":\"error\",\"funcName\":\"";
    line += Trace::jsonEscape(evt.funcName);
    line += "\",\"message\":\"" + Trace::jsonEscape(evt.errorMsg ? evt.errorMsg : "") +
            "\",\"source\":\"" + Trace::jsonEscape(evt.source ? evt.source : "?") +
            "\",\"line\":" + integerToStr(evt.line) + ",\"callDepth\":" + integerToStr(evt.callDepth) + "}\n";
    writeText(file_, line);
    ++eventCount_;
}

void JsonTraceSink::flush() {
    if (file_.is_open()) {
        file_.flush();
    }
}

} // 命名空间 luax::core
