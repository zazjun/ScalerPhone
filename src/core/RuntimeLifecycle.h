// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <cstdint>

namespace ScalerPhone
{
    struct RuntimeProfile;
    void PrepareRuntime(const RuntimeProfile& profile, std::uint32_t loadedSKSE);
    bool RegisterRuntime(const RuntimeProfile& profile);
}
