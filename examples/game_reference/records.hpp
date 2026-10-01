#pragma once
#include "common.hpp"
#include <luax/TransferCodec.hpp>
#include <optional>

namespace reference {
struct State {
    std::int64_t balance = 100;
    std::int64_t version = 1;
    bool operator==(const State&) const = default;
};
struct Request {
    PlayerId player{0xfffffffffffffff1ULL};
    RequestId id{0xffffffffffffff01ULL};
    std::int64_t amount = 25;
    bool failAfterStage = false;
    std::int64_t seed = 42;
    std::int64_t clock = 1700000000123LL;
};
struct Effect {
    PlayerId player;
    RequestId request;
    std::int64_t expectedVersion;
    std::int64_t balance;
};
struct Outcome {
    std::vector<luax::TransferValue> response;
    std::vector<Effect> effects;
    std::string failure;
    luax::StopReason stop = luax::StopReason::none;
    luax::ExecutionSnapshot execution;
    luax::IsolateMetricsSnapshot metrics;
};
using TV = luax::TransferValue;
inline TV object(std::vector<luax::TransferObjectEntry> fields) {
    return take(TV::object(std::move(fields)));
}
inline const TV& field(const TV& value, std::string_view name) {
    if (value.kind() != luax::TransferValueKind::object)
        throw std::runtime_error("record object expected");
    auto keys = value.objectKeys();
    auto values = value.objectValues();
    for (std::size_t i = 0; i < keys.size(); ++i)
        if (keys[i] == name)
            return values[i];
    throw std::runtime_error("record missing field: " + std::string(name));
}
inline std::int64_t integer(const TV& value) {
    if (!value.integerIf())
        throw std::runtime_error("record integer expected");
    return *value.integerIf();
}
inline std::string text(const TV& value) {
    if (!value.stringIf())
        throw std::runtime_error("record string expected");
    return *value.stringIf();
}
inline bool boolean(const TV& value) {
    if (!value.booleanIf())
        throw std::runtime_error("record boolean expected");
    return *value.booleanIf();
}
inline const TV::Array& array(const TV& value) {
    if (!value.arrayIf())
        throw std::runtime_error("record array expected");
    return *value.arrayIf();
}
inline std::uint64_t tagBits(const TV& value, luax::TypeTag type) {
    auto tagged = value.taggedScalarIf();
    if (!tagged || tagged->type != type)
        throw std::runtime_error("record TypeTag mismatch");
    return tagged->bits;
}
inline TV stateValue(State state) {
    return object({{"balance", TV::integer(state.balance)}, {"version", TV::integer(state.version)}});
}
inline State stateFrom(const TV& value) {
    return {integer(field(value, "balance")), integer(field(value, "version"))};
}
inline TV requestValue(const Request& request) {
    return object({{"player", TV::taggedScalar(playerTag, request.player.bits)},
                   {"request", TV::taggedScalar(requestTag, request.id.bits)},
                   {"amount", TV::integer(request.amount)},
                   {"fail", TV::boolean(request.failAfterStage)},
                   {"seed", TV::integer(request.seed)},
                   {"clock", TV::integer(request.clock)}});
}
inline Request requestFrom(const TV& value) {
    return {{tagBits(field(value, "player"), playerTag)},
            {tagBits(field(value, "request"), requestTag)},
            integer(field(value, "amount")),
            boolean(field(value, "fail")),
            integer(field(value, "seed")),
            integer(field(value, "clock"))};
}
inline TV effectValue(const Effect& effect) {
    return object({{"player", TV::taggedScalar(playerTag, effect.player.bits)},
                   {"request", TV::taggedScalar(requestTag, effect.request.bits)},
                   {"expected_version", TV::integer(effect.expectedVersion)},
                   {"balance", TV::integer(effect.balance)}});
}
inline TV outcomeValue(const Outcome& outcome) {
    TV::Array effects;
    for (const auto& effect : outcome.effects)
        effects.push_back(effectValue(effect));
    return object({{"response", TV::array(outcome.response)},
                   {"effects", TV::array(std::move(effects))},
                   {"failure", TV::string(outcome.failure)},
                   {"stop", TV::integer(static_cast<std::int64_t>(outcome.stop))}});
}
inline std::optional<std::string> difference(const TV& expected, const TV& actual, std::string path = "$",
                                             unsigned depth = 0) {
    if (depth > 64)
        return path + ": comparison depth exceeded";
    if (expected.kind() != actual.kind())
        return path + ": value kind differs";
    if (expected.arrayIf()) {
        const auto& left = *expected.arrayIf();
        const auto& right = *actual.arrayIf();
        if (left.size() != right.size())
            return path + ".length";
        for (std::size_t i = 0; i < left.size(); ++i)
            if (auto result = difference(left[i], right[i], path + "[" + std::to_string(i) + "]", depth + 1))
                return result;
    } else if (expected.kind() == luax::TransferValueKind::object) {
        auto left = expected.objectKeys();
        auto right = actual.objectKeys();
        if (!std::equal(left.begin(), left.end(), right.begin(), right.end()))
            return path + ": object keys differ";
        for (std::size_t i = 0; i < left.size(); ++i)
            if (auto result =
                    difference(expected.objectValues()[i], actual.objectValues()[i], path + "." + left[i], depth + 1))
                return result;
    } else if (!(expected == actual))
        return path + ": value differs";
    return {};
}
inline TV replace(const TV& value, std::string_view name, TV replacement) {
    std::vector<luax::TransferObjectEntry> entries;
    for (std::size_t i = 0; i < value.objectKeys().size(); ++i)
        entries.push_back(
            {value.objectKeys()[i], value.objectKeys()[i] == name ? replacement : value.objectValues()[i]});
    return object(std::move(entries));
}
inline TV identities() {
    auto compatibilityValue = compatibility();
    TV::Array result;
    for (const auto* identity :
         {&compatibilityValue.bundle, &compatibilityValue.bytecode, &compatibilityValue.compiler,
          &compatibilityValue.runtime, &compatibilityValue.language, &compatibilityValue.hostApi,
          &compatibilityValue.capabilities, &compatibilityValue.stateSchema, &compatibilityValue.effectSchema})
        result.push_back(object({{"version", TV::integer(identity->version)},
                                 {"hash", TV::buffer({identity->hash.begin(), identity->hash.end()})}}));
    return TV::array(std::move(result));
}
inline void saveRecord(const std::filesystem::path& path, const TV& record) {
    write(path, take(luax::encodeTransferValue(record)));
}
inline TV loadRecord(const std::filesystem::path& path) {
    return take(luax::decodeTransferValue(read(path)));
}
} // namespace reference
