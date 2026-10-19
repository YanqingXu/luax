#include "bytecode/opcode.hpp"
#include "core/buffer.hpp"
#include "core/function.hpp"
#include "core/gc_string.hpp"
#include "gc/garbage_collector.hpp"
#include "runtime/binary_chunk.hpp"
#include "runtime/bytecode_verifier.hpp"
#include "runtime/runtime_services.hpp"
#include "tools/tool_support.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <memory>
#include <memory_resource>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr luax::usize maxInputBytes = 1024 * 1024;
constexpr int usageExitCode = 64;
constexpr int dataExitCode = 65;
constexpr int inputExitCode = 66;
constexpr int internalExitCode = 70;

enum class Mode { summary, verifyOnly, digestOnly, disassemble };

struct Options {
    bool help = false;
    bool version = false;
    Mode mode = Mode::summary;
    bool selectedMode = false;
    luax::Opt<std::filesystem::path> input;
    luax::Str error;
};

struct Stats {
    luax::usize protos = 0;
    luax::usize instructionWords = 0;
    luax::usize pseudoWords = 0;
    luax::usize constants = 0;
    luax::usize debugEntries = 0;
    luax::usize maxDepth = 0;
    luax::usize maxStackSlots = 0;
};

void usage(luax::StrView program) {
    std::cout << "Usage: " << program << " [option] input.lux\n"
              << "Options:\n"
              << "  -h, --help       Show this help\n"
              << "  -v, --version    Show the bytecode tool version\n"
              << "  --verify-only    Verify LUX3 and print one canonical result line\n"
              << "  --digest-only    Print only the SHA-256 digest\n"
              << "  --disassemble    Print summary plus stable Proto/opcode records\n";
}

[[nodiscard]] Options parse(luax::Span<char* const> arguments) {
    Options options;
    bool positionalOnly = false;
    auto selectMode = [&](Mode mode, luax::StrView name) {
        if (options.selectedMode) {
            options.error = "only one output mode may be selected";
        } else {
            options.mode = mode;
            options.selectedMode = true;
        }
        (void)name;
    };
    for (luax::usize index = 1; index < arguments.size() && options.error.empty(); ++index) {
        const luax::StrView argument = arguments[index] != nullptr ? arguments[index] : "";
        if (!positionalOnly && argument == "--") {
            positionalOnly = true;
        } else if (!positionalOnly && (argument == "-h" || argument == "--help")) {
            options.help = true;
        } else if (!positionalOnly && (argument == "-v" || argument == "--version")) {
            options.version = true;
        } else if (!positionalOnly && argument == "--verify-only") {
            selectMode(Mode::verifyOnly, argument);
        } else if (!positionalOnly && argument == "--digest-only") {
            selectMode(Mode::digestOnly, argument);
        } else if (!positionalOnly && argument == "--disassemble") {
            selectMode(Mode::disassemble, argument);
        } else if (!positionalOnly && argument.starts_with('-')) {
            options.error = "unrecognized option: " + luax::Str(argument);
        } else if (!options.input) {
            options.input = std::filesystem::path(argument);
        } else {
            options.error = "only one input file may be selected";
        }
    }
    return options;
}

[[nodiscard]] luax::usize countPseudoWords(const luax::core::Proto& proto) {
    luax::usize count = 0;
    luax::usize remaining = 0;
    for (luax::core::Instruction word : proto.getCode()) {
        if (remaining != 0) {
            --remaining;
            ++count;
            continue;
        }
        const luax::core::OpCode opcode = luax::core::GET_OPCODE(word);
        if (opcode == luax::core::OpCode::SETLIST && luax::core::GETARG_C(word) == 0) {
            remaining = 1;
        } else if (opcode == luax::core::OpCode::CLOSURE) {
            const luax::usize child = static_cast<luax::usize>(luax::core::GETARG_Bx(word));
            remaining = proto.getSubProto(child)->getNumUpvalues();
        }
    }
    return count;
}

