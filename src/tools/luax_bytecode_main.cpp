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

constexpr std::size_t maxInputBytes = 1024 * 1024;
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
    std::optional<std::filesystem::path> input;
    std::string error;
};

struct Stats {
    std::size_t protos = 0;
    std::size_t instructionWords = 0;
    std::size_t pseudoWords = 0;
    std::size_t constants = 0;
    std::size_t debugEntries = 0;
    std::size_t maxDepth = 0;
    std::size_t maxStackSlots = 0;
};

void usage(std::string_view program) {
    std::cout << "Usage: " << program << " [option] input.lux\n"
              << "Options:\n"
              << "  -h, --help       Show this help\n"
              << "  -v, --version    Show the bytecode tool version\n"
              << "  --verify-only    Verify LUX3 and print one canonical result line\n"
              << "  --digest-only    Print only the SHA-256 digest\n"
              << "  --disassemble    Print summary plus stable Proto/opcode records\n";
}

[[nodiscard]] Options parse(std::span<char* const> arguments) {
    Options options;
    bool positionalOnly = false;
    auto selectMode = [&](Mode mode, std::string_view name) {
        if (options.selectedMode) {
            options.error = "only one output mode may be selected";
        } else {
            options.mode = mode;
            options.selectedMode = true;
        }
        (void)name;
    };
    for (std::size_t index = 1; index < arguments.size() && options.error.empty(); ++index) {
        const std::string_view argument = arguments[index] != nullptr ? arguments[index] : "";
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
            options.error = "unrecognized option: " + std::string(argument);
        } else if (!options.input) {
            options.input = std::filesystem::path(argument);
        } else {
            options.error = "only one input file may be selected";
        }
    }
    return options;
}

[[nodiscard]] std::size_t countPseudoWords(const Lua::Proto& proto) {
    std::size_t count = 0;
    std::size_t remaining = 0;
    for (Lua::Instruction word : proto.getCode()) {
        if (remaining != 0) {
            --remaining;
            ++count;
            continue;
        }
        const Lua::OpCode opcode = Lua::GET_OPCODE(word);
        if (opcode == Lua::OpCode::SETLIST && Lua::GETARG_C(word) == 0) {
            remaining = 1;
        } else if (opcode == Lua::OpCode::CLOSURE) {
            const std::size_t child = static_cast<std::size_t>(Lua::GETARG_Bx(word));
            remaining = proto.getSubProto(child)->getNumUpvalues();
        }
    }
    return count;
}

void collectStats(const Lua::Proto& proto, std::size_t depth, Stats& stats) {
    ++stats.protos;
    stats.instructionWords += proto.getInstructionCount();
    stats.pseudoWords += countPseudoWords(proto);
    stats.constants += proto.getConstantCount();
    stats.debugEntries += proto.getLineInfo().size() + proto.getLocVarCount() + proto.getUpvalueNameCount();
    stats.maxDepth = std::max(stats.maxDepth, depth);
    stats.maxStackSlots = std::max(stats.maxStackSlots, static_cast<std::size_t>(proto.getMaxStackSize()));
    for (std::size_t index = 0; index < proto.getSubProtoCount(); ++index) {
        collectStats(*proto.getSubProto(index), depth + 1, stats);
    }
}

[[nodiscard]] std::string hexBytes(std::span<const std::byte> bytes) {
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    result.resize(bytes.size() * 2);
    for (std::size_t index = 0; index < bytes.size(); ++index) {
        const unsigned value = std::to_integer<unsigned char>(bytes[index]);
        result[index * 2] = digits[value >> 4U];
        result[index * 2 + 1] = digits[value & 0x0fU];
    }
    return result;
}

[[nodiscard]] std::string constantText(const Lua::Value& value) {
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
               << std::bit_cast<std::uint64_t>(value.asNumber());
        return output.str();
    }
    if (value.isString() && value.asString() != nullptr) {
        const Lua::GCString& string = *value.asString();
        const auto bytes = std::as_bytes(std::span(string.c_str(), string.getLength()));
        return "string:hex:" + hexBytes(bytes);
    }
    if (value.isUserdata() && Lua::isBuffer(value.asUserdata())) {
        return "buffer:hex:" + hexBytes(Lua::bufferBytes(*value.asUserdata()));
    }
    return "unsupported";
}

void printInstruction(const Lua::Instruction word, std::size_t pc) {
    const Lua::OpCode opcode = Lua::GET_OPCODE(word);
    const Lua::OpcodeMetadata& metadata = Lua::opcodeMetadata(opcode);
    std::cout << "  code[" << pc << "]=" << metadata.name << " A=" << Lua::GETARG_A(word);
    switch (metadata.mode) {
    case Lua::OpMode::iABC:
        std::cout << " B=" << Lua::GETARG_B(word) << " C=" << Lua::GETARG_C(word);
        break;
    case Lua::OpMode::iABx:
        std::cout << " Bx=" << Lua::GETARG_Bx(word);
        break;
    case Lua::OpMode::iAsBx:
        std::cout << " sBx=" << Lua::GETARG_sBx(word);
        break;
    }
    std::cout << '\n';
}

