#pragma once

#include <luax/Types.hpp>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace luax {

enum class ValueKind {
    nil,
    boolean,
    number,
    string,
    integer,
    tagged_scalar,
    buffer,
    object_handle,
};

using Buffer = std::vector<std::byte>;

struct TypeTag {
    u32 id = 0;
    u32 version = 0;

    friend constexpr bool operator==(const TypeTag&, const TypeTag&) noexcept = default;
};

struct TaggedScalar {
    TypeTag type;
    u64 bits = 0;

    friend constexpr bool operator==(const TaggedScalar&, const TaggedScalar&) noexcept = default;
};

struct TaggedScalarType {
    TypeTag type;
    std::string name;
    u8 bitWidth = 64;
};

/**
 * Detached identity for a Host-owned object. The VM stores only these value fields; it never
 * stores, owns, or exposes the corresponding C++ object address.
 */
struct ObjectHandle {
    TypeTag type;
    u32 slot = 0;
    u32 generation = 0;
    u32 ownerShard = 0;
    u32 moduleEpoch = 0;
    u64 capabilityMask = 0;

    [[nodiscard]] constexpr bool structurallyValid() const noexcept {
        return type.id != 0 && type.version != 0 && generation != 0;
    }

    friend constexpr bool operator==(const ObjectHandle&, const ObjectHandle&) noexcept = default;
};

class ValueView;

class OwnedValue {
public:
    OwnedValue() noexcept = default;

    [[nodiscard]] static OwnedValue nil() noexcept {
        return {};
    }

    [[nodiscard]] static OwnedValue boolean(bool value) {
        return OwnedValue(Storage(value));
    }

    [[nodiscard]] static OwnedValue number(f64 value) {
        return OwnedValue(Storage(value));
    }

    [[nodiscard]] static OwnedValue string(std::string value) {
        return OwnedValue(Storage(std::move(value)));
    }

    [[nodiscard]] static OwnedValue integer(i64 value) {
        return OwnedValue(Storage(value));
    }

    [[nodiscard]] static OwnedValue taggedScalar(TypeTag type, u64 bits) {
        return OwnedValue(Storage(TaggedScalar{type, bits}));
    }

    [[nodiscard]] static OwnedValue taggedScalar(TaggedScalar value) {
        return OwnedValue(Storage(value));
    }

    [[nodiscard]] static OwnedValue buffer(Buffer value) {
        return OwnedValue(Storage(std::move(value)));
    }

    [[nodiscard]] static OwnedValue objectHandle(ObjectHandle value) {
        return OwnedValue(Storage(value));
    }

    [[nodiscard]] ValueKind kind() const noexcept {
        switch (storage_.index()) {
        case 0:
            return ValueKind::nil;
        case 1:
            return ValueKind::boolean;
        case 2:
            return ValueKind::number;
        case 3:
            return ValueKind::string;
        case 4:
            return ValueKind::integer;
        case 5:
            return ValueKind::tagged_scalar;
        case 6:
            return ValueKind::buffer;
        case 7:
            return ValueKind::object_handle;
        }
        return ValueKind::nil;
    }

    [[nodiscard]] bool isNil() const noexcept {
        return std::holds_alternative<std::monostate>(storage_);
    }

    [[nodiscard]] const bool* booleanIf() const noexcept {
        return std::get_if<bool>(&storage_);
    }

    [[nodiscard]] const f64* numberIf() const noexcept {
        return std::get_if<f64>(&storage_);
    }

    [[nodiscard]] const std::string* stringIf() const noexcept {
        return std::get_if<std::string>(&storage_);
    }

    [[nodiscard]] const i64* integerIf() const noexcept {
        return std::get_if<i64>(&storage_);
    }

    [[nodiscard]] const TaggedScalar* taggedScalarIf() const noexcept {
        return std::get_if<TaggedScalar>(&storage_);
    }

    [[nodiscard]] const Buffer* bufferIf() const noexcept {
        return std::get_if<Buffer>(&storage_);
    }

    [[nodiscard]] const ObjectHandle* objectHandleIf() const noexcept {
        return std::get_if<ObjectHandle>(&storage_);
    }

    [[nodiscard]] ValueView view() const noexcept;

private:
    using Storage =
        Var<std::monostate, bool, f64, std::string, i64, TaggedScalar, Buffer, ObjectHandle>;

    explicit OwnedValue(Storage storage) : storage_(std::move(storage)) {}

    Storage storage_;
};

class ValueView {
public:
    explicit ValueView(const OwnedValue& value) noexcept : value_(&value) {}
    ValueView(OwnedValue&&) = delete;

    [[nodiscard]] ValueKind kind() const noexcept {
        return value_->kind();
    }

    [[nodiscard]] bool isNil() const noexcept {
        return value_->isNil();
    }

    [[nodiscard]] const bool* booleanIf() const noexcept {
        return value_->booleanIf();
    }

    [[nodiscard]] const f64* numberIf() const noexcept {
        return value_->numberIf();
    }

    [[nodiscard]] const std::string* stringIf() const noexcept {
        return value_->stringIf();
    }

    [[nodiscard]] const i64* integerIf() const noexcept {
        return value_->integerIf();
    }

    [[nodiscard]] const TaggedScalar* taggedScalarIf() const noexcept {
        return value_->taggedScalarIf();
    }

    [[nodiscard]] const Buffer* bufferIf() const noexcept {
        return value_->bufferIf();
    }

    [[nodiscard]] const ObjectHandle* objectHandleIf() const noexcept {
        return value_->objectHandleIf();
    }

private:
    const OwnedValue* value_;
};

inline ValueView OwnedValue::view() const noexcept {
    return ValueView(*this);
}

using Value = OwnedValue;

} // namespace luax
