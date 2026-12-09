// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "ScaleControl.h"

#include <span>
#include <unordered_map>

namespace ScalerPhone
{
    using PlacedScaleIndex = std::unordered_map<FormID, ReferenceScale>;
    std::optional<PlacedScaleIndex> IndexPlacedScales(std::span<const std::uint8_t> data);

    // A cache miss is pending. A cached empty optional is a completed but unreadable index.
    NaturalBaseline IndexedBaseline(const std::optional<PlacedScaleIndex>* file, FormID diskID);

    template<class ReadPlaced>
    NaturalBaseline SelectNaturalBaseline(FormID reference, NaturalBaseline saved, bool sameRace, ReadPlaced readPlaced)
    {
        if (saved.TrustedReference()) return saved;
        if (IsDynamicReference(reference)) return {NaturalSource::dynamicWithoutBaseline, {}};
        if (!sameRace) return {};
        if (reference == 0x14) return {NaturalSource::authored, 100};
        return readPlaced();
    }
}