void disassemble(const Lua::Proto& proto, std::size_t depth, std::size_t& nextId) {
    const std::size_t id = nextId++;
    std::cout << "proto=" << id << " depth=" << depth << " params=" << static_cast<unsigned>(proto.getNumParams())
              << " vararg=" << static_cast<unsigned>(proto.getVarargFlags())
              << " stack=" << static_cast<unsigned>(proto.getMaxStackSize())
              << " upvalues=" << static_cast<unsigned>(proto.getNumUpvalues())
              << " constants=" << proto.getConstantCount() << " children=" << proto.getSubProtoCount() << '\n';
    for (std::size_t index = 0; index < proto.getConstantCount(); ++index) {
        std::cout << "  constant[" << index << "]=" << constantText(proto.getConstant(index)) << '\n';
    }
    std::size_t dataWords = 0;
    std::string_view dataKind;
    for (std::size_t pc = 0; pc < proto.getInstructionCount(); ++pc) {
        const Lua::Instruction word = proto.getInstruction(pc);
        if (dataWords != 0) {
            std::cout << "  data[" << pc << "]=" << dataKind << ":0x" << std::hex << std::setw(8) << std::setfill('0')
                      << word << std::dec << std::setfill(' ') << '\n';
            --dataWords;
            continue;
        }
        printInstruction(word, pc);
        const Lua::OpCode opcode = Lua::GET_OPCODE(word);
        if (opcode == Lua::OpCode::SETLIST && Lua::GETARG_C(word) == 0) {
            dataWords = 1;
            dataKind = "setlist";
        } else if (opcode == Lua::OpCode::CLOSURE) {
            const std::size_t child = static_cast<std::size_t>(Lua::GETARG_Bx(word));
            dataWords = proto.getSubProto(child)->getNumUpvalues();
            dataKind = "capture";
        }
    }
    for (std::size_t index = 0; index < proto.getSubProtoCount(); ++index) {
        disassemble(*proto.getSubProto(index), depth + 1, nextId);
    }
}

void printSummary(Lua::LanguageProfile profile, std::string_view digest, std::size_t bytes, const Stats& stats) {
    std::cout << "format=LUX3\n"
              << "profile=" << Lua::languageProfileName(profile) << '\n'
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
    std::vector<std::byte> bytes;
    std::string fileError;
    if (!Lua::ToolSupport::readFile(*options.input, maxInputBytes, bytes, fileError)) {
        std::cerr << "luax-bytecode: " << fileError << '\n';
        return inputExitCode;
    }
    const std::string digest = Lua::ToolSupport::sha256Hex(bytes);
    if (options.mode == Mode::digestOnly) {
        std::cout << "sha256:" << digest << '\n';
        return 0;
    }

    Lua::Proto* root = nullptr;
    try {
        const Lua::LanguageProfile profile = Lua::inspectBinaryChunkLanguageProfile(bytes);
        Lua::EngineContext context(std::make_shared<std::pmr::unsynchronized_pool_resource>());
        root = Lua::readBinaryChunk(bytes, context.globalState(), profile);
        auto verified = Lua::BytecodeVerifier::verify(*root);
        if (!verified) {
            std::cerr << "luax-bytecode: bytecode verification failed: " << verified.error() << '\n';
            context.gc().removeRoot(root);
            return dataExitCode;
        }
        Stats stats;
        collectStats(*root, 1, stats);
        if (options.mode == Mode::verifyOnly) {
            std::cout << "verified=LUX3 profile=" << Lua::languageProfileName(profile) << " sha256=" << digest << '\n';
        } else {
            printSummary(profile, digest, bytes.size(), stats);
            if (options.mode == Mode::disassemble) {
                std::size_t nextId = 0;
                disassemble(*root, 1, nextId);
            }
        }
        context.gc().removeRoot(root);
        root = nullptr;
        return 0;
    } catch (const Lua::BinaryChunkError& error) {
        std::cerr << "luax-bytecode: rejected bytecode: " << error.what() << '\n';
        return dataExitCode;
    } catch (const std::exception& error) {
        std::cerr << "luax-bytecode: internal error: " << error.what() << '\n';
        return internalExitCode;
    }
}

} // namespace

int main(int argc, char** argv) {
    const std::span<char* const> arguments(argv, argc > 0 ? static_cast<std::size_t>(argc) : 0);
    const Options options = parse(arguments);
    const std::string_view program =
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
