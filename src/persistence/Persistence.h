// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "BindingRecord.h"

namespace ScalerPhone
{
    struct SaveState
    {
        BindingRecord target;
        OriginalTable originals;
        GrantState grant;
    };
    bool RegisterPersistence(SaveState (*snapshot)(), void (*revert)());
    SaveState TakeLoadedState();
}
