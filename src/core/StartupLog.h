// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <filesystem>

namespace ScalerPhone
{
    inline std::filesystem::path SelectStartupLogDirectory(const std::filesystem::path& requested,
                                                           const std::filesystem::path& standard)
    {
        std::error_code error;
        return requested.is_absolute() && std::filesystem::is_directory(requested, error) ? requested : standard;
    }
}
