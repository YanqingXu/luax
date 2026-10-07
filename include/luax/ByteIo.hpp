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

/** 稳定的 Luax 字节码格式标识；已发布的值不得重新定义。 */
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
 * 借用的源码片段，其字节仍由提供方拥有。
 * 回调返回后，字节必须保持有效且不变，直到
 * 下一次提供方回调开始或同步 API 调用结束，
 * 以先发生者为准。Luax 在请求下一片段之前会复制当前片段。
 * 可以复用提供方持有的临时缓冲区，但不能使用回调内的局部缓冲区。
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

/** 仅可移动的类型化接口，用于替代无类型的源码读取回调。 */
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

    /** 在消费此提供方的整个同步 API 调用期间借用字节。 */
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
 * 仅可移动的类型化有界字节码输出目标。字节区间只在
 * 回调期间借用，如需保留，必须复制。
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

} // 命名空间 luax
