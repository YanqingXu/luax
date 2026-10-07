#pragma once
#include <luax/Host.hpp>
#include <luax/TransferCodec.hpp>

namespace luax {
struct HostApiDocumentation {
    std::vector<std::string> parameters;
    std::string summary;
};
/** 已向 Runtime 注册的描述符的有界快照，不包含回调。
 * 语义字节不含文档；uint64 策略字段使用规范十进制字符串。
 * 目录构造和编码是显式的宿主或离线工作，不属于 VM 执行。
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
} // 命名空间 luax
