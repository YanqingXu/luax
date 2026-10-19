#include "bytecode/opcode.hpp"
#include "core/buffer.hpp"
#include "core/function.hpp"
#include "core/userdata.hpp"
#include "core/value.hpp"
#include "runtime/bytecode_verifier.hpp"
#include "runtime/runtime_services.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <memory_resource>

namespace {

void initializeProto(luax::core::Proto& proto, std::uint8_t metadata) {
    proto.setMaxStackSize(static_cast<luax::u8>((metadata % 255U) + 1U));
    proto.setNumParams(static_cast<luax::u8>((metadata >> 2U) % 8U));
    proto.setNumUpvalues(static_cast<luax::u8>((metadata >> 5U) % 4U));
    proto.setVarargFlags(static_cast<luax::u8>(metadata & 7U));
}

} // 命名空间

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    constexpr std::size_t kMaxInput = 64 * 1024;
    if (data == nullptr || size > kMaxInput) {
        return 0;
    }

    try {
        luax::core::EngineContext context(std::make_shared<std::pmr::unsynchronized_pool_resource>());
        luax::core::Proto root(&context.allocator());
        const std::uint8_t metadata = size == 0 ? 0 : data[0];
        initializeProto(root, metadata);

        const std::size_t constantCount = size < 2 ? 0 : data[1] % 32U;
        for (std::size_t index = 0; index < constantCount; ++index) {
            const std::uint8_t byte = data[(index + 2U) % size];
            switch (byte % 6U) {
                case 0:
                    root.appendConstantSlot(luax::core::Value());
                    break;
                case 1:
                    root.appendConstantSlot(luax::core::Value((byte & 4U) != 0));
                    break;
                case 2:
                    root.appendConstantSlot(luax::core::Value(static_cast<luax::core::LuaNumber>(byte)));
                    break;
                case 3:
                    root.appendConstantSlot(luax::core::Value(static_cast<luax::core::LuaInteger>(static_cast<std::int8_t>(byte))));
                    break;
                case 4: {
                    const char character = static_cast<char>(byte);
                    root.appendConstantSlot(luax::core::Value(context.strings().intern(&character, 1)));
                    break;
                }
                case 5: {
                    const luax::usize payloadSize = static_cast<luax::usize>((byte >> 5U) + 1U);
                    luax::core::Userdata* buffer = context.gc().create<luax::core::Userdata>(payloadSize);
                    luax::core::initializeBuffer(*buffer);
                    std::fill(luax::core::mutableBufferBytes(*buffer).begin(), luax::core::mutableBufferBytes(*buffer).end(),
                              std::byte{byte});
                    root.appendConstantSlot(luax::core::Value(buffer));
                    break;
                }
                default:
                    break;
            }
        }

        const std::size_t codeOffset = std::min<std::size_t>(2, size);
        const std::size_t instructionCount = (size - codeOffset) / sizeof(luax::core::Instruction);
        for (std::size_t index = 0; index < instructionCount; ++index) {
            luax::core::Instruction instruction = 0;
            std::memcpy(&instruction, data + codeOffset + index * sizeof(instruction), sizeof(instruction));
            root.addInstruction(instruction);
        }
        if (root.getInstructionCount() == 0) {
            root.addInstruction(luax::core::CREATE_ABC(luax::core::OpCode::RETURN, 0, 1, 0));
        }

        if ((metadata & 0x80U) != 0) {
            luax::core::Proto* child = context.gc().create<luax::core::Proto>();
            initializeProto(*child, static_cast<std::uint8_t>(metadata ^ 0x5aU));
            child->addInstruction(luax::core::CREATE_ABC(luax::core::OpCode::RETURN, 0, 1, 0));
            root.addProto(child);
        }

        if ((metadata & 0x40U) != 0) {
            const std::size_t lines = (metadata & 0x20U) != 0 ? root.getInstructionCount()
                                                              : root.getInstructionCount() / 2U;
            for (std::size_t index = 0; index < lines; ++index) {
                root.getLineInfo().push_back(static_cast<luax::i32>(index));
            }
        }

        luax::core::BytecodeVerifierLimits limits;
        limits.maxProtoDepth = 8;
        limits.maxProtoCount = 8;
        limits.maxInstructionCount = 16 * 1024;
        limits.maxConstantCount = 1024;
        limits.maxDebugEntries = 16 * 1024;
        limits.maxStackSlots = luax::core::MAXARG_A;
        limits.maxVerificationWork = 64 * 1024;
        (void)luax::core::BytecodeVerifier::verify(root, limits);
    } catch (...) {
        // 分配失败和资源上限失败是模糊测试的有效结果。
    }
    return 0;
}