void collectStats(const luax::core::Proto& proto, luax::usize depth, Stats& stats) {
    ++stats.protos;
    stats.instructionWords += proto.getInstructionCount();
    stats.pseudoWords += countPseudoWords(proto);
    stats.constants += proto.getConstantCount();
    stats.debugEntries += proto.getLineInfo().size() + proto.getLocVarCount() + proto.getUpvalueNameCount();
    stats.maxDepth = std::max(stats.maxDepth, depth);
    stats.maxStackSlots = std::max(stats.maxStackSlots, static_cast<luax::usize>(proto.getMaxStackSize()));
    for (luax::usize index = 0; index < proto.getSubProtoCount(); ++index) {
        collectStats(*proto.getSubProto(index), depth + 1, stats);
    }
}

[[nodiscard]] luax::Str hexBytes(luax::Span<const std::byte> bytes) {
    constexpr char digits[] = "0123456789abcdef";
    luax::Str result;
    result.resize(bytes.size() * 2);
    for (luax::usize index = 0; index < bytes.size(); ++index) {
        const unsigned value = std::to_integer<unsigned char>(bytes[index]);
        result[index * 2] = digits[value >> 4U];
        result[index * 2 + 1] = digits[value & 0x0fU];
    }
    return result;
}

[[nodiscard]] luax::Str constantText(const luax::core::Value& value) {
    if (value.isNil()) {
        return "nil";
    }
    if (value.isBoolean()) {
        return value.asBoolean() ? "bool:true" : "bool:false";
    }
    if (value.isInteger()) {
        return "integer:" + std::to_string(value.asInteger());
    }
    if (value.isNumber()) {
        std::ostringstream output;
        output << "number:0x" << std::hex << std::setw(16) << std::setfill('0')
               << std::bit_cast<luax::u64>(value.asNumber());
        return output.str();
    }
    if (value.isString() && value.asString() != nullptr) {
        const luax::core::GCString& string = *value.asString();
        const auto bytes = std::as_bytes(luax::Span<const char>(string.c_str(), string.getLength()));
        return "string:hex:" + hexBytes(bytes);
    }
    if (value.isUserdata() && luax::core::isBuffer(value.asUserdata())) {
        return "buffer:hex:" + hexBytes(luax::core::bufferBytes(*value.asUserdata()));
    }
    return "unsupported";
}

void printInstruction(const luax::core::Instruction word, luax::usize pc) {
    const luax::core::OpCode opcode = luax::core::GET_OPCODE(word);
    const luax::core::OpcodeMetadata& metadata = luax::core::opcodeMetadata(opcode);
    std::cout << "  code[" << pc << "]=" << metadata.name << " A=" << luax::core::GETARG_A(word);
    switch (metadata.mode) {
    case luax::core::OpMode::iABC:
        std::cout << " B=" << luax::core::GETARG_B(word) << " C=" << luax::core::GETARG_C(word);
        break;
    case luax::core::OpMode::iABx:
        std::cout << " Bx=" << luax::core::GETARG_Bx(word);
        break;
    case luax::core::OpMode::iAsBx:
        std::cout << " sBx=" << luax::core::GETARG_sBx(word);
        break;
    }
    std::cout << '\n';
}

void disassemble(const luax::core::Proto& proto, luax::usize depth, luax::usize& nextId) {
    const luax::usize id = nextId++;
    std::cout << "proto=" << id << " depth=" << depth << " params=" << static_cast<unsigned>(proto.getNumParams())
              << " vararg=" << static_cast<unsigned>(proto.getVarargFlags())
              << " stack=" << static_cast<unsigned>(proto.getMaxStackSize())
              << " upvalues=" << static_cast<unsigned>(proto.getNumUpvalues())
              << " constants=" << proto.getConstantCount() << " children=" << proto.getSubProtoCount() << '\n';
    for (luax::usize index = 0; index < proto.getConstantCount(); ++index) {
        std::cout << "  constant[" << index << "]=" << constantText(proto.getConstant(index)) << '\n';
    }
    luax::usize dataWords = 0;
    luax::StrView dataKind;
    for (luax::usize pc = 0; pc < proto.getInstructionCount(); ++pc) {
        const luax::core::Instruction word = proto.getInstruction(pc);
        if (dataWords != 0) {
            std::cout << "  data[" << pc << "]=" << dataKind << ":0x" << std::hex << std::setw(8) << std::setfill('0')
                      << word << std::dec << std::setfill(' ') << '\n';
            --dataWords;
            continue;
        }
        printInstruction(word, pc);
        const luax::core::OpCode opcode = luax::core::GET_OPCODE(word);
        if (opcode == luax::core::OpCode::SETLIST && luax::core::GETARG_C(word) == 0) {
            dataWords = 1;
            dataKind = "setlist";
        } else if (opcode == luax::core::OpCode::CLOSURE) {
            const luax::usize child = static_cast<luax::usize>(luax::core::GETARG_Bx(word));
            dataWords = proto.getSubProto(child)->getNumUpvalues();
            dataKind = "capture";
        }
    }
    for (luax::usize index = 0; index < proto.getSubProtoCount(); ++index) {
        disassemble(*proto.getSubProto(index), depth + 1, nextId);
    }
}

