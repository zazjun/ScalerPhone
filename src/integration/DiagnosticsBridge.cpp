// SPDX-License-Identifier: Apache-2.0
#include "RuntimeState.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace ScalerPhone::RuntimeDetail
{
    Clock::time_point nextTargetDiagnostics;

    TargetSelection ReadTargetSelection(const Context& context, RE::TESObjectREFR* console, Clock::time_point now)
    {
        TargetSelection selected;
        selected.epoch = targetMenuEpoch.load();
        selected.bound = BoundTarget(control, rememberedBinding.load());
        selected.available = RuntimeReady() && !loadingSave.load() && !resetRequested.load() && context.targetMenu
            && HasActivePhoneSession(context.player) && phoneHud.Ready(now);
        if (context.targetMenu && context.player) {
            if (EligibleActor(backend.Inspect(*context.player, *context.player))) {
                selected.player = context.player->GetFormID();
            }
            auto* actor = console ? console->As<RE::Actor>() : nullptr;
            if (actor && EligibleActor(backend.Inspect(*actor, *context.player))) {
                selected.console = actor->GetFormID();
            }
        }
        return selected;
    }

    void UpdateTargetDiagnostics(Clock::time_point now)
    {
        if (!settingsMenuOpen.load() || now < nextTargetDiagnostics) {
            return;
        }
        nextTargetDiagnostics = now + std::chrono::milliseconds(250);
        const auto context = CurrentContext();
        const auto console = context.targetMenu ? RE::Console::GetSelectedRef() : RE::NiPointer<RE::TESObjectREFR>{};
        TargetDiagnostics diagnostic;
        diagnostic.backend = backendStatus;
        diagnostic.gtsStatus = gtsStatus;
        diagnostic.gtsReference = NativeCoexistence();
        diagnostic.language = settings.language;
        diagnostic.selection = ReadTargetSelection(context, console.get(), now);
        if (diagnostic.selection.console) {
            if (const char* name = console->GetDisplayFullName()) {
                diagnostic.consoleName = name;
            }
        }
        if (diagnostic.selection.bound && context.player && context.targetMenu) {
            const auto remembered = rememberedBinding.load();
            const auto held = targetHandle.get();
            auto* actor = held.get();
            if (!actor && (!control.Target() || !IsDynamicReference(remembered.reference))) {
                actor = RE::TESForm::LookupByID<RE::Actor>(remembered.reference);
            }
            const auto* actorBase = actor ? actor->GetActorBase() : nullptr;
            diagnostic.staged = !control.Target() && static_cast<bool>(remembered);
            if (actor && actor->GetFormID() == diagnostic.selection.bound && actorBase
                && (!remembered || actorBase->GetFormID() == remembered.base)) {
                if (const char* name = actor->GetDisplayFullName()) {
                    diagnostic.targetName = name;
                }
                auto sample = backend.Inspect(*actor, *context.player);
                const auto choice = BackendForTarget(sample.actor.humanoidSkeleton);
                const bool coexistence = choice.backend == ScaleBackend::native && gtsStatus.availability != GtsAvailability::absent;
                diagnostic.backend = choice.status;
                diagnostic.humanoidSkeleton = sample.actor.humanoidSkeleton;
                diagnostic.gtsReference = coexistence && sample.actor.humanoidSkeleton != false;
                diagnostic.sex = sample.actor.sex;
                diagnostic.loaded = sample.actor.scene.loaded;
                diagnostic.alive = sample.actor.alive;
                diagnostic.targetScene = sample.actor.scene.id;
                diagnostic.sameScene = sample.actor.scene.id && sample.actor.scene.id == sample.playerScene.id
                    && sample.actor.scene.interior == sample.playerScene.interior;
                diagnostic.readbackBlocked = choice.backend == ScaleBackend::gts && unconfirmedGtsWrites.contains(sample.actor.id);
                diagnostic.nativeBlocked = coexistence && nativeWrites.Blocked(sample.actor.id,
                    held ? targetHandle.native_handle() : RE::ActorHandle(actor).native_handle());
                if (EligibleActor(sample)) {
                    if (coexistence) {
                        if (sample.actor.humanoidSkeleton == true) {
                            diagnostic.personalMaximum = gtsBackend.PersonalLimit(*actor);
                            sample.scale.personalLimit = diagnostic.personalMaximum;
                        }
                        diagnostic.needsModel = !backend.ReadModel(*actor);
                    }
                    if (choice.backend == ScaleBackend::gts && sample.actor.humanoidSkeleton == true) {
                        if (const auto gts = gtsBackend.Read(*actor, sample.scale.baseline)) {
                            diagnostic.actual = gts->visual;
                            diagnostic.personalMaximum = gts->personalLimit;
                            diagnostic.effectiveMaximum = gtsMotion.Limit(*gts);
                            diagnostic.minimum = gtsMotion.Minimum(*gts);
                            diagnostic.natural = gts->NaturalResetScale();
                            diagnostic.naturalSource = gts->baseline.source;
                        }
                    } else if (choice.backend == ScaleBackend::native && sample.scale.actual) {
                        diagnostic.actual = sample.scale.actual * sample.scale.overallPerReference / 100.0;
                        diagnostic.minimum = control.EffectiveMinimum(sample);
                        diagnostic.effectiveMaximum = control.EffectiveMaximum(sample);
                        diagnostic.naturalSource = sample.scale.baseline.source;
                        if (const auto original = sample.scale.baseline.TrustedReference()) {
                            diagnostic.natural = *original * (sample.scale.overallPerReference / 100.0);
                        }
                    }
                }
            }
        }
        PublishTargetDiagnostics(std::move(diagnostic));
    }

    bool QueueTargetRequest(TargetRequest request)
    {
        const auto* tasks = SKSE::GetTaskInterface();
        if (!tasks) {
            return false;
        }
        tasks->AddTask([request] {
            auto outcome = TargetActionResult::unavailable;
            try {
                if (MainThread()) {
                    const auto context = CurrentContext();
                    const auto console = context.targetMenu ? RE::Console::GetSelectedRef() : RE::NiPointer<RE::TESObjectREFR>{};
                    const auto selected = ReadTargetSelection(context, console.get(), Clock::now());
                    outcome = CheckTargetRequest(request, selected);
                    if (outcome == TargetActionResult::ready && request.epoch != targetMenuEpoch.load()) {
                        outcome = TargetActionResult::changed;
                    }
                    if (outcome == TargetActionResult::ready) {
                        if (request.action == TargetAction::unbind) {
                            targetHandle.reset();
                            control.Forget();
                            rememberedBinding.store({});
                            StopMotion();
                            SelectBackend();
                            feedback = 0;
                            spdlog::info("Unbound {:08X} via settings menu", request.expectedTarget);
                            outcome = TargetActionResult::applied;
                        } else {
                            const bool self = request.action == TargetAction::bindPlayer;
                            auto* target = self ? static_cast<RE::TESObjectREFR*>(context.player) : console.get();
                            outcome = TryBind(target, *context.player, self ? "settings player" : "settings console")
                                ? TargetActionResult::applied : TargetActionResult::failed;
                        }
                        nextHudUpdate = {};
                    }
                    nextTargetDiagnostics = {};
                    UpdateTargetDiagnostics(Clock::now());
                }
            } catch (const std::exception& error) {
                spdlog::error("Target menu task failed: {}", error.what());
                outcome = TargetActionResult::failed;
            }
            SetTargetMenuResult(request.epoch, outcome);
        });
        return true;
    }
}
