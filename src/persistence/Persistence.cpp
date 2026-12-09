// SPDX-License-Identifier: Apache-2.0
#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>

#include "Persistence.h"

#include <mutex>
#include <utility>

namespace ScalerPhone
{
    namespace
    {
        std::mutex loadedMutex;
        SaveState loaded;
        SaveState (*capture)();
        void (*clear)();
    }

    SaveState TakeLoadedState()
    {
        const std::scoped_lock lock(loadedMutex);
        return std::exchange(loaded, SaveState{});
    }

    bool RegisterPersistence(SaveState (*snapshot)(), void (*revert)())
    {
        const auto* serialization = SKSE::GetSerializationInterface();
        if (!serialization || serialization->Version() < SKSE::SerializationInterface::kVersion) {
            spdlog::warn("SKSE serialization unavailable; saved phone bindings disabled");
            return false;
        }
        capture = snapshot;
        clear = revert;
        serialization->SetUniqueID(bindingOwner);
        serialization->SetRevertCallback([](SKSE::SerializationInterface*) {
            TakeLoadedState();
            clear();
        });
        serialization->SetSaveCallback([](SKSE::SerializationInterface* stream) {
            const auto state = capture();
            if (!SaveGrant(*stream, state.grant)) {
                spdlog::warn("ScalerPhone could not save its handset power grant record");
            }
            if (!SaveBinding(*stream, state.target)) {
                spdlog::warn("ScalerPhone could not save its binding record");
            } else {
                spdlog::debug("ScalerPhone save binding records={} bytes={}",
                              state.target ? 1 : 0, state.target ? sizeof(state.target) : 0);
            }
            if (!SaveOriginals(*stream, state.originals)) {
                spdlog::warn("ScalerPhone could not save its original-scale records");
            } else {
                spdlog::debug("ScalerPhone save original-scale records={} bytes={}", state.originals.size(),
                              state.originals.size() * sizeof(OriginalRecord));
            }
        });
        serialization->SetLoadCallback([](SKSE::SerializationInterface* stream) {
            auto result = LoadBinding(*stream);
            spdlog::info("ScalerPhone co-save binding: {}; original-scale entries={}", result.status, result.originals.size());
            const std::scoped_lock lock(loadedMutex);
            loaded = {result.target, std::move(result.originals), result.grant};
        });
        return true;
    }
}
