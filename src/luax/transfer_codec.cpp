#include <luax/TransferCodec.hpp>

#include <array>
#include <bit>
#include <new>
#include <stdexcept>

namespace luax {
namespace {
// LXT v1 标签独立冻结，不受未来新增 TransferValueKind 的影响。
static_assert(static_cast<unsigned>(TransferValueKind::nil) == 0 &&
              static_cast<unsigned>(TransferValueKind::boolean) == 1 &&
              static_cast<unsigned>(TransferValueKind::number) == 2 &&
              static_cast<unsigned>(TransferValueKind::string) == 3 &&
              static_cast<unsigned>(TransferValueKind::integer) == 4 &&
              static_cast<unsigned>(TransferValueKind::tagged_scalar) == 5 &&
              static_cast<unsigned>(TransferValueKind::buffer) == 6 &&
              static_cast<unsigned>(TransferValueKind::array) == 7 &&
              static_cast<unsigned>(TransferValueKind::object) == 8);
constexpr luax::Arr<std::byte, 4> header{std::byte{'L'}, std::byte{'X'}, std::byte{'T'}, std::byte{1}};
struct Failure {
    Error error;
};
[[noreturn]] void invalid(luax::CharPtr message) {
    throw Failure{{ErrorCode::invalid_argument, ErrorPhase::loading, message}};
}
[[noreturn]] void limited(luax::CharPtr message) {
    throw Failure{{ErrorCode::resource_limit, ErrorPhase::execution, message, StopReason::memory_limit}};
}
void configuration(const TransferValueLimits& limits) {
    if (limits.maxDepth == 0 || limits.maxDepth > 256)
        invalid("Transfer codec maxDepth must be in [1, 256]");
}
void append(Buffer& output, luax::u64 value, unsigned width = 8) {
    for (unsigned i = 0; i < width; ++i)
        output.push_back(std::byte((value >> (i * 8)) & 255));
}
void encodeNode(Buffer& output, const TransferValue& value) {
    append(output, static_cast<luax::u8>(value.kind()), 1);
    switch (value.kind()) {
    case TransferValueKind::nil:
        break;
    case TransferValueKind::boolean:
        append(output, *value.booleanIf() ? 1 : 0, 1);
        break;
    case TransferValueKind::integer:
        append(output, std::bit_cast<luax::u64>(*value.integerIf()));
        break;
    case TransferValueKind::number:
        append(output, std::bit_cast<luax::u64>(*value.numberIf()));
        break;
    case TransferValueKind::tagged_scalar: {
        const auto& tag = *value.taggedScalarIf();
        if (!tag.type.id || !tag.type.version)
            invalid("Transfer codec invalid TypeTag");
        append(output, tag.type.id, 4);
        append(output, tag.type.version, 4);
        append(output, tag.bits);
        break;
    }
    case TransferValueKind::string: {
        const auto& text = *value.stringIf();
        append(output, text.size());
        const auto bytes = std::as_bytes(luax::Span<const char>(text.data(), text.size()));
        output.insert(output.end(), bytes.begin(), bytes.end());
        break;
    }
    case TransferValueKind::buffer: {
        const auto& bytes = *value.bufferIf();
        append(output, bytes.size());
        output.insert(output.end(), bytes.begin(), bytes.end());
        break;
    }
    case TransferValueKind::array:
        append(output, value.arrayIf()->size());
        for (const auto& child : *value.arrayIf())
            encodeNode(output, child);
        break;
    case TransferValueKind::object: {
        const auto keys = value.objectKeys();
        const auto children = value.objectValues();
        append(output, keys.size());
        for (luax::usize i = 0; i < keys.size(); ++i) {
            append(output, keys[i].size());
            auto bytes = std::as_bytes(luax::Span<const char>(keys[i].data(), keys[i].size()));
            output.insert(output.end(), bytes.begin(), bytes.end());
            encodeNode(output, children[i]);
        }
        break;
    }
    }
}
class Reader {
public:
    Reader(luax::Span<const std::byte> bytes, const TransferValueLimits& limits) : bytes_(bytes), limits_(limits) {}
    TransferValue decode() {
        auto result = node(1);
        if (position_ != bytes_.size())
            invalid("Transfer codec trailing bytes");
        return result;
    }

private:
    void charge(luax::u64& total, luax::u64 amount, luax::u64 limit, luax::CharPtr message) {
        if (!detail::addWithin(total, amount, limit))
            limited(message);
    }
    luax::Span<const std::byte> takeBytes(luax::u64 count) {
        if (count > bytes_.size() - position_)
            invalid("Transfer codec truncated input");
        charge(stats_.logicalBytes, count, limits_.maxTotalBytes, "Transfer codec byte limit");
        auto part = bytes_.subspan(position_, static_cast<luax::usize>(count));
        position_ += part.size();
        return part;
    }
    luax::u64 unsignedValue(unsigned width = 8) {
        auto part = takeBytes(width);
        luax::u64 value = 0;
        for (unsigned i = 0; i < width; ++i)
            value |= luax::u64(std::to_integer<unsigned>(part[i])) << (i * 8);
        return value;
    }
    luax::Str text(bool key = false) {
        const auto size = unsignedValue();
        if (key && size > limits_.maxObjectKeyBytes)
            limited("Transfer codec object key limit");
        charge(stats_.stringBytes, size, limits_.maxStringBytes, "Transfer codec string limit");
        auto bytes = takeBytes(size);
        return {reinterpret_cast<luax::CharPtr>(bytes.data()), bytes.size()};
    }
    luax::u64 count(bool object) {
        const auto result = unsignedValue();
        auto& total = object ? stats_.objectEntries : stats_.arrayElements;
        charge(total, result, object ? limits_.maxObjectEntries : limits_.maxArrayElements,
               "Transfer codec container limit");
        if (result > limits_.maxNodes - stats_.nodes)
            limited("Transfer codec node limit");
        if (result > (bytes_.size() - position_) / (object ? 9 : 1))
            invalid("Transfer codec truncated container");
        return result;
    }
    TransferValue node(luax::u32 depth) {
        if (depth > limits_.maxDepth)
            limited("Transfer codec depth limit");
        charge(stats_.nodes, 1, limits_.maxNodes, "Transfer codec node limit");
        const auto kind = unsignedValue(1);
        switch (static_cast<TransferValueKind>(kind)) {
        case TransferValueKind::nil:
            return TransferValue::nil();
        case TransferValueKind::boolean: {
            auto value = unsignedValue(1);
            if (value > 1)
                invalid("Transfer codec noncanonical boolean");
            return TransferValue::boolean(value != 0);
        }
        case TransferValueKind::integer:
            return TransferValue::integer(std::bit_cast<luax::i64>(unsignedValue()));
        case TransferValueKind::number:
            return TransferValue::number(std::bit_cast<luax::f64>(unsignedValue()));
        case TransferValueKind::tagged_scalar: {
            TypeTag type{static_cast<luax::u32>(unsignedValue(4)), static_cast<luax::u32>(unsignedValue(4))};
            if (!type.id || !type.version)
                invalid("Transfer codec invalid TypeTag");
            return TransferValue::taggedScalar(type, unsignedValue());
        }
        case TransferValueKind::string:
            return TransferValue::string(text());
        case TransferValueKind::buffer: {
            auto size = unsignedValue();
            charge(stats_.bufferBytes, size, limits_.maxBufferBytes, "Transfer codec buffer limit");
            auto bytes = takeBytes(size);
            return TransferValue::buffer(Buffer(bytes.begin(), bytes.end()));
        }
        case TransferValueKind::array: {
            const auto size = count(false);
            TransferValue::Array values;
            values.reserve(static_cast<luax::usize>(size));
            for (luax::u64 i = 0; i < size; ++i)
                values.push_back(node(depth + 1));
            return TransferValue::array(std::move(values));
        }
        case TransferValueKind::object: {
            const auto size = count(true);
            luax::Vec<TransferObjectEntry> entries;
            entries.reserve(static_cast<luax::usize>(size));
            for (luax::u64 i = 0; i < size; ++i) {
                auto key = text(true);
                if (!entries.empty() && !(entries.back().key < key))
                    invalid("Transfer codec object keys not canonical");
                entries.push_back({std::move(key), node(depth + 1)});
            }
            auto result = TransferValue::object(std::move(entries));
            if (!result)
                throw Failure{result.error()};
            return std::move(*result);
        }
        }
        invalid("Transfer codec unknown value tag");
    }
    luax::Span<const std::byte> bytes_;
    const TransferValueLimits& limits_;
    luax::usize position_ = 0;
    TransferValueStats stats_;
};
} // 命名空间
Result<Buffer> encodeTransferValue(const TransferValue& value, const TransferValueLimits& limits) noexcept {
    try {
        configuration(limits);
        auto stats = validateTransferValue(value, limits);
        if (!stats)
            return luax::Unexpect<luax::Error>(stats.error());
        Buffer bytes(header.begin(), header.end());
        if (stats->logicalBytes > bytes.max_size() - header.size())
            limited("Transfer codec output size overflow");
        bytes.reserve(static_cast<luax::usize>(stats->logicalBytes) + header.size());
        encodeNode(bytes, value);
        return bytes;
    } catch (const Failure& failure) {
        return luax::Unexpect<luax::Error>(failure.error);
    } catch (const std::bad_alloc&) {
        return luax::Unexpect<luax::Error>(Error(ErrorCode::resource_limit, ErrorPhase::execution,
                                     "Transfer codec allocation failed", StopReason::memory_limit));
    } catch (const std::length_error&) {
        return luax::Unexpect<luax::Error>(Error(ErrorCode::resource_limit, ErrorPhase::execution, "Transfer codec allocation size",
                                     StopReason::memory_limit));
    }
}
Result<TransferValue> decodeTransferValue(luax::Span<const std::byte> bytes,
                                          const TransferValueLimits& limits) noexcept {
    try {
        configuration(limits);
        if (bytes.size() < header.size() || !std::equal(header.begin(), header.end(), bytes.begin()))
            invalid("Transfer codec unsupported format/version");
        if (bytes.size() - header.size() > limits.maxTotalBytes)
            limited("Transfer codec byte limit");
        return Reader(bytes.subspan(header.size()), limits).decode();
    } catch (const Failure& failure) {
        return luax::Unexpect<luax::Error>(failure.error);
    } catch (const std::bad_alloc&) {
        return luax::Unexpect<luax::Error>(Error(ErrorCode::resource_limit, ErrorPhase::loading, "Transfer codec allocation failed",
                                     StopReason::memory_limit));
    } catch (const std::length_error&) {
        return luax::Unexpect<luax::Error>(Error(ErrorCode::resource_limit, ErrorPhase::loading, "Transfer codec allocation size",
                                     StopReason::memory_limit));
    }
}
} // 命名空间 luax
