#include <luax/HostApiCatalog.hpp>
#include <bit>
#include <cctype>
#include <charconv>
#include <new>
#include <set>

namespace luax {
namespace {
using TV = TransferValue;
Error invalid(luax::CharPtr message) {
    return {ErrorCode::invalid_argument, ErrorPhase::configuration, message};
}
Error allocation() {
    return {ErrorCode::resource_limit, ErrorPhase::configuration, "Host API catalog allocation",
            StopReason::memory_limit};
}
bool nameValid(luax::StrView name, bool dotted = true) {
    if (name.empty() || name.size() > 512)
        return false;
    bool first = true;
    for (const unsigned char c : name) {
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
TV obj(luax::Vec<TransferObjectEntry> fields) {
    auto result = TV::object(std::move(fields));
    if (!result)
        throw result.error();
    return std::move(*result);
}
Buffer canonical(const TV& value) {
    auto result = encodeTransferValue(value);
    if (!result)
        throw result.error();
    return std::move(*result);
}
const TV& field(const TV& value, luax::StrView name) {
    const auto keys = value.objectKeys();
    for (luax::usize i = 0; i < keys.size(); ++i)
        if (keys[i] == name)
            return value.objectValues()[i];
    throw invalid("catalog semantic field missing");
}
TV u64Text(luax::u64 value) {
    return TV::string(std::to_string(value));
}
TV tag(TypeTag type) {
    return obj({{"id", TV::integer(type.id)}, {"version", TV::integer(type.version)}});
}
TV shape(HostValueShape shapeValue) {
    return obj({{"kind", TV::integer(static_cast<luax::i64>(shapeValue.kind))},
                {"tag", tag(shapeValue.type)},
                {"nullable", TV::boolean(shapeValue.nullable)}});
}
TV shapes(const luax::Vec<HostValueShape>& values) {
    TV::Array result;
    for (const auto& value : values) {
        if (static_cast<unsigned>(value.kind) > static_cast<unsigned>(HostValueShapeKind::dynamic))
            throw invalid("invalid Host shape");
        if ((value.kind == HostValueShapeKind::tagged_scalar || value.kind == HostValueShapeKind::object_handle) &&
            (!value.type.id || !value.type.version))
            throw invalid("Host shape needs a TypeTag");
        result.push_back(shape(value));
    }
    return TV::array(std::move(result));
}
TV functionValue(const HostFunctionDescriptor& descriptor) {
    TV::Array signatures;
    for (const auto& signature : descriptor.signatures) {
        if (signature.arguments.size() > 64 || signature.results.size() > 64 ||
            static_cast<unsigned>(signature.resultMode) > 1)
            throw invalid("Host signature limit/mode");
        signatures.push_back(
            obj({{"arguments", shapes(signature.arguments)},
                 {"results", shapes(signature.results)},
                 {"mode",
                  TV::string(signature.resultMode == HostFunctionResultMode::structured_async ? "async" : "sync")}}));
    }
    // 按精确编码的签名排序，使结果不受重载注册顺序影响。
    std::sort(signatures.begin(), signatures.end(),
              [](const TV& a, const TV& b) { return canonical(a) < canonical(b); });
    return obj({{"kind", TV::string("function")},
                {"name", TV::string(descriptor.name)},
                {"capability", u64Text(descriptor.capability)},
                {"base_native_work", u64Text(descriptor.baseNativeWork)},
                {"compatibility_id", u64Text(descriptor.compatibilityIdentity)},
                {"signatures", TV::array(std::move(signatures))}});
}
TV constant(const OwnedValue& value) {
    switch (value.kind()) {
    case ValueKind::nil:
        return TV::nil();
    case ValueKind::boolean:
        return TV::boolean(*value.booleanIf());
    case ValueKind::integer:
        return TV::integer(*value.integerIf());
    case ValueKind::number:
        return TV::number(*value.numberIf());
    case ValueKind::string:
        return TV::string(*value.stringIf());
    case ValueKind::tagged_scalar:
        return TV::taggedScalar(*value.taggedScalarIf());
    default:
        throw invalid("Host catalog constants must be immutable scalar values");
    }
}
TransferValueLimits catalogLimits() {
    TransferValueLimits limits;
    limits.maxTotalBytes = 1024 * 1024;
    limits.maxNodes = 32768;
    return limits;
}
} // 命名空间
Status HostApiCatalog::addType(TaggedScalarType type) noexcept {
    try {
        if (!type.type.id || !type.type.version || !type.bitWidth || type.bitWidth > 64 ||
            !nameValid(type.name, false) || types_.size() >= 256)
            return luax::Unexpect<luax::Error>(invalid("invalid Host catalog type"));
        for (const auto& previous : types_)
            if (previous.type == type.type || previous.name == type.name)
                return luax::Unexpect<luax::Error>(invalid("duplicate Host catalog type"));
        types_.push_back(std::move(type));
        return {};
    } catch (const std::bad_alloc&) {
        return luax::Unexpect<luax::Error>(allocation());
    }
}
Status HostApiCatalog::addCapability(luax::u64 bit, luax::Str name) noexcept {
    try {
        if (!bit || (bit & (bit - 1)) || !nameValid(name, false) || name == "none" || capabilities_.size() >= 64)
            return luax::Unexpect<luax::Error>(invalid("invalid Host catalog capability"));
        for (const auto& previous : capabilities_)
            if (previous.first == bit || previous.second == name)
                return luax::Unexpect<luax::Error>(invalid("duplicate Host catalog capability"));
        capabilities_.emplace_back(bit, std::move(name));
        return {};
    } catch (const std::bad_alloc&) {
        return luax::Unexpect<luax::Error>(allocation());
    }
}
Status HostApiCatalog::addEntry(Entry entry) noexcept {
    try {
        if (!nameValid(entry.name) || entries_.size() >= 256 || entry.documentation.summary.size() > 512 ||
            entry.documentation.parameters.size() > 64)
            return luax::Unexpect<luax::Error>(invalid("Host catalog entry limit/name"));
        for (const auto& parameter : entry.documentation.parameters)
            if (!nameValid(parameter, false))
                return luax::Unexpect<luax::Error>(invalid("invalid Host parameter name"));
        for (const auto& previous : entries_)
            if (previous.name == entry.name)
                return luax::Unexpect<luax::Error>(invalid("duplicate Host catalog entry"));
        if (auto status = validateTransferValue(entry.semantic, catalogLimits()); !status)
            return luax::Unexpect<luax::Error>(status.error());
        entries_.push_back(std::move(entry));
        return {};
    } catch (const std::bad_alloc&) {
        return luax::Unexpect<luax::Error>(allocation());
    }
}
Status HostApiCatalog::addFunction(const HostFunctionDescriptor& descriptor,
                                   HostApiDocumentation documentation) noexcept {
    try {
        if (descriptor.signatures.size() > 64)
            return luax::Unexpect<luax::Error>(invalid("Host signature count limit"));
        return addEntry({descriptor.name, functionValue(descriptor), std::move(documentation)});
    } catch (const Error& error) {
        return luax::Unexpect<luax::Error>(error);
    } catch (const std::bad_alloc&) {
        return luax::Unexpect<luax::Error>(allocation());
    }
}
Status HostApiCatalog::addNamespace(const HostNamespace& hostNamespace) noexcept {
    const auto checkpoint = entries_.size();
    try {
        if (!nameValid(hostNamespace.name(), false))
            return luax::Unexpect<luax::Error>(invalid("invalid catalog namespace"));
        for (const auto& entry : hostNamespace.entries()) {
            const luax::Str name = luax::Str(hostNamespace.name()) + "." + luax::Str(entry.name());
            if (!nameValid(entry.name(), false))
                throw invalid("invalid namespace entry");
            Status result;
            if (entry.kind() == HostNamespaceEntryKind::function) {
                auto descriptor = entry.hostFunction().descriptor();
                if (!descriptor.name.empty() && descriptor.name != name)
                    throw invalid("namespace descriptor name mismatch");
                descriptor.name = name;
                result = addFunction(descriptor);
            } else
                result = addEntry({name,
                                   obj({{"kind", TV::string("constant")},
                                        {"name", TV::string(name)},
                                        {"capability", u64Text(0)},
                                        {"value", constant(entry.value())}}),
                                   {}});
            if (!result) {
                entries_.resize(checkpoint);
                return result;
            }
        }
        return {};
    } catch (const Error& error) {
        entries_.resize(checkpoint);
        return luax::Unexpect<luax::Error>(error);
    } catch (const std::bad_alloc&) {
        entries_.resize(checkpoint);
        return luax::Unexpect<luax::Error>(allocation());
    }
}
Status HostApiCatalog::addClass(const HostClass& hostClass) noexcept {
    const auto checkpoint = entries_.size();
    try {
        const auto& descriptor = hostClass.descriptor();
        TV::Array members;
        luax::Set<luax::Str> memberNames;
        if (!descriptor.type.id || !descriptor.type.version)
            throw invalid("invalid catalog class TypeTag");
        if (hostClass.members().size() > 256)
            throw invalid("catalog class member count limit");
        for (const auto& member : hostClass.members()) {
            const luax::Str name = descriptor.name + "." + luax::Str(member.name());
            if (!nameValid(member.name(), false) || static_cast<unsigned>(member.kind()) > 3 ||
                !memberNames.insert(luax::Str(member.name())).second || !member.function() ||
                (static_cast<bool>(member.setter()) != (member.kind() == HostClassMemberKind::property)))
                throw invalid("invalid class member");
            auto function = member.function().descriptor();
            function.name = name;
            function.capability = descriptor.capability;
            if (member.kind() == HostClassMemberKind::factory || member.kind() == HostClassMemberKind::method) {
                auto status = addFunction(function);
                if (!status) {
                    entries_.resize(checkpoint);
                    return status;
                }
            }
            TV setterValue = TV::nil();
            if (member.setter()) {
                auto setter = member.setter().descriptor();
                setter.name = name + "#set";
                setter.capability = descriptor.capability;
                setterValue = functionValue(setter);
            }
            members.push_back(obj({{"name", TV::string(name)},
                                   {"kind", TV::integer(static_cast<luax::i64>(member.kind()))},
                                   {"function", functionValue(function)},
                                   {"setter", std::move(setterValue)}}));
        }
        std::sort(members.begin(), members.end(), [](const TV& a, const TV& b) { return canonical(a) < canonical(b); });
        auto status = addEntry({descriptor.name,
                                obj({{"kind", TV::string("class")},
                                     {"name", TV::string(descriptor.name)},
                                     {"tag", tag(descriptor.type)},
                                     {"capability", u64Text(descriptor.capability)},
                                     {"compatibility_id", u64Text(descriptor.compatibilityIdentity)},
                                     {"members", TV::array(std::move(members))}}),
                                {}});
        if (!status)
            entries_.resize(checkpoint);
        return status;
    } catch (const Error& error) {
        entries_.resize(checkpoint);
        return luax::Unexpect<luax::Error>(error);
    } catch (const std::bad_alloc&) {
        entries_.resize(checkpoint);
        return luax::Unexpect<luax::Error>(allocation());
    }
}
Result<TransferValue> HostApiCatalog::snapshot(bool includeDocumentation) const noexcept {
    try {
        TV::Array types, capabilities, entries;
        auto sortedTypes = types_;
        std::sort(sortedTypes.begin(), sortedTypes.end(), [](const auto& a, const auto& b) {
            return std::pair{a.type.id, a.type.version} < std::pair{b.type.id, b.type.version};
        });
        for (const auto& type : sortedTypes)
            types.push_back(
                obj({{"tag", tag(type.type)}, {"name", TV::string(type.name)}, {"bits", TV::integer(type.bitWidth)}}));
        auto sortedCapabilities = capabilities_;
        std::sort(sortedCapabilities.begin(), sortedCapabilities.end());
        luax::u64 registered = 0;
        for (const auto& capability : sortedCapabilities)
            registered |= capability.first;
        for (const auto& capability : sortedCapabilities)
            capabilities.push_back(obj({{"bit", u64Text(capability.first)}, {"name", TV::string(capability.second)}}));
        luax::Vec<const Entry*> sorted;
        for (const auto& entry : entries_)
            sorted.push_back(&entry);
        std::sort(sorted.begin(), sorted.end(), [](const Entry* a, const Entry* b) { return a->name < b->name; });
        for (const auto* entry : sorted) {
            const auto* maskText = field(entry->semantic, "capability").stringIf();
            luax::u64 mask = 0;
            if (!maskText)
                throw invalid("catalog capability type");
            const auto parsed = std::from_chars(maskText->data(), maskText->data() + maskText->size(), mask);
            if (parsed.ec != std::errc{} || parsed.ptr != maskText->data() + maskText->size() || (mask & ~registered))
                throw invalid("catalog references an unregistered capability");
            if (!includeDocumentation) {
                entries.push_back(entry->semantic);
                continue;
            }
            TV::Array parameters;
            for (const auto& parameter : entry->documentation.parameters)
                parameters.push_back(TV::string(parameter));
            entries.push_back(obj({{"descriptor", entry->semantic},
                                   {"parameters", TV::array(std::move(parameters))},
                                   {"summary", TV::string(entry->documentation.summary)}}));
        }
        return obj({{"format", TV::string("luax.host-api")},
                    {"version", TV::integer(2)},
                    {"types", TV::array(std::move(types))},
                    {"capabilities", TV::array(std::move(capabilities))},
                    {"entries", TV::array(std::move(entries))}});
    } catch (const Error& error) {
        return luax::Unexpect<luax::Error>(error);
    } catch (const std::bad_alloc&) {
        return luax::Unexpect<luax::Error>(allocation());
    }
}
Result<Buffer> HostApiCatalog::encode() const noexcept {
    auto value = snapshot();
    if (!value)
        return luax::Unexpect<luax::Error>(value.error());
    return encodeTransferValue(*value, catalogLimits());
}
Result<Buffer> HostApiCatalog::compatibilityBytes() const noexcept {
    auto value = snapshot(false);
    if (!value)
        return luax::Unexpect<luax::Error>(value.error());
    return encodeTransferValue(*value, catalogLimits());
}
Result<Buffer> HostApiCatalog::capabilityBytes() const noexcept {
    try {
        auto sorted = capabilities_;
        std::sort(sorted.begin(), sorted.end());
        TV::Array values;
        for (const auto& capability : sorted)
            values.push_back(obj({{"bit", u64Text(capability.first)}, {"name", TV::string(capability.second)}}));
        return encodeTransferValue(TV::array(std::move(values)), catalogLimits());
    } catch (const Error& error) {
        return luax::Unexpect<luax::Error>(error);
    } catch (const std::bad_alloc&) {
        return luax::Unexpect<luax::Error>(allocation());
    }
}
} // 命名空间 luax
