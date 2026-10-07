#pragma once

#include <luax/Types.hpp>
#include <luax/Error.hpp>
#include <luax/MoveOnlyFunction.hpp>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

namespace luax {

/** Stable Luax bytecode format identity. Published values are never redefined. */
enum class BytecodeFormatVersion : u8 {
    lux3 = 3,
};

enum class BytecodeEndianness : u8 {
    little = 1,
};

inline constexpr BytecodeFormatVersion currentBytecodeFormat = BytecodeFormatVersion::lux3;
inline constexpr StrView bytecodeFormatMarker = "LUX3";
inline constexpr BytecodeEndianness bytecodeEndianness = BytecodeEndianness::little;
inline constexpr u8 bytecodeIntegerBytes = 8;
inline constexpr u8 bytecodeWordBytes = 4;
inline constexpr u8 bytecodeInstructionBytes = 4;
inline constexpr u8 bytecodeNumberBytes = 8;
inline constexpr u8 bytecodeExactIntegerFeature = 0x01;
inline constexpr u8 bytecodeBufferConstantFeature = 0x02;
inline constexpr u8 bytecodeRequiredFeatures =
    bytecodeExactIntegerFeature | bytecodeBufferConstantFeature;
inline constexpr u8 bytecodeIntegerConstantTag = 9;
inline constexpr u8 bytecodeBufferConstantTag = 11;

namespace detail {
class ByteIoAccess;
}

/**
 * A borrowed source fragment. The provider retains ownership of its bytes.
 * After the callback returns, the bytes must remain valid and unchanged until
 * the next provider callback begins or the synchronous API call completes,
 * whichever comes first. Luax snapshots every fragment before requesting another.
 * Provider-owned scratch buffers can be reused; callback-local buffers cannot.
 */
class SourceChunk {
public:
    [[nodiscard]] static SourceChunk data(std::span<const std::byte> bytes) noexcept {
        return SourceChunk(bytes, false);
    }

    [[nodiscard]] static SourceChunk end() noexcept {
        return SourceChunk({}, true);
    }

    [[nodiscard]] bool isEnd() const noexcept {
        return end_;
    }

    [[nodiscard]] std::span<const std::byte> bytes() const noexcept {
        return bytes_;
    }

private:
    SourceChunk(std::span<const std::byte> bytes, bool end) noexcept : bytes_(bytes), end_(end) {}

    std::span<const std::byte> bytes_;
    bool end_ = false;
};

/** Move-only, typed replacement for an untyped source-reader callback. */
class SourceProvider {
public:
    using Callback = MoveOnlyFunction<Result<SourceChunk>()>;

    SourceProvider() noexcept = default;

    template <typename Function>
        requires(!std::same_as<std::remove_cvref_t<Function>, SourceProvider> &&
                 std::same_as<std::invoke_result_t<Function&>, Result<SourceChunk>>)
    SourceProvider(Function&& function) : callback_(std::forward<Function>(function)) {}

    SourceProvider(const SourceProvider&) = delete;
    SourceProvider& operator=(const SourceProvider&) = delete;
    SourceProvider(SourceProvider&&) noexcept = default;
    SourceProvider& operator=(SourceProvider&&) noexcept = default;

    /** Borrows bytes for the entire synchronous API call that consumes this provider. */
    [[nodiscard]] static SourceProvider fromBytes(std::span<const std::byte> bytes) {
        return SourceProvider([bytes, published = false]() mutable -> Result<SourceChunk> {
            if (published) {
                return SourceChunk::end();
            }
            published = true;
            return SourceChunk::data(bytes);
        });
    }

    [[nodiscard]] explicit operator bool() const noexcept {
        return static_cast<bool>(callback_);
    }

private:
    friend class detail::ByteIoAccess;
    Callback callback_;
};

/**
 * Move-only, typed destination for bounded bytecode output. The byte span is
 * borrowed for the duration of the callback and must be copied to retain it.
 */
class BinarySink {
public:
    using Callback = MoveOnlyFunction<Status(std::span<const std::byte>)>;

    BinarySink() noexcept = default;

    template <typename Function>
        requires(!std::same_as<std::remove_cvref_t<Function>, BinarySink> &&
                 std::same_as<std::invoke_result_t<Function&, std::span<const std::byte>>, Status>)
    BinarySink(Function&& function) : callback_(std::forward<Function>(function)) {}

    BinarySink(const BinarySink&) = delete;
    BinarySink& operator=(const BinarySink&) = delete;
    BinarySink(BinarySink&&) noexcept = default;
    BinarySink& operator=(BinarySink&&) noexcept = default;

    [[nodiscard]] explicit operator bool() const noexcept {
        return static_cast<bool>(callback_);
    }

private:
    friend class detail::ByteIoAccess;
    Callback callback_;
};

static_assert(!std::is_copy_constructible_v<SourceProvider>);
static_assert(std::is_nothrow_move_constructible_v<SourceProvider>);
static_assert(!std::is_copy_constructible_v<BinarySink>);
static_assert(std::is_nothrow_move_constructible_v<BinarySink>);

} // namespace luax
