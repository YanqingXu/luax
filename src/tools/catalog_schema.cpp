#include "tools/tool_support.hpp"
#include <charconv>
#include <array>
#include <cctype>
#include <map>
#include <set>
#include <stdexcept>

namespace Lua::ToolSupport {
namespace {
using TV = luax::TransferValue;
const TV& field(const TV& value, std::string_view name) {
    auto keys = value.objectKeys();
    auto values = value.objectValues();
    for (std::size_t i = 0; i < keys.size(); ++i)
        if (keys[i] == name)
            return values[i];
    throw std::runtime_error("catalog missing field: " + std::string(name));
}
std::string string(const TV& value) {
    if (!value.stringIf() || value.stringIf()->size() > 512)
        throw std::runtime_error("catalog string limit/type");
    return *value.stringIf();
}
std::int64_t integer(const TV& value) {
    if (!value.integerIf())
        throw std::runtime_error("catalog integer expected");
    return *value.integerIf();
}
const TV::Array& array(const TV& value, std::size_t limit = 256) {
    if (!value.arrayIf() || value.arrayIf()->size() > limit)
        throw std::runtime_error("catalog array limit/type");
    return *value.arrayIf();
}
std::uint64_t u64(const TV& value) {
    const auto text = string(value);
    std::uint64_t result = 0;
    auto parsed = std::from_chars(text.data(), text.data() + text.size(), result);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || std::to_string(result) != text)
        throw std::runtime_error("catalog noncanonical uint64");
    return result;
}
bool nameValid(std::string_view name, bool dotted = true) {
    if (name.empty())
        return false;
    bool first = true;
    for (unsigned char c : name) {
        if (dotted && c == '.') {
            if (first)
                return false;
            first = true;
        } else {
            if (first ? !(std::isalpha(c) || c == '_') : !(std::isalnum(c) || c == '_'))
                return false;
            first = false;
        }
    }
    return !first;
}
luax::TypeTag tag(const TV& value) {
    const auto id = integer(field(value, "id")), version = integer(field(value, "version"));
    if (id < 0 || id > UINT32_MAX || version < 0 || version > UINT32_MAX)
        throw std::runtime_error("catalog TypeTag range");
    return {static_cast<std::uint32_t>(id), static_cast<std::uint32_t>(version)};
}
std::string shape(const TV& value, const HostApiSchema& schema) {
    const auto kind = integer(field(value, "kind"));
    const auto type = tag(field(value, "tag"));
    const auto& nullable = field(value, "nullable");
    if (!nullable.booleanIf())
        throw std::runtime_error("catalog nullable flag");
    const std::array<std::string_view, 9> names{"Nil",          "Boolean", "Number",       "String", "Integer",
                                                "TaggedScalar", "Buffer",  "ObjectHandle", "Dynamic"};
    if (kind < 0 || kind >= static_cast<std::int64_t>(names.size()))
        throw std::runtime_error("catalog shape kind");
    std::string name(names[static_cast<std::size_t>(kind)]);
    if (kind == 5 || kind == 7) {
        if (!type.id || !type.version)
            throw std::runtime_error("catalog missing TypeTag");
        for (const auto& candidate : schema.types)
            if (candidate.type == type)
                name = candidate.name;
        if (name == "TaggedScalar" || name == "ObjectHandle")
            name += "<" + std::to_string(type.id) + ":" + std::to_string(type.version) + ">";
    }
    if (*nullable.booleanIf())
        name += '?';
    return name;
}
TV obj(std::vector<luax::TransferObjectEntry> fields) {
    auto result = TV::object(std::move(fields));
    if (!result)
        throw std::runtime_error(result.error().message());
    return std::move(*result);
}
} // namespace
bool parseCatalogSchema(std::span<const std::byte> input, HostApiSchema& output, std::string& error) {
    try {
        luax::TransferValueLimits limits;
        limits.maxTotalBytes = 1024 * 1024;
        limits.maxNodes = 32768;
        auto decoded = luax::decodeTransferValue(input, limits);
        if (!decoded)
            throw std::runtime_error(decoded.error().message());
        const auto& root = *decoded;
        if (string(field(root, "format")) != "luax.host-api" || integer(field(root, "version")) != 2)
            throw std::runtime_error("unsupported Host catalog schema");
        output.version = 2;
        std::set<std::string> typeNames;
        std::set<std::pair<std::uint32_t, std::uint32_t>> typeTags;
        auto typeValues = array(field(root, "types"));
        for (const auto& type : typeValues) {
            luax::TaggedScalarType result{tag(field(type, "tag")), string(field(type, "name")), 64};
            const auto bits = integer(field(type, "bits"));
            if (!result.type.id || !result.type.version || bits < 1 || bits > 64 || !nameValid(result.name, false) ||
                !typeNames.insert(result.name).second || !typeTags.emplace(result.type.id, result.type.version).second)
                throw std::runtime_error("invalid/duplicate catalog type");
            result.bitWidth = static_cast<std::uint8_t>(bits);
            output.types.push_back(std::move(result));
        }
        std::sort(typeValues.begin(), typeValues.end(), [](const TV& a, const TV& b) {
            auto left = tag(field(a, "tag")), right = tag(field(b, "tag"));
            return std::pair{left.id, left.version} < std::pair{right.id, right.version};
        });
        std::map<std::uint64_t, std::string> capabilities;
        std::set<std::string> capabilityNames;
        std::uint64_t registered = 0;
        auto capabilityValues = array(field(root, "capabilities"), 64);
        for (const auto& value : capabilityValues) {
            auto bit = u64(field(value, "bit"));
            auto name = string(field(value, "name"));
            if (!bit || (bit & (bit - 1)) || !nameValid(name, false) || name == "none" ||
                !capabilities.emplace(bit, name).second || !capabilityNames.insert(name).second)
                throw std::runtime_error("invalid/duplicate catalog capability");
            registered |= bit;
        }
        std::sort(capabilityValues.begin(), capabilityValues.end(),
                  [](const TV& a, const TV& b) { return u64(field(a, "bit")) < u64(field(b, "bit")); });
        std::set<std::string> names;
        std::vector<std::pair<std::string, TV>> semantic;
        for (const auto& value : array(field(root, "entries"))) {
            const auto& descriptor = field(value, "descriptor");
            HostApiEntry entry;
            entry.name = string(field(descriptor, "name"));
            entry.summary = string(field(value, "summary"));
            if (!nameValid(entry.name) || !names.insert(entry.name).second)
                throw std::runtime_error("invalid/duplicate catalog entry");
            for (const auto& parameter : array(field(value, "parameters"), 64)) {
                auto name = string(parameter);
                if (!nameValid(name, false))
                    throw std::runtime_error("invalid parameter name");
                entry.parameters.push_back(std::move(name));
            }
            const auto mask = u64(field(descriptor, "capability"));
            if (mask & ~registered)
                throw std::runtime_error("catalog references unknown capability");
            for (const auto& [bit, name] : capabilities)
                if (mask & bit) {
                    entry.requiredCapabilities.push_back(name);
                    if (!entry.capability.empty())
                        entry.capability += '|';
                    entry.capability += name;
                }
            if (entry.capability.empty())
                entry.capability = "none";
            const auto kind = string(field(descriptor, "kind"));
            if (kind == "function") {
                entry.kind = HostApiKind::function;
                entry.modeOrType = "sync";
                (void)u64(field(descriptor, "base_native_work"));
                (void)u64(field(descriptor, "compatibility_id"));
                for (const auto& signature : array(field(descriptor, "signatures"), 64)) {
                    std::vector<std::string> args, results;
                    for (const auto& valueShape : array(field(signature, "arguments"), 64))
                        args.push_back(shape(valueShape, output));
                    for (const auto& valueShape : array(field(signature, "results"), 64))
                        results.push_back(shape(valueShape, output));
                    const auto mode = string(field(signature, "mode"));
                    if (mode != "sync" && mode != "async")
                        throw std::runtime_error("invalid catalog result mode");
                    if (mode == "async")
                        entry.modeOrType = "async";
                    entry.asynchronous.push_back(mode == "async");
                    if (!entry.signatureOrValue.empty())
                        entry.signatureOrValue += " | ";
                    entry.signatureOrValue += '(';
                    for (std::size_t i = 0; i < args.size(); ++i) {
                        if (i)
                            entry.signatureOrValue += ", ";
                        entry.signatureOrValue +=
                            (i < entry.parameters.size() ? entry.parameters[i] : "arg" + std::to_string(i + 1)) + ": " +
                            args[i];
                    }
                    entry.signatureOrValue += ") -> (";
                    for (std::size_t i = 0; i < results.size(); ++i) {
                        if (i)
                            entry.signatureOrValue += ", ";
                        entry.signatureOrValue += results[i];
                    }
                    entry.signatureOrValue += ')';
                    entry.argumentTypes.push_back(std::move(args));
                    entry.resultTypes.push_back(std::move(results));
                }
                if (entry.signatureOrValue.empty())
                    entry.signatureOrValue = "(...) -> Dynamic";
            } else if (kind == "constant") {
                entry.kind = HostApiKind::constant;
                const auto& constant = field(descriptor, "value");
                if (constant.kind() == luax::TransferValueKind::nil) {
                    entry.modeOrType = "Nil";
                    entry.signatureOrValue = "nil";
                } else if (constant.integerIf()) {
                    entry.modeOrType = "Integer";
                    entry.signatureOrValue = std::to_string(*constant.integerIf());
                } else if (constant.stringIf()) {
                    entry.modeOrType = "String";
                    entry.signatureOrValue = '"' + *constant.stringIf() + '"';
                } else if (constant.booleanIf()) {
                    entry.modeOrType = "Boolean";
                    entry.signatureOrValue = *constant.booleanIf() ? "true" : "false";
                } else if (constant.taggedScalarIf()) {
                    const auto* tagged = constant.taggedScalarIf();
                    entry.modeOrType = "TaggedScalar<" + std::to_string(tagged->type.id) + ':' +
                                       std::to_string(tagged->type.version) + ">";
                    for (const auto& type : output.types)
                        if (type.type == tagged->type)
                            entry.modeOrType = type.name;
                    entry.signatureOrValue = std::to_string(tagged->bits);
                } else if (constant.numberIf()) {
                    entry.modeOrType = "Number";
                    entry.signatureOrValue = std::to_string(*constant.numberIf());
                } else
                    throw std::runtime_error("invalid catalog constant");
            } else if (kind == "class") {
                entry.kind = HostApiKind::class_type;
                auto type = tag(field(descriptor, "tag"));
                if (!type.id || !type.version)
                    throw std::runtime_error("class TypeTag missing");
                (void)u64(field(descriptor, "compatibility_id"));
                entry.modeOrType = "ObjectHandle";
                entry.signatureOrValue = std::to_string(type.id) + ':' + std::to_string(type.version);
                std::set<std::string> members;
                for (const auto& member : array(field(descriptor, "members"))) {
                    auto name = string(field(member, "name"));
                    const auto memberKind = integer(field(member, "kind"));
                    if (!nameValid(name) || !name.starts_with(entry.name + ".") || !members.insert(name).second ||
                        memberKind < 0 || memberKind > 3)
                        throw std::runtime_error("invalid/duplicate catalog class member");
                    const auto describeBinding = [&](const TV& binding, std::string_view suffix) {
                        if (string(field(binding, "kind")) != "function" ||
                            string(field(binding, "name")) != name + std::string(suffix) ||
                            u64(field(binding, "capability")) != mask)
                            throw std::runtime_error("class binding mismatch");
                        (void)u64(field(binding, "base_native_work"));
                        (void)u64(field(binding, "compatibility_id"));
                        std::string description;
                        for (const auto& signature : array(field(binding, "signatures"), 64)) {
                            for (const auto& argument : array(field(signature, "arguments"), 64))
                                (void)shape(argument, output);
                            const auto mode = string(field(signature, "mode"));
                            if (mode != "sync" && mode != "async")
                                throw std::runtime_error("class binding result mode");
                            for (const auto& result : array(field(signature, "results"), 64)) {
                                if (!description.empty())
                                    description += ',';
                                description += shape(result, output);
                            }
                        }
                        entry.memberBindings.push_back(name + std::string(suffix));
                        return description;
                    };
                    const auto description = describeBinding(field(member, "function"), "");
                    const auto& setter = field(member, "setter");
                    if (setter.kind() != luax::TransferValueKind::nil)
                        (void)describeBinding(setter, "#set");
                    const std::array kinds{"factory", "method", "readonly", "property"};
                    entry.memberDescriptions.push_back(name + " " + kinds[static_cast<std::size_t>(memberKind)] +
                                                       " -> (" + description + ")");
                }
                std::sort(entry.memberDescriptions.begin(), entry.memberDescriptions.end());
                for (const auto& member : entry.memberDescriptions)
                    entry.signatureOrValue += "; " + member;
            } else
                throw std::runtime_error("unknown catalog entry kind");
            semantic.emplace_back(entry.name, descriptor);
            output.entries.push_back(std::move(entry));
        }
        std::sort(semantic.begin(), semantic.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        TV::Array entries;
        for (auto& entry : semantic)
            entries.push_back(std::move(entry.second));
        auto semanticRoot = obj({{"format", TV::string("luax.host-api")},
                                 {"version", TV::integer(2)},
                                 {"types", TV::array(std::move(typeValues))},
                                 {"capabilities", TV::array(std::move(capabilityValues))},
                                 {"entries", TV::array(std::move(entries))}});
        auto encoded = luax::encodeTransferValue(semanticRoot, limits);
        if (!encoded)
            throw std::runtime_error(encoded.error().message());
        output.semanticBytes = std::move(*encoded);
        std::sort(output.entries.begin(), output.entries.end(),
                  [](const auto& a, const auto& b) { return a.name < b.name; });
        return true;
    } catch (const std::exception& e) {
        output = {};
        error = e.what();
        return false;
    }
}
} // namespace Lua::ToolSupport
