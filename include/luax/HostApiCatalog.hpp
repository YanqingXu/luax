#pragma once
#include <luax/Host.hpp>
#include <luax/TransferCodec.hpp>

namespace luax {
struct HostApiDocumentation {
    std::vector<std::string> parameters;
    std::string summary;
};
/** Bounded, callback-free snapshots of the same descriptors registered with Runtime.
 * Semantic bytes omit documentation; uint64 policy fields use canonical decimal strings.
 * Catalog construction and encoding are explicit host/offline work, outside VM execution.
 */
class HostApiCatalog {
public:
    [[nodiscard]] Status addType(TaggedScalarType type) noexcept;
    [[nodiscard]] Status addCapability(std::uint64_t bit, std::string name) noexcept;
    [[nodiscard]] Status addFunction(const HostFunctionDescriptor& descriptor,
                                     HostApiDocumentation documentation = {}) noexcept;
    [[nodiscard]] Status addNamespace(const HostNamespace& hostNamespace) noexcept;
    [[nodiscard]] Status addClass(const HostClass& hostClass) noexcept;
    [[nodiscard]] Result<TransferValue> snapshot(bool includeDocumentation = true) const noexcept;
    [[nodiscard]] Result<Buffer> encode() const noexcept;
    [[nodiscard]] Result<Buffer> compatibilityBytes() const noexcept;
    [[nodiscard]] Result<Buffer> capabilityBytes() const noexcept;

private:
    struct Entry {
        std::string name;
        TransferValue semantic;
        HostApiDocumentation documentation;
    };
    std::vector<Entry> entries_;
    std::vector<TaggedScalarType> types_;
    std::vector<std::pair<std::uint64_t, std::string>> capabilities_;
    [[nodiscard]] Status addEntry(Entry entry) noexcept;
};
} // namespace luax
