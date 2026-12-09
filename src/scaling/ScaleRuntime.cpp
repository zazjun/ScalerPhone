// SPDX-License-Identifier: Apache-2.0
#include "RuntimeState.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace ScalerPhone::RuntimeDetail
{
    NativeScaleBackend backend;
    GtsScaleBackend gtsBackend;
    GtsMotion gtsMotion;
    NativeWriteGuard nativeWrites;
    GtsRuntimeStatus gtsStatus;
    bool nativeVerified{};
    bool backendsProbed{};
    ScaleBackend activeBackend{ ScaleBackend::blocked };
    std::unordered_set<FormID> unconfirmedGtsWrites;
    ScaleControl control;
    HoldRepeat hold;
    DeferredScale deferredScale;
    ScaleInputBridge scaleInputs;
    Clock::time_point lastFrame;

    void StopMotion()
    {
        control.CancelMotion();
        gtsMotion.Cancel();
        hold.Cancel();
        deferredScale.Cancel();
        scaleInputs.Revoke();
    }

    bool NativeCoexistence()
    {
        return activeBackend == ScaleBackend::native && gtsStatus.availability != GtsAvailability::absent;
    }

    BackendChoice BackendForTarget(std::optional<bool> humanoidSkeleton)
    {
        if (!backendsProbed || backendStatus == BackendStatus::inputRejected) {
            return {ScaleBackend::blocked, backendStatus};
        }
        return ChooseBackend(gtsStatus.availability, settings.forceNative, nativeVerified, humanoidSkeleton);
    }

    void SelectBackend(std::optional<bool> humanoidSkeleton)
    {
        const auto choice = BackendForTarget(humanoidSkeleton);
        if (choice.backend != activeBackend || choice.status != backendStatus) {
            StopMotion();
            activeBackend = choice.backend;
            backendStatus = choice.status;
            nextTargetDiagnostics = {};
            nextHudUpdate = {};
            spdlog::info("Scale backend mode={} force-native={} GTS-status={} native-verified={}",
                         static_cast<int>(backendStatus), settings.forceNative, static_cast<int>(gtsStatus.availability), nativeVerified);
        }
    }

    void CheckTargetBinding(FormID deleted)
    {
        if (loadingSave.load() || resetRequested.load()) return;
        const auto saved = rememberedBinding.load();
        const auto reference = BoundTarget(control, saved);
        if (!reference || (deleted && deleted != reference)) return;
        if (!deleted) {
            const auto held = targetHandle.get();
            const auto* form = held ? static_cast<RE::TESForm*>(held.get()) : RE::TESForm::LookupByID(reference);
            if (!form) return;
            const auto* actor = form->As<RE::Actor>();
            const auto* base = actor ? actor->GetActorBase() : nullptr;
            const bool invalid = form->GetFormID() != reference || form->IsDeleted() || !actor || actor->IsDead(false);
            if (!InvalidBinding(saved, base ? std::optional{base->GetFormID()} : std::nullopt, invalid)) return;
        }
        if (ClearInvalidBinding(control, targetHandle, rememberedBinding, saved, reference)) {
            StopMotion();
            SelectBackend();
            ++targetMenuEpoch;
            nextHudUpdate = {};
            nextTargetDiagnostics = {};
            spdlog::info("Target removed {:08X}", reference);
            Notify(TextKey::notify_target_invalid);
        }
    }

    TargetSample Inspect(RE::PlayerCharacter& player)
    {
        CheckTargetBinding();
        const auto actor = targetHandle.get();
        TargetSample sample;
        if (actor) sample.native = backend.Inspect(*actor, player);
        SelectBackend(sample.native.actor.humanoidSkeleton);
        if (actor) {
            if (activeBackend == ScaleBackend::gts && sample.native.actor.humanoidSkeleton == true
                && EligibleActor(sample.native)
                && !unconfirmedGtsWrites.contains(sample.native.actor.id)) {
                sample.gts = gtsBackend.Read(*actor, sample.native.scale.baseline);
            }
            if (NativeCoexistence() && EligibleActor(sample.native) && sample.native.scale.actual) {
                if (sample.native.actor.humanoidSkeleton == true && gtsStatus.availability == GtsAvailability::compatible) {
                    sample.native.scale.personalLimit = gtsBackend.PersonalLimit(*actor);
                }
                sample.model = backend.ReadModel(*actor);
                if (nativeWrites.Observe(sample.native.actor.id, sample.native.scale.actual, sample.model, targetHandle.native_handle())) {
                    ReportNativeConflict(sample.native.actor.id);
                }
            }
        }
        gtsMotion.ObserveTarget(sample.gts);
        return sample;
    }

    bool CanControl(const TargetSample& sample)
    {
        if (activeBackend == ScaleBackend::gts) {
            return sample.native.actor.id == control.Target() && EligibleActor(sample.native) && sample.gts.has_value();
        }
        const bool needsPersonalLimit = gtsStatus.availability == GtsAvailability::compatible
            && sample.native.actor.humanoidSkeleton == true;
        return activeBackend == ScaleBackend::native && (!needsPersonalLimit || sample.native.scale.personalLimit)
            && control.CanWrite(sample.native, true)
            && (!NativeCoexistence() || (sample.model && !nativeWrites.Blocked(sample.native.actor.id, targetHandle.native_handle())));
    }

    bool StopOwnedGtsTransition(const GtsScaleSample& sample)
    {
        const auto command = gtsMotion.StopOwnedTransition(sample);
        const auto actor = targetHandle.get();
        if (!command || !actor) return false;
        const auto stopped = gtsBackend.Apply(*actor, sample, gtsMotion, *command, true, true);
        spdlog::debug("Stop prior ScalerPhone transition {:08X}, requested={} acknowledged={}",
                      control.Target(), *command, stopped.target.value_or(0));
        return stopped.target && std::abs(*stopped.target - *command) <= std::max(0.0001F, *command * 0.0001F);
    }

    bool QueueGtsNudge(const GtsScaleSample& sample, int count, bool canGrow)
    {
        const auto step = control.Step();
        if (settings.Deferred() && !deferredScale.Pending()) {
            auto planned = gtsMotion;
            if (planned.StopOwnedTransition(sample)) {
                if (!planned.NudgeFromVisible(sample, count, step, canGrow)) return false;
                if (StopOwnedGtsTransition(sample)) {
                    gtsMotion = std::move(planned);
                    return true;
                }
                // The target or pose changed before the hold could be verified.
                const auto actor = targetHandle.get();
                const auto current = actor ? gtsBackend.Read(*actor, {}) : std::nullopt;
                return current && gtsMotion.Nudge(*current, count, step, canGrow);
            }
        }
        return gtsMotion.Nudge(sample, count, step, canGrow, deferredScale.Pending());
    }

    void Nudge(const TargetSample& sample, int count, Clock::time_point now)
    {
        if (!count || !CanControl(sample)) {
            return;
        }
        const bool canGrow = control.CanGrow(sample.native.actor);
        const bool accepted = sample.gts ? QueueGtsNudge(*sample.gts, count, canGrow)
            : control.Nudge(sample.native, count, activeBackend == ScaleBackend::native, deferredScale.Pending());
        if (accepted) {
            if (settings.Deferred()) deferredScale.Adjusted(now);
            ShowFeedback(count > 0 ? 1 : -1);
            const auto requested = sample.gts ? gtsMotion.Requested() : control.Requested();
            spdlog::info("Nudge {:08X} count={} step={} requested={}", control.Target(), count, control.Step(), *requested);
        } else if (count > 0 && !canGrow) {
            spdlog::debug("Grow denied for {:08X}", control.Target());
        }
    }

    bool CanUsePhoneControls(const Context& context, Clock::time_point now)
    {
        if (!context.gameplay || loadingSave.load() || resetRequested.load() || !phoneHud.Ready(now)) return false;
        const bool active = HasActivePhoneSession(context.player);
        return PhoneControlsAllowed(active, handsetEquipChanged.Pending());
    }

    bool RequestReset(const Context& context, const char* route)
    {
        if (!CanUsePhoneControls(context, Clock::now())) return false;
        const auto sample = Inspect(*context.player);
        if (!CanUsePhoneControls(context, Clock::now())) return false;
        const auto controllable = CanControl(sample);
        const auto accepted = controllable && (sample.gts
            ? gtsMotion.Reset(*sample.gts) : control.Reset(sample.native, true));
        if (accepted) {
            scaleInputs.OnResetAccepted(hold);
            if (settings.Deferred()) {
                deferredScale.Adjusted(Clock::now());
            }
            ShowFeedback(2);
            const auto requested = sample.gts ? gtsMotion.Requested() : control.Requested();
            spdlog::info("Reset {:08X} via {} requested={}", control.Target(), route, *requested);
        } else {
            const auto& baseline = sample.gts ? sample.gts->baseline : sample.native.scale.baseline;
            auto message = TextKey::notify_reset_unavailable;
            if (controllable && control.UsesNaturalReset() && !baseline.TrustedReference()) {
                message = baseline.source == NaturalSource::indexPending
                    ? TextKey::notify_reset_baseline_pending : TextKey::notify_reset_no_baseline;
            }
            Notify(message);
            spdlog::info("Reset rejected {:08X} via {}: unavailable target, baseline or write limit",
                         control.Target(), route);
        }
        return true;
    }

    void Advance(RE::PlayerCharacter& player, const TargetSample& sample, double seconds, bool freshHold, Clock::time_point now)
    {
        if (!control.IsMoving() && !gtsMotion.IsMoving() && !hold.Held()) {
            return;
        }
        if (!CanControl(sample)) {
            StopMotion();
            return;
        }
        // Count elapsed time only for existing holds. A press in this poll starts at zero.
        if (!freshHold) {
            Nudge(sample, hold.Advance(seconds), now);
        }
        if (deferredScale.Waiting(now, hold.Held())) return;
        if (deferredScale.Pending()) {
            deferredScale.Cancel();
            const bool ready = sample.gts ? gtsMotion.Resume(*sample.gts, control.CanGrow(sample.native.actor))
                                          : control.Resume(sample.native, activeBackend == ScaleBackend::native);
            if (!ready) {
                spdlog::info("Deferred scale rejected for {:08X}: target permissions or limits changed", control.Target());
                return;
            }
        }
        if (activeBackend == ScaleBackend::gts && sample.gts) {
            const bool canGrow = control.CanGrow(sample.native.actor);
            const bool resetting = gtsMotion.IsResetting();
            GtsWriteResult result;
            if (resetting) {
                const auto actor = targetHandle.get();
                if (!actor || actor->GetFormID() != sample.native.actor.id) {
                    StopMotion();
                    return;
                }
                result = gtsBackend.ApplyReset(*actor, *sample.gts, gtsMotion, seconds);
                if (gtsMotion.ResetStalled()) {
                    StopMotion();
                    spdlog::info("GTS target stopped converging during reset {:08X}", control.Target());
                    Notify(TextKey::notify_reset_gts_busy);
                    return;
                }
            } else if (const auto command = gtsMotion.Advance(*sample.gts, seconds, canGrow)) {
                const auto actor = targetHandle.get();
                if (actor) result = gtsBackend.Apply(*actor, *sample.gts, gtsMotion, *command, canGrow);
                if (!result.command) {
                    StopMotion();
                    spdlog::debug("GTS command cancelled before write after refreshed checks {:08X}", control.Target());
                }
            }
            if (!result.command) return;
            if (!result.submitted) {
                StopMotion();
                spdlog::warn("GTS setter rejected {:08X} command={}", control.Target(), *result.command);
                if (resetting) {
                    Notify(TextKey::notify_reset_gts_rejected);
                }
            } else if (!result.target || !gtsMotion.Confirm(*result.target)) {
                unconfirmedGtsWrites.insert(control.Target());
                StopMotion();
                spdlog::warn("GTS command not confirmed; stopped {:08X} command={} received={}", control.Target(), *result.command, result.target.value_or(0));
                Notify(TextKey::notify_reset_gts_unconfirmed);
            } else {
                spdlog::debug("GTS write {:08X} target={} visual-before={} personal-max={} effective-max={}",
                              control.Target(), *result.target, sample.gts->visual, sample.gts->personalLimit, gtsMotion.Limit(*sample.gts).value_or(0));
            }
            return;
        }
        if (const auto command = control.Advance(sample.native, seconds, activeBackend == ScaleBackend::native)) {
            const auto actor = targetHandle.get();
            auto before = sample.native;
            if (actor && before.scale.personalLimit) {
                before.scale.personalLimit = gtsBackend.PersonalLimit(*actor);
                if (!before.scale.personalLimit) {
                    StopMotion();
                    return;
                }
            }
            const auto result = actor ? backend.Apply(*actor, player, control, before, *command, true) : NativeWriteResult{};
            const auto actual = result.readback;
            if (!actual || !control.Confirm(*actual)) {
                spdlog::warn("Native write rejected or readback changed {:08X} command={} actual={}",
                             control.Target(), *command, actual.value_or(0));
                StopMotion();
                if (NativeCoexistence() && result.attempted && nativeWrites.Block(control.Target(), targetHandle.native_handle())) {
                    ReportNativeConflict(control.Target());
                }
                return;
            }
            if (NativeCoexistence()) {
                nativeWrites.Record(control.Target(), *actual, backend.ReadModel(*actor), targetHandle.native_handle());
            }
            spdlog::debug("Write {:08X} raw={} overall={:.6f}", control.Target(), *actual,
                          *actual * sample.native.scale.overallPerReference / 100.0);
        }
    }

    void TickScaleInput(Clock::time_point now)
    {
        if (menuOpened.exchange(false)) {
            StopMotion();
        }
        if (!armed) {
            lastFrame = {};
            return;
        }
        const auto context = CurrentContext();
        if (resetRequested.exchange(false) || context.endSession) {
            EndSession();
            return;
        }
        CheckHandset(context.player);
        const bool stalled = lastFrame != Clock::time_point{} && now - lastFrame >= ScaleInputBridge::lease;
        const double seconds = lastFrame == Clock::time_point{} ? 0.0 : std::chrono::duration<double>(now - lastFrame).count();
        lastFrame = now;
        if (!CanUsePhoneControls(context, now)) {
            StopMotion();
            return;
        }
        if (stalled && settings.Deferred()) {
            StopMotion();
        } else if (stalled) {
            hold.Cancel();
            scaleInputs.Revoke();
        }
        const auto sample = Inspect(*context.player);
        if (!CanUsePhoneControls(context, now)) {
            StopMotion();
            return;
        }
        bool canControl = CanControl(sample);
        const auto directions = canControl ? NudgeDirections(control, gtsMotion, sample.native, sample.gts, deferredScale.Pending())
                                           : ScaleDirections{};
        const auto batch = scaleInputs.Refresh(now, canControl, directions);
        if (handsetEquipChanged.Pending()) {
            StopMotion();
            return;
        }
        if (batch.restarted) {
            hold.Cancel();
        }
        bool freshHold = false;
        for (std::size_t index = 0; index < batch.size; ++index) {
            const auto& action = batch.events[index];
            switch (action.kind) {
            case ScaleInputKind::step:
                if (control.CycleStep(action.direction, true)) {
                    ShowFeedback(3);
                    spdlog::info("Step {:.2f}", control.Step());
                }
                break;
            case ScaleInputKind::unbind:
                if (const auto unbound = ClearBinding(control, targetHandle, rememberedBinding)) {
                    StopMotion();
                    SelectBackend();
                    canControl = false;
                    feedback = 0;
                    ++targetMenuEpoch;
                    nextHudUpdate = {};
                    nextTargetDiagnostics = {};
                    WakePhone();
                    spdlog::info("Unbound {:08X} via unbind key", *unbound);
                    Notify(TextKey::notify_target_unbound);
                }
                break;
            case ScaleInputKind::press:
                if (canControl && hold.Press(action.direction)) {
                    freshHold = true;
                    Nudge(sample, action.direction, now);
                }
                break;
            case ScaleInputKind::release: {
                const bool wasHeld = hold.Held();
                hold.Release(action.direction);
                if (settings.Deferred() && wasHeld && !hold.Held() && (control.IsMoving() || gtsMotion.IsMoving())) {
                    deferredScale.Adjusted(now);
                }
                break;
            }
            case ScaleInputKind::wheel:
                if (canControl) {
                    Nudge(sample, action.direction, now);
                }
                break;
            }
        }
        if (menuOpened.load() || resetRequested.load() || handsetEquipChanged.Pending()) {
            StopMotion();
            return;
        }
        Advance(*context.player, sample, stalled ? 0.0 : seconds, freshHold, now);
    }
}