void printSummary(luax::u32 languageVersion, luax::StrView digest, luax::usize bytes, const Stats& stats) {
    std::cout << "format=LUX3\n"
              << "language_version=" << languageVersion << '\n'
              << "sha256=" << digest << '\n'
              << "bytes=" << bytes << '\n'
              << "protos=" << stats.protos << '\n'
              << "instruction_words=" << stats.instructionWords << '\n'
              << "executable_instructions=" << stats.instructionWords - stats.pseudoWords << '\n'
              << "pseudo_words=" << stats.pseudoWords << '\n'
              << "constants=" << stats.constants << '\n'
              << "debug_entries=" << stats.debugEntries << '\n'
              << "max_proto_depth=" << stats.maxDepth << '\n'
              << "max_stack_slots=" << stats.maxStackSlots << '\n';
}

[[nodiscard]] int inspect(const Options& options) {
    if (!options.input) {
        std::cerr << "luax-bytecode: an input file is required\n";
        return usageExitCode;
    }
    luax::Vec<std::byte> bytes;
    luax::Str fileError;
    if (!luax::core::ToolSupport::readFile(*options.input, maxInputBytes, bytes, fileError)) {
        std::cerr << "luax-bytecode: " << fileError << '\n';
        return inputExitCode;
    }
    const luax::Str digest = luax::core::ToolSupport::sha256Hex(bytes);
    if (options.mode == Mode::digestOnly) {
        std::cout << "sha256:" << digest << '\n';
        return 0;
    }

    luax::core::Proto* root = nullptr;
    try {
        const luax::u32 languageVersion = luax::core::inspectBinaryChunkLanguageVersion(bytes);
        luax::core::EngineContext context(std::make_shared<std::pmr::unsynchronized_pool_resource>());
        root = luax::core::readBinaryChunk(bytes, context.globalState());
        auto verified = luax::core::BytecodeVerifier::verify(*root);
        if (!verified) {
            std::cerr << "luax-bytecode: bytecode verification failed: " << verified.error() << '\n';
            context.gc().removeRoot(root);
            return dataExitCode;
        }
        Stats stats;
        collectStats(*root, 1, stats);
        if (options.mode == Mode::verifyOnly) {
            std::cout << "verified=LUX3 language_version=" << languageVersion << " sha256=" << digest << '\n';
        } else {
            printSummary(languageVersion, digest, bytes.size(), stats);
            if (options.mode == Mode::disassemble) {
                luax::usize nextId = 0;
                disassemble(*root, 1, nextId);
            }
        }
        context.gc().removeRoot(root);
        root = nullptr;
        return 0;
    } catch (const luax::core::BinaryChunkError& error) {
        std::cerr << "luax-bytecode: rejected bytecode: " << error.what() << '\n';
        return dataExitCode;
    } catch (const std::exception& error) {
        std::cerr << "luax-bytecode: internal error: " << error.what() << '\n';
        return internalExitCode;
    }
}

} // 命名空间

int main(int argc, char** argv) {
    const luax::Span<char* const> arguments(argv, argc > 0 ? static_cast<luax::usize>(argc) : 0);
    const Options options = parse(arguments);
    const luax::StrView program =
        arguments.empty() || arguments.front() == nullptr ? "luax-bytecode" : arguments.front();
    if (!options.error.empty()) {
        std::cerr << "luax-bytecode: " << options.error << '\n';
        usage(program);
        return usageExitCode;
    }
    if (options.help) {
        usage(program);
        return 0;
    }
    if (options.version) {
        std::cout << "Luax bytecode 0.1.0 (LUX3)\n";
        return 0;
    }
    return inspect(options);
}
