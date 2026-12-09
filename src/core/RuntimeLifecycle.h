// SPDX-License-Identifier: Apache-2.0
#pragma once

namespace ScalerPhone
{
    struct RuntimeProfile;
    void PrepareRuntime(const RuntimeProfile& profile);
    bool RegisterRuntime(const RuntimeProfile& profile);
}
