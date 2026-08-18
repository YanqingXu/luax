#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace luax {

enum class ValueKind {
    nil,
    boolean,
    number,
    string,
    integer,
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

    [[nodiscard]] static OwnedValue number(double value) {
        return OwnedValue(Storage(value));
    }

    [[nodiscard]] static OwnedValue string(std::string value) {
        return OwnedValue(Storage(std::move(value)));
    }

    [[nodiscard]] static OwnedValue integer(std::int64_t value) {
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
        }
        return ValueKind::nil;
    }

    [[nodiscard]] bool isNil() const noexcept {
        return std::holds_alternative<std::monostate>(storage_);
    }

    [[nodiscard]] const bool* booleanIf() const noexcept {
        return std::get_if<bool>(&storage_);
    }

    [[nodiscard]] const double* numberIf() const noexcept {
        return std::get_if<double>(&storage_);
    }

    [[nodiscard]] const std::string* stringIf() const noexcept {
        return std::get_if<std::string>(&storage_);
    }

    [[nodiscard]] const std::int64_t* integerIf() const noexcept {
        return std::get_if<std::int64_t>(&storage_);
    }

    [[nodiscard]] ValueView view() const noexcept;

private:
    using Storage = std::variant<std::monostate, bool, double, std::string, std::int64_t>;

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

    [[nodiscard]] const double* numberIf() const noexcept {
        return value_->numberIf();
    }

    [[nodiscard]] const std::string* stringIf() const noexcept {
        return value_->stringIf();
    }

    [[nodiscard]] const std::int64_t* integerIf() const noexcept {
        return value_->integerIf();
    }

private:
    const OwnedValue* value_;
};

inline ValueView OwnedValue::view() const noexcept {
    return ValueView(*this);
}

using Value = OwnedValue;

} // namespace luax
