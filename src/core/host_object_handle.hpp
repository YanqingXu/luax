#pragma once

#include "core/userdata.hpp"

#include <luax/Value.hpp>

#include <stdexcept>

namespace luax::core {

inline constexpr TypeTag HostObjectHandleStorageTypeTag{0x4c55584fU, 1U}; // "LUXO"

inline void initializeHostObjectHandle(Userdata& userdata, const luax::ObjectHandle& handle) {
    if (userdata.getDataSize() != sizeof(luax::ObjectHandle)) {
        throw std::invalid_argument("Host object handle userdata has an invalid payload size");
    }
    userdata.constructTaggedData<luax::ObjectHandle>(HostObjectHandleStorageTypeTag, handle.capabilityMask, nullptr,
                                                     handle);
}

[[nodiscard]] inline bool isHostObjectHandle(const Userdata* userdata) noexcept {
    return userdata != nullptr && userdata->getTypeTag() == HostObjectHandleStorageTypeTag &&
           userdata->getDataSize() == sizeof(luax::ObjectHandle);
}

[[nodiscard]] inline const luax::ObjectHandle* hostObjectHandle(const Userdata* userdata) noexcept {
    return isHostObjectHandle(userdata) ? userdata->getTypedData<luax::ObjectHandle>() : nullptr;
}

} // 命名空间 luax::core
