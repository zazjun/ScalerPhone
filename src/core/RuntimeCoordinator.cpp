// SPDX-License-Identifier: Apache-2.0
#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <Windows.h>
#include <dinput.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/msvc_sink.h>

#include "RuntimeState.h"
#include "Persistence.h"
#include "RuntimeLifecycle.h"
#include "RuntimeProfile.h"
#include "GtsScale.h"
#include "HandsetState.h"
#include "DeferredScale.h"
#include "HudPrompt.h"
#include "InputController.h"
#include "NativeScale.h"
#include "PhoneHud.h"
#include "RemoteTargetProbe.h"
#include "RuntimeHooks.h"
#include "StartupLog.h"
#include "SettingsMenu.h"
#include "ShortcutKeys.h"
#include "DynamicScreenBridge.h"
#if defined(SCALERPHONE_AE_PROBE)
#include "AeRuntimeProbe.h"
#endif
#if defined(SCALERPHONE_M5_PROBE)
#include "GameProbe.h"
#endif

#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <unordered_set>

namespace ScalerPhone
{
    namespace RuntimeDetail
    {
        constexpr auto recordsFile = "ScalerPhone.esp";
        constexpr RE::FormID handsetLocalId = 0x800;
        constexpr RE::FormID powerLocalId = 0x801;
        constexpr RE::FormID firstPersonModelId = 0x803;
        constexpr RE::FormID eitherHandSlot = 0x13F44;
        constexpr RE::FormID voiceSlot = 0x25BEE;

        Settings settings;
        SettingsPaths settingsPaths;
        std::optional<LanguageCatalog> languageCatalog;
        const Language* activeLanguage{};
        bool hasPersistedSettings{};
        std::atomic<InputRouting> inputRouting{Settings{}.Routing()};
        std::atomic<HandsetAttackState> handsetAttackState{};
        RemoteProbeMailbox pendingProbes;
        std::atomic_bool settingsMenuOpen{false};
        std::atomic_uint64_t targetMenuEpoch{1};
        BackendStatus backendStatus{};

        Clock::time_point nextHudUpdate;
        Clock::time_point lastFeedback;
        int feedback{};
        bool hudReadyLogged{};
        RE::ActorHandle targetHandle;
        std::atomic_uint64_t bindingRevision{};
        std::atomic<BindingRecord> rememberedBinding{};
        std::atomic_bool loadingSave{};
        std::atomic_bool resetRequested{ false };
        std::atomic_uint loadGeneration{};
        std::atomic<GrantRuntimeState> runtimeState{GrantRuntimeState::awaitingDataLoaded};
        std::atomic_bool menuOpened{};
        std::atomic_bool waitingForPlayerEquip{};
        std::atomic_bool phoneWakeQueued{};
        std::atomic<HWND> gameWindow{};
        UINT_PTR toggleTimer{};
        RE::FormID dynamicCell{};
        const RE::SpellItem* phonePower{};
        std::atomic_bool canSaveGrant{};
        EquipGrantCheck equipGrantCheck;
        std::mutex handsetGrantMutex;
        bool grantSessionActive{};
        bool reconcileGrantOnLoad{};
        GrantState handsetGrant;
        GrantRetryTimer grantRetryTimer;
        void WakePhone();
        void RefreshPhoneTimer();
        void DrainRemoteProbes();
        void ClosePhone();
        int toggleVirtualKey{};
        int bindVirtualKey{};
        int resetVirtualKey{};
        ShortcutPress toggleEdge;
        ShortcutPress bindEdge;
        ShortcutPress resetEdge;
        bool (*frameworkBlockingWindow)(){};

        std::shared_ptr<spdlog::sinks::sink> OpenLog(const std::filesystem::path& directory)
        {
            if (directory.empty()) {
                return {};
            }
            try {
                return std::make_shared<spdlog::sinks::basic_file_sink_mt>((directory / "ScalerPhone.log").string(), true);
            } catch (const std::exception& error) {
                OutputDebugStringA(error.what());
                return {};
            }
        }

        void InitializeLog()
        {
            wchar_t overridePath[4096]{};
            auto length = GetEnvironmentVariableW(L"SCALERPHONE_LOG_DIR", overridePath,
                                                         static_cast<DWORD>(std::size(overridePath)));
            if (!length) {
                length = GetEnvironmentVariableW(L"SCALERPHONE_M2_LOG_DIR", overridePath,
                                                 static_cast<DWORD>(std::size(overridePath)));
            }
            const auto requested = length && length < std::size(overridePath) ? std::filesystem::path(overridePath)
                                                                              : std::filesystem::path{};
            const auto standard = SKSE::log::log_directory().value_or(std::filesystem::path{});
            const auto directory = SelectStartupLogDirectory(requested, standard);
            auto sink = OpenLog(directory);
            if (!sink && directory != standard) {
                sink = OpenLog(standard);
            }
            if (!sink) {
                sink = std::make_shared<spdlog::sinks::msvc_sink_mt>();
            }
            spdlog::set_default_logger(std::make_shared<spdlog::logger>("ScalerPhone", std::move(sink)));
            spdlog::set_level(spdlog::level::debug);
            spdlog::flush_on(spdlog::level::info);
        }

        bool MainThread()
        {
            const auto* main = RE::Main::GetSingleton();
            return main && main->threadID == GetCurrentThreadId();
        }

        bool GameWindowForeground()
        {
            const auto window = gameWindow.load();
            return window && GetForegroundWindow() == window;
        }

        Context CurrentContext()
        {
            Context context;
            if (loadingSave.load()) {
                return context;
            }
            context.ui = RE::UI::GetSingleton();
            context.player = RE::PlayerCharacter::GetSingleton();
            if (!context.ui || !context.player) {
                return context;
            }
            auto& ui = *context.ui;
            context.endSession = ui.IsMenuOpen("Main Menu") || context.player->IsDead(false);
            context.loadingMenu = ui.IsMenuOpen("Loading Menu");
            const auto* main = RE::Main::GetSingleton();
            gameWindow.store(main ? reinterpret_cast<HWND>(main->wnd) : nullptr);
            if (context.endSession || !GameWindowForeground() || !context.player->Is3DLoaded()
                || context.loadingMenu || ui.IsMenuOpen("Dialogue Menu")) {
                return context;
            }
            const bool consoleOpen = ui.IsMenuOpen(RE::Console::MENU_NAME);
            const bool noVanillaMenu = !consoleOpen && !ui.IsItemMenuOpen()
                && !ui.IsApplicationMenuOpen() && !ui.IsModalMenuOpen();
            context.gameplayAttackMapping = noVanillaMenu && !ui.GameIsPaused() && !ui.IsMenuOpen(RE::CursorMenu::MENU_NAME);
            if (!ui.IsShowingMenus()) return context;
            const bool frameworkOpen = settingsMenuOpen.load();
            const bool prismaFocused = phoneHud.HasAnyFocus();
            const bool overlayFocused = frameworkOpen || prismaFocused || (frameworkBlockingWindow && frameworkBlockingWindow());
            context.console = consoleOpen && !overlayFocused;
            const auto gtsMenu = gtsStatus.availability != GtsAvailability::absent ? ui.GetMenu("GTSMenu") : RE::GPtr<RE::IMenu>{};
            const bool gtsMenuCapturing = gtsMenu && gtsMenu->UpdateUsesCursor();
            const bool noGameMenu = noVanillaMenu && !gtsMenuCapturing;
            context.gameplayAttackMapping = context.gameplayAttackMapping && !gtsMenuCapturing;
            context.gameplay = context.gameplayAttackMapping && !overlayFocused;
            context.targetMenu = frameworkOpen && noGameMenu && !prismaFocused;
            return context;
        }

        bool RemoteProbeHudActive(const Context& context, Clock::time_point now)
        {
            return context.gameplay && context.player && armed && !loadingSave.load() && !resetRequested.load()
                && phoneHud.Ready(now);
        }

        void ClearRemoteProbeHud()
        {
            auto state = handsetAttackState.load();
            state.hudActive = false;
            handsetAttackState.store(state);
            pendingProbes.Clear();
        }

        HandsetAttackState SampleHandsetAttack(const Context& context)
        {
            const auto generation = loadGeneration.load();
            const auto probeEpoch = pendingProbes.Epoch();
            const auto phone = InspectHandset(context.player);
            auto state = handsetAttackState.load();
            if (state.generation != generation) state = {};
            state.generation = generation;
            state.probeEpoch = probeEpoch;
            state.equipment = phone.equipment;
            if (phone.equipment.equipped != PhoneHand::none) state.lastValidHand = phone.equipment.equipped;
            state.drawn = phone.Drawn();
            state.gameplayMapping = context.gameplayAttackMapping;
            state.hudActive = RemoteProbeHudActive(context, Clock::now());
            const bool protectsDrawnHand = state.drawn && (state.equipment.equipped != PhoneHand::none || state.equipment.bothEquipped);
            state.keys = state.hudActive || protectsDrawnHand ? ReadHandsetAttackKeys() : HandsetAttackKeys{};
            handsetAttackState.store(state);
            return state;
        }

        void ApplySettings(const Settings& config)
        {
            const bool initializing = !activeLanguage;
            const auto changes = CompareRuntimeSettings(settings, config);
            if (changes.scale || changes.backend) {
                StopMotion();
            }
            if (initializing || changes.scale) {
                control.Configure(config.Scale());
                gtsMotion.Configure(config.Scale(), config.maximum > 0.0 ? std::optional(config.maximum) : std::nullopt);
            }
            if (initializing || changes.repeat) {
                hold.Configure(config.delay, config.interval);
            }
            if (initializing || changes.step) {
                control.SetStep(config.defaultStep);
            }
            if (changes.backend) {
                nativeWrites.ClearObservations();
            }
            const bool closeUnequipped = settings.allowUnequippedHUD && !config.allowUnequippedHUD;
            const bool loggingChanged = settings.verbose != config.verbose;
            settings = config;
            if (initializing || changes.language) {
                activeLanguage = &languageCatalog->Find(config.language);
                HudLanguage::SetPauseLanguage(*activeLanguage);
                nextTargetDiagnostics = {};
            }
            if (changes.dynamicScreen) {
                Screen::ConfigureDynamicScreen(config.dynamicScreen, static_cast<unsigned>(config.dynamicScreenMaxHz));
            }
            if (closeUnequipped && armed && openedHand == PhoneHand::none) {
                ClosePhone();
            }
            if (changes.backend) {
                const auto target = targetHandle.get();
                SelectBackend(target ? backend.HumanoidSkeleton(*target) : std::nullopt);
            }
            if (initializing || changes.routing) {
                inputRouting.store(config.Routing());
            }
            if (initializing || changes.shortcuts) {
                const auto virtualKey = [](int key) {
                    return key ? static_cast<int>(MapVirtualKeyW(WindowsScanCode(key), MAPVK_VSC_TO_VK_EX)) : 0;
                };
                toggleVirtualKey = virtualKey(config.ToggleKey());
                bindVirtualKey = virtualKey(config.bind);
                resetVirtualKey = virtualKey(config.reset);
                toggleEdge = {};
                bindEdge = {};
                resetEdge = {};
            }
            if (changes.display || changes.scale || changes.backend || changes.step || changes.dynamicScreen) {
                // UpdatePhone will publish a new snapshot through the existing session checks.
                nextHudUpdate = {};
            }
            if (initializing || loggingChanged) {
                spdlog::set_level(config.verbose ? spdlog::level::debug : spdlog::level::info);
            }
        }

        void ReadSettings()
        {
            const auto directory = SKSE::log::log_directory();
            const auto legacy = directory ? *directory / "ScalerPhone.ini" : std::filesystem::path{};
            auto paths = ResolveSettingsPaths(&settings, legacy);
            languageCatalog.emplace(ResolveLanguageDirectory(paths.languages),
                [](const std::filesystem::path& file, std::size_t line, const char* warning) {
                    spdlog::warn("ScalerPhone language {}:{}: {}", WideToUtf8(file.native()), line, warning);
                });
            ApplySettings(ReadOrCreateSettings(paths, &hasPersistedSettings));
            settingsPaths = std::move(paths);
            const auto path = settingsPaths.user.u8string();
            spdlog::info("User configuration: {}", std::string_view(reinterpret_cast<const char*>(path.data()), path.size()));
        }

        bool PersistSettings(const Settings& config)
        {
            const auto path = settingsPaths.user.u8string();
            const std::string_view pathText(reinterpret_cast<const char*>(path.data()), path.size());
            try {
                if (SaveSettingsFile(settingsPaths.user, config)) {
                    spdlog::info("ScalerPhone wrote INI: {}", pathText);
                    return true;
                }
            } catch (const std::exception& error) {
                spdlog::warn("ScalerPhone INI save error: {}", error.what());
            }
            spdlog::warn("ScalerPhone could not write INI: {}", pathText);
            return false;
        }

        void ApplyPendingSettings()
        {
            // All consumers run on the game thread. Release the menu lock before
            // applying a snapshot or doing I/O so the next draw can queue edits.
            for (const auto& command : TakePendingSettings()) {
                if (const auto* config = std::get_if<Settings>(&command)) {
                    ApplySettings(*config);
                    continue;
                }
                const auto action = std::get<SettingsAction>(command);
                if (action == SettingsAction::restoreDefaults) {
                    if (const auto restored = ApplySettingsDefaults(ReadDefaultSettings(settingsPaths))) {
                        ApplySettings(*restored);
                    }
                } else if (ShouldSaveSettings(settings, action)) {
                    const bool verified = PersistSettings(settings);
                    CompleteSettingsSave(settings, verified);
                    if (!verified && action == SettingsAction::saveOnClose) {
                        Notify(TextKey::notify_settings_write_failed);
                    }
                }
            }
        }

        void __stdcall OnFrameworkMenu(int event)
        {
            if (event == 1 || event == 2) {
                settingsMenuOpen.store(event == 1);
                if (event == 2) QueueSettingsSaveOnClose();
                ++targetMenuEpoch;
                scaleInputs.Revoke();
                menuOpened.store(true);
                WakePhone();
            }
        }

        void ObserveHud(const RE::UIMessage& message)
        {
            try {
                prompt.Observe(message);
            } catch (...) {
                prompt.Clear();
            }
        }

        void Notify(TextKey key, std::initializer_list<std::string_view> args)
        {
            const auto message = activeLanguage->Format(key, args);
            if (!message.empty()) RE::DebugNotification(message.c_str());
        }

        const char* SkeletonDescription(std::optional<bool> humanoid)
        {
            if (!humanoid) return "unavailable";
            return *humanoid ? "humanoid" : "non-humanoid(native-SetScale)";
        }

        bool TryBind(RE::TESObjectREFR* ref, RE::PlayerCharacter& player, const char* source,
                     std::optional<std::uint64_t> probe)
        {
            auto* actor = ref ? ref->As<RE::Actor>() : nullptr;
            const RE::ActorHandle candidate(actor);
            const auto observation = actor && candidate ? backend.Inspect(*actor, player) : Observation{};
            if (!control.Bind(observation, armed)) {
                if (probe) {
                    if (*probe) {
                        const auto& target = observation.actor;
                        const char* reason = !armed ? "session-closed" : !actor ? "no-actor" : !candidate ? "no-handle"
                            : !target.id || !target.isActor ? "invalid-observation" : !target.alive ? "not-alive-or-enabled"
                            : !target.scene.loaded || !observation.playerScene.loaded ? "scene-not-loaded" : "scene-mismatch";
                        spdlog::debug("Probe {} BIND success=false reason={}", *probe, reason);
                    }
                } else {
                    spdlog::debug("Bind candidate unavailable via {}", source);
                }
                return false;
            }
            targetHandle = candidate;
            ++bindingRevision;
            unconfirmedGtsWrites.erase(control.Target());
            feedback = 0;
            StopMotion();
            SelectBackend(observation.actor.humanoidSkeleton);
            const auto* base = actor->GetActorBase();
            rememberedBinding.store(base ? BindingRecord{actor->GetFormID(), base->GetFormID()} : BindingRecord{});
            if (probe) {
                if (*probe) spdlog::debug("Probe {} BIND success=true source='{}' target={:08X}", *probe, source, control.Target());
                return true;
            }
            spdlog::info("Bound {:08X} via {}", control.Target(), source);
            const auto* race = actor->GetRace();
            spdlog::info("Target identity {:08X}: base={:08X} race={:08X} sex={} human-race={} giant-race={} skeleton={} can-grow={}", control.Target(),
                         base ? base->GetFormID() : 0, race ? race->GetFormID() : 0,
                         observation.actor.sex == Sex::female ? "female" : observation.actor.sex == Sex::male ? "male" : "unknown",
                         observation.actor.human, observation.actor.giant, SkeletonDescription(observation.actor.humanoidSkeleton),
                         control.CanGrow(observation.actor));
            const char* name = actor->GetDisplayFullName();
            Notify(TextKey::notify_selected, {name && *name ? name : activeLanguage->Text(TextKey::common_unknown).c_str()});
            if (activeBackend == ScaleBackend::gts && observation.actor.humanoidSkeleton == true) {
                if (const auto sample = gtsBackend.Read(*actor, observation.scale.baseline)) {
                    spdlog::info("GTS {:08X} visual={} target={} natural-without-reference={} ref={} personal-max={} effective-max={}",
                                 control.Target(), sample->visual, sample->target, sample->naturalWithoutReference,
                                 sample->currentReference, sample->personalLimit, gtsMotion.Limit(*sample).value_or(0.0F));
                } else {
                    spdlog::warn("GTS sample unavailable for {:08X}", control.Target());
                }
            }
            return true;
        }

        void ReportNativeConflict(FormID target)
        {
            StopMotion();
            nextHudUpdate = {};
            nextTargetDiagnostics = {};
            spdlog::warn("Native write suspended for {:08X}: reference or model readback conflict", target);
            Notify(TextKey::notify_native_conflict);
        }

        void ReportBindFailure()
        {
            spdlog::info("Bind rejected; previous target {:08X}", control.Target());
            Notify(TextKey::notify_bind_failed);
        }

        void TryRestoreBinding(RE::PlayerCharacter& player)
        {
            const auto saved = rememberedBinding.load();
            // A placed actor can regain a handle after streaming. For an active
            // dynamic actor, retain its original handle instead of adopting a recycled ID.
            if (!saved || (control.Target() && (targetHandle.get() || IsDynamicReference(saved.reference)))) return;
            auto* actor = RE::TESForm::LookupByID<RE::Actor>(saved.reference);
            const auto* base = actor ? actor->GetActorBase() : nullptr;
            if (!base || base->GetFormID() != saved.base || actor->IsDeleted() || actor->IsDead(false)) return;
            const auto sample = backend.Inspect(*actor, player);
            const RE::ActorHandle handle(actor);
            if (handle && control.Bind(sample, armed)) {
                targetHandle = handle;
                SelectBackend(sample.actor.humanoidSkeleton);
                spdlog::info("Restored saved binding {:08X} after HUD open: skeleton={}",
                             saved.reference, SkeletonDescription(sample.actor.humanoidSkeleton));
            }
        }

        void BindCurrentTarget(const Context& context)
        {
            auto& player = *context.player;
            const bool bound = BindPreferredTarget(armed,
                [&] {
                    const auto ref = prompt.Target(*context.ui);
                    return TryBind(ref.get(), player, "HUD/crosshair");
                },
                [&] {
                    const auto ref = RE::Console::GetSelectedRef();
                    return TryBind(ref.get(), player, "console");
                },
                [&] { return TryBind(&player, player, "phone holder"); });
            if (!bound) {
                ReportBindFailure();
            }
            nextHudUpdate = {};
        }

        bool BindContext(const Context& context)
        {
            return !handsetEquipChanged.Pending() && HasActivePhoneSession(context.player)
                && (context.console || context.gameplay) && phoneHud.Ready(Clock::now());
        }

        void RequestBinding(const Context& context, const char* route)
        {
            CheckHandset(context.player);
            const bool allowed = BindContext(context);
            spdlog::info("Bind key {} reached {}: HUD-open={} console={} gameplay={} ready={}",
                         settings.bind, route, armed, context.console, context.gameplay, allowed);
            if (allowed) {
                BindCurrentTarget(context);
            }
        }

        bool GrantSessionMatches(unsigned generation)
        {
            // Called with handsetGrantMutex held.
            return grantSessionActive && generation == loadGeneration.load();
        }

        unsigned StartGrantSession(std::optional<GrantState> state, bool fromLoad = false)
        {
            const std::scoped_lock lock(handsetGrantMutex);
            const auto generation = ++loadGeneration;
            pendingProbes.Clear();
            grantSessionActive = state.has_value() && canSaveGrant.load();
            handsetGrant = state.value_or(GrantState{});
            reconcileGrantOnLoad = grantSessionActive && fromLoad && handsetGrant.powerState == PowerState::awaitingEquip;
            equipGrantCheck.Clear();
            return generation;
        }

        GrantState SnapshotHandsetGrant()
        {
            const std::scoped_lock lock(handsetGrantMutex);
            return handsetGrant;
        }

        void ProcessHandsetGrant(unsigned generation);

        void CancelGrantTimer(std::uintptr_t timer) { KillTimer(nullptr, timer); }

        void RetryHandsetGrant(unsigned generation)
        {
            if (!grantRetryTimer.Schedule(runtimeState.load(), generation, [] {
                return SetTimer(nullptr, 0, 250, [](HWND, UINT, UINT_PTR timer, DWORD) {
                    if (const auto current = grantRetryTimer.Take(timer, CancelGrantTimer)) {
                        ProcessHandsetGrant(*current);
                    }
                });
            }, CancelGrantTimer)) spdlog::warn("ScalerPhone could not schedule its pending power grant");
        }

        void ProcessHandsetGrant(unsigned generation) try
        {
            if (!MainThread() || runtimeState.load() == GrantRuntimeState::terminated) return;
            bool reconcile;
            {
                const std::scoped_lock lock(handsetGrantMutex);
                if (!GrantSessionMatches(generation)) return;
                reconcile = reconcileGrantOnLoad && handsetGrant.powerState == PowerState::awaitingEquip;
                if (!reconcile && handsetGrant.powerState != PowerState::grantPending) return;
            }

            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* ui = RE::UI::GetSingleton();
            if (!RuntimeReady() || loadingSave.load() || !player || !player->GetParentCell() || !ui
                || ui->IsMenuOpen("Loading Menu") || ui->IsMenuOpen("Main Menu")) {
                RetryHandsetGrant(generation);
                return;
            }
            auto* power = const_cast<RE::SpellItem*>(phonePower);
            if (reconcile) {
                const auto sample = InspectHandset(player);
                const bool hasPower = player->HasSpell(power);
                if (!sample.sampled && !hasPower && !player->IsDead(false)) {
                    RetryHandsetGrant(generation);
                    return;
                }
                const std::scoped_lock lock(handsetGrantMutex);
                if (!GrantSessionMatches(generation)) return;
                handsetGrant.ReconcileLoaded(sample.equipment, hasPower);
                reconcileGrantOnLoad = false;
                if (!hasPower && sample.equipment.bothEquipped) {
                    equipGrantCheck.Request(Clock::now());
                }
            }

            GrantState attempt;
            {
                const std::scoped_lock lock(handsetGrantMutex);
                if (!GrantSessionMatches(generation)) return;
                attempt = handsetGrant;
            }
            if (attempt.powerState != PowerState::grantPending) return;
            attempt.TryGrantPower([&] { return player->HasSpell(power); }, [&] {
                if (generation == loadGeneration.load() && !loadingSave.load()) player->AddSpell(power);
            });
            if (attempt.powerState != PowerState::complete) {
                RetryHandsetGrant(generation);
                return;
            }
            const std::scoped_lock lock(handsetGrantMutex);
            if (GrantSessionMatches(generation)) {
                handsetGrant.powerState = PowerState::complete;
                spdlog::info("ScalerPhone first handset power grant confirmed");
            }
        }
        catch (const std::exception& error) {
            spdlog::warn("ScalerPhone handset grant will retry: {}", error.what());
            RetryHandsetGrant(generation);
        }

        void QueueHandsetGrant(unsigned generation)
        {
            if (const auto* tasks = SKSE::GetTaskInterface()) {
                tasks->AddTask([generation] { ProcessHandsetGrant(generation); });
            }
        }

        void UpdatePhone(Clock::time_point now)
        {
            if (resetRequested.exchange(false)) {
                EndSession();
            }
            const auto phoneContext = CurrentContext();
            SampleHandsetAttack(phoneContext);
            const auto* cell = phoneContext.player ? phoneContext.player->GetParentCell() : nullptr;
            const auto* world = cell && !cell->IsInteriorCell() ? phoneContext.player->GetWorldspace() : nullptr;
            const auto cellId = world ? world->GetFormID() : cell ? cell->GetFormID() : RE::FormID{};
            const auto previousCell = std::exchange(dynamicCell, cellId);
            const bool equipChanged = handsetEquipChanged.Consume();
            const bool drawBlocked = phoneContext.endSession || phoneContext.loadingMenu || loadingSave.load();
            if (!drawBlocked) CheckTargetBinding();
            if (equipChanged) StopMotion();
            const bool retireScreen = drawBlocked || equipChanged || (previousCell && previousCell != cellId);
            if (retireScreen) {
                Screen::InvalidateSession();
            }
            const bool correctingDualEquip = EnforceHandsetExclusivity(phoneContext, now);
            // The equip event and first wake can both precede slot finalization.
            // The bounded check also runs in item menus and with the HUD closed.
            if (!drawBlocked && equipGrantCheck.Pending()) {
                const auto generation = loadGeneration.load();
                std::uint64_t sequence;
                {
                    const std::scoped_lock lock(handsetGrantMutex);
                    sequence = equipGrantCheck.Sequence();
                }
                const auto equipment = InspectHandset(phoneContext.player).equipment;
                bool ready;
                {
                    const std::scoped_lock lock(handsetGrantMutex);
                    ready = !loadingSave.load() && GrantSessionMatches(generation)
                        && equipGrantCheck.Poll(handsetGrant, equipment, now, sequence);
                }
                if (ready) ProcessHandsetGrant(generation);
            }
            if (correctingDualEquip) {
                if (phoneContext.gameplay) waitingForPlayerEquip.store(false);
                UpdateTargetDiagnostics(now);
                return;
            }
            UpdatePhoneStance(phoneContext, now);
            if (phoneContext.gameplay) waitingForPlayerEquip.store(false);
            UpdateTargetDiagnostics(now);
            CheckHandset(phoneContext.player);
            const bool paused = !phoneContext.gameplay && !phoneContext.console;
            phoneHud.SetSuspended(paused, now);
            if (armed && !paused) {
                if (const auto* failure = phoneHud.Failure(now)) {
                    ClosePhone();
                    spdlog::warn("Phone HUD controls stopped: {}", failure);
                    Notify(TextKey::notify_hud_unresponsive);
                }
            }

            const auto physicalPhone = InspectHandset(phoneContext.player);
            static auto previousContent = Screen::Content::inactive;
            static const Language* screenLanguage{};
            static Clock::time_point nextScreenSample;
            static auto previousTimeFormat = TimeFormat::twelveHour;
            const bool canPresent = settings.dynamicScreen && !retireScreen && cellId &&
                !resetRequested.load() && !handsetEquipChanged.Pending() && phoneContext.player;
            const bool modelRefreshing = canPresent && !physicalPhone.sampled && !phoneContext.player->Is3DLoaded();
            const bool drawing = physicalPhone.weaponState == RE::WEAPON_STATE::kWantToDraw ||
                physicalPhone.weaponState == RE::WEAPON_STATE::kDrawing;
            const bool holdFrame = physicalPhone.weaponState == RE::WEAPON_STATE::kWantToSheathe ||
                physicalPhone.weaponState == RE::WEAPON_STATE::kSheathing ||
                (drawing && previousContent == Screen::Content::hold);
            const auto content = modelRefreshing ? Screen::Content::hold :
                Screen::HandsetContent(canPresent && physicalPhone.equipment.equipped != PhoneHand::none &&
                    physicalPhone.usablePose, physicalPhone.Drawn(), holdFrame, armed, !paused);
            const bool screenChanged = content != std::exchange(previousContent, content);
            const bool languageChanged = screenLanguage != std::exchange(screenLanguage, activeLanguage);
            const bool timeChanged = previousTimeFormat != std::exchange(previousTimeFormat, settings.timeFormat);
            if (content == Screen::Content::inactive) {
                Screen::InvalidateSession();
            } else if (content != Screen::Content::live && (screenChanged || languageChanged || timeChanged || now >= nextScreenSample)) {
                nextScreenSample = now + std::chrono::milliseconds(100);
                HudSnapshot physical;
                physical.screenPreview = content == Screen::Content::preview;
                physical.paused = content == Screen::Content::paused;
                physical.english = *activeLanguage;
                physical.timeFormat = settings.timeFormat;
                if (physical.paused) {
                    if (const auto* calendar = RE::Calendar::GetSingleton(); calendar && calendar->gameHour) {
                        physical.gameMinutes = GameClockMinutes(calendar->GetHour());
                    }
                }
                Screen::PresentDynamicScreen(*phoneContext.player, content, physical, now);
            }
            if (!armed) return;
            if (phoneHud.Ready(now) && !std::exchange(hudReadyLogged, true)) {
                spdlog::info("Phone HUD rendered and acknowledged");
            }
            static bool lastPublishedPaused = false;
            // Resume the direction display on the first unpaused update, even within the refresh interval.
            if (now < nextHudUpdate && paused == lastPublishedPaused && !screenChanged) {
                return;
            }
            nextHudUpdate = now + std::chrono::milliseconds(100);
            const auto context = CurrentContext();
            if (context.endSession) {
                EndSession();
                return;
            }

            HudSnapshot snapshot;
            snapshot.paused = !context.gameplay && !context.console;
            snapshot.english = *activeLanguage;
            snapshot.timeFormat = settings.timeFormat;
            snapshot.estimatedHeightMeters.unit = settings.lengthUnit;
            snapshot.immediate = settings.mode == ScaleMode::immediate;
            snapshot.deferredScale = settings.Deferred();
            if (const auto* calendar = RE::Calendar::GetSingleton(); calendar && calendar->gameHour) {
                snapshot.gameMinutes = GameClockMinutes(calendar->GetHour());
            }
            snapshot.hudScale = settings.hudScale;
            snapshot.hudCorner = settings.hudCorner;
            snapshot.marginX = settings.marginX;
            snapshot.marginY = settings.marginY;
            snapshot.step = control.Step();
            snapshot.feedback = feedback;
            snapshot.feedbackAgeMs = lastFeedback == Clock::time_point{} ? 999
                : std::chrono::duration_cast<std::chrono::milliseconds>(now - lastFeedback).count();
            const bool inspect = context.player && !snapshot.paused;
            if (inspect) TryRestoreBinding(*context.player);
            const auto sample = inspect ? Inspect(*context.player) : TargetSample{};
            snapshot.gts = activeBackend == ScaleBackend::gts;
            snapshot.gtsReference = NativeCoexistence() && sample.native.actor.humanoidSkeleton != false;
            snapshot.backendFallback = backendStatus == BackendStatus::fallbackVanilla;
            snapshot.writesBlocked = activeBackend == ScaleBackend::blocked;
            snapshot.targetIsPlayer = control.Target() == 0x14;
            if (inspect) {
                const auto overallScale = [](const NativeScale& scale) -> std::optional<double> {
                    if (!scale.actual) return std::nullopt;
                    return scale.actual * scale.overallPerReference / 100.0;
                };
                if (const auto actor = targetHandle.get()) {
                    if (const auto* name = actor->GetDisplayFullName()) {
                        snapshot.name = name;
                    }
                    if (snapshot.gtsReference && sample.native.actor.humanoidSkeleton == true && EligibleActor(sample.native)) {
                        snapshot.personalLimit = sample.native.scale.personalLimit;
                    }
                    if (activeBackend == ScaleBackend::native) {
                        snapshot.writesBlocked = !CanControl(sample);
                    }
                }
                snapshot.sex = sample.native.actor.sex;
                if (CanControl(sample)) {
                    snapshot.canGrow = NudgeDirections(control, gtsMotion, sample.native, sample.gts, deferredScale.Pending());
                }
                if (sample.gts) {
                    snapshot.actual = sample.gts->visual;
                    snapshot.backendTarget = sample.gts->target;
                    snapshot.requested = gtsMotion.Requested();
                    snapshot.personalLimit = sample.gts->personalLimit;
                    snapshot.effectiveLimit = gtsMotion.Limit(*sample.gts);
                } else if (activeBackend == ScaleBackend::native && sample.native.scale.actual) {
                    snapshot.actual = overallScale(sample.native.scale);
                    snapshot.requested = control.Requested();
                    snapshot.effectiveLimit = control.EffectiveMaximum(sample.native);
                }
                if (settings.playerComparison && !snapshot.targetIsPlayer && snapshot.actual) {
                    auto& player = *context.player;
                    const auto reference = backend.Inspect(player, player);
                    snapshot.playerSex = reference.actor.sex;
                    // Use the same scale source for both figures.
                    if (snapshot.gts) {
                        snapshot.playerComparisonScale = gtsBackend.VisualScale(player);
                    } else {
                        snapshot.playerComparisonScale = overallScale(reference.scale);
                    }
                    snapshot.playerComparison = snapshot.playerComparisonScale
                        && std::isfinite(*snapshot.playerComparisonScale) && *snapshot.playerComparisonScale > 0.0;
                }
                snapshot.estimatedHeightMeters = EstimateHeightMeters(sample.native.actor, snapshot.actual);
                snapshot.awaitingSettle = snapshot.requested.has_value() && deferredScale.Waiting(now, hold.Held());
            }
            CheckHandset(context.player);
            if (!armed || handsetEquipChanged.Pending()) return;
#if defined(SCALERPHONE_M5_PROBE)
            Screen::CaptureView(context.player, snapshot, now);
#endif
            if (content == Screen::Content::live && !loadingSave.load() && !resetRequested.load() &&
                !handsetEquipChanged.Pending() && context.player) {
                Screen::PresentDynamicScreen(*context.player, content, snapshot, now, control.Target(), lastFeedback, screenChanged);
            }
            lastPublishedPaused = snapshot.paused;
            phoneHud.Publish(std::move(snapshot), now);
        }

        void ShowFeedback(int action)
        {
            feedback = action;
            lastFeedback = Clock::now();
            nextHudUpdate = {};
        }

        bool Matches(int assigned, unsigned key)
        {
            return assigned != 0 && static_cast<unsigned>(assigned) == key;
        }

        class HandsetEquipSink final : public RE::BSTEventSink<RE::TESEquipEvent>
        {
            RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent* event,
                RE::BSTEventSource<RE::TESEquipEvent>*) override
            {
                if (!RuntimeReady() || !event) return RE::BSEventNotifyControl::kContinue;
                const auto generation = loadGeneration.load();
                auto* player = RE::PlayerCharacter::GetSingleton();
                if (!IsHandsetEquipEvent(event->baseObject, handsetForm, [&] { return player && event->actor.get() == player; })) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                std::optional<std::uint64_t> sequence;
                {
                    const std::scoped_lock lock(handsetGrantMutex);
                    if (!loadingSave.load() && GrantSessionMatches(generation)) {
                        sequence = equipGrantCheck.OnEquipEvent(handsetGrant, event->equipped, correctingHandsetSlot, Clock::now());
                    }
                }
                handsetEquipChanged.Mark(scaleInputs);
                Screen::InvalidateSession();
                const bool mainThread = MainThread();
                if (event->equipped && mainThread) {
                    const auto equipment = InspectHandset(player).equipment;
                    if (equipment.equipped != PhoneHand::none) handsetExclusivity.Observe(equipment);
                    const std::scoped_lock lock(handsetGrantMutex);
                    if (sequence && *sequence == equipGrantCheck.Sequence() && !loadingSave.load() && GrantSessionMatches(generation)) {
                        handsetGrant.ObserveEquipped(equipment);
                    }
                }
                WakePhone();
                if (mainThread && !toggleTimer && equipGrantCheck.Pending()) RefreshPhoneTimer();
                spdlog::info("Player handset equip event: equipped={}", event->equipped);
                return RE::BSEventNotifyControl::kContinue;
            }

        public:
            RE::FormID handsetForm{}; // Published before processing equip events.
        } handsetEquipSink;

        class TargetDeleteSink final : public RE::BSTEventSink<RE::TESFormDeleteEvent>
        {
            RE::BSEventNotifyControl ProcessEvent(const RE::TESFormDeleteEvent* event,
                RE::BSTEventSource<RE::TESFormDeleteEvent>*) override
            {
                const auto generation = loadGeneration.load();
                const auto revision = bindingRevision.load();
                if (!event || !event->formID || loadingSave.load() || event->formID != rememberedBinding.load().reference) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                SKSE::GetTaskInterface()->AddTask([reference = event->formID, generation, revision] {
                    if (!MainThread() || loadingSave.load() || generation != loadGeneration.load() || revision != bindingRevision.load()) return;
                    try {
                        if (resetRequested.exchange(false)) EndSession();
                        CheckTargetBinding(reference);
                        UpdateTargetDiagnostics(Clock::now());
                    } catch (const std::exception& error) {
                        spdlog::error("Target deletion task failed: {}", error.what());
                    }
                });
                return RE::BSEventNotifyControl::kContinue;
            }
        } targetDeleteSink;

        class ScaleMenuSink final : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
        {
            RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* event,
                RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
            {
                if (event && event->opening && (event->menuName == "Main Menu" || event->menuName == "Loading Menu")) {
                    Screen::InvalidateSession();
                }
                if (event && event->opening && event->menuName != RE::HUDMenu::MENU_NAME) {
                    scaleInputs.Revoke();
                    menuOpened.store(true);
                    if (event->menuName == "Main Menu" && !loadingSave.load()) {
                        {
                            const std::scoped_lock lock(handsetGrantMutex);
                            grantSessionActive = false;
                            equipGrantCheck.Clear();
                        }
                        rememberedBinding.store({});
                        backend.ReplaceOriginals({});
                        resetRequested.store(true);
                    }
                }
                if (event && event->menuName != RE::HUDMenu::MENU_NAME) WakePhone();
                return RE::BSEventNotifyControl::kContinue;
            }
        } scaleMenuSink;

        void CALLBACK PollPhone(HWND, UINT, UINT_PTR, DWORD)
        {
            if (!MainThread()) return;
            try {
                static bool first = true;
                if (std::exchange(first, false)) {
                    spdlog::info("Phone monitor running on thread {}", GetCurrentThreadId());
                }
                ApplyPendingSettings();
                const auto now = Clock::now();
                const auto context = armed || toggleVirtualKey ? CurrentContext() : Context{};
                if (toggleVirtualKey && toggleEdge.Poll(context.gameplay, GetAsyncKeyState(toggleVirtualKey) < 0, now)) {
                    spdlog::info("Toggle key {} reached the main-thread timer", settings.ToggleKey());
                    ToggleControls(context, true);
                }
                if (bindVirtualKey && bindEdge.Poll(BindContext(context), GetAsyncKeyState(bindVirtualKey) < 0, now)) {
                    RequestBinding(context, "the main-thread timer");
                }
                ProcessPowerRequest();
                UpdatePhone(Clock::now());
                if (resetVirtualKey) {
                    const auto resetContext = armed ? CurrentContext() : Context{};
                    if (resetEdge.Poll(CanUsePhoneControls(resetContext, now), GetAsyncKeyState(resetVirtualKey) < 0, now)) {
                        RequestReset(resetContext, "the main-thread timer");
                    }
                }
                DrainRemoteProbes();
                TickScaleInput(Clock::now());
                RefreshPhoneTimer();
            } catch (const std::exception& error) {
                EndSession();
                if (toggleTimer) KillTimer(nullptr, std::exchange(toggleTimer, 0));
                spdlog::error("Phone monitor failed: {}", error.what());
            }
        }

        bool MonitorHandset()
        {
            return handsetExclusivity.BothEquipped() || handsetExclusivity.LastEquippedHand() != PhoneHand::none;
        }

        void RefreshPhoneTimer()
        {
            // With no HWND, Win32 delivers the timer to the calling thread.
            if (!MainThread()) return;
            const bool menu = settingsMenuOpen.load();
            const bool ready = RuntimeReady();
            const auto context = ready ? CurrentContext() : Context{};
            // An open HUD needs the timer even with no equipped handset or optional key.
            const bool active = NeedsPhoneTimer(ready, loadingSave.load() || context.endSession,
                                               armed, menu, toggleVirtualKey != 0,
                                               MonitorHandset() || waitingForPlayerEquip.load() || equipGrantCheck.Pending());
            if (active && !toggleTimer) {
                toggleTimer = SetTimer(nullptr, 0, 15, PollPhone);
                if (toggleTimer) spdlog::debug("Phone polling timer started");
            } else if (!active && toggleTimer) {
                KillTimer(nullptr, std::exchange(toggleTimer, 0));
                spdlog::debug("Phone polling timer stopped");
            }
        }

        void WakePhone()
        {
            if (const auto* tasks = SKSE::GetTaskInterface()) {
                if (phoneWakeQueued.exchange(true)) return;
                tasks->AddTask([] {
                    phoneWakeQueued.store(false);
                    if (MainThread()) {
                        try {
                            ApplyPendingSettings();
                            UpdatePhone(Clock::now());
                            RefreshPhoneTimer();
                        } catch (const std::exception& error) {
                            EndSession();
                            spdlog::error("Phone wake failed: {}", error.what());
                        }
                    }
                });
            }
        }

        bool ConsumeKey(const RE::ButtonEvent& event, const Context& context)
        {
            const auto key = event.GetIDCode();
            if (Matches(settings.ToggleKey(), key)) {
                static bool firstPressed = true;
                if (event.IsPressed() && std::exchange(firstPressed, false)) {
                    spdlog::info("Engine toggle event received: key={} down={}", key, event.IsDown());
                }
                if (toggleEdge.Engine(context.gameplay, event.IsDown(), Clock::now())) {
                    spdlog::info("Toggle key {} reached engine input", key);
                    return ToggleControls(context, true);
                }
                return context.gameplay;
            }
            if (Matches(settings.bind, key)) {
                const bool allowed = BindContext(context);
                if (bindEdge.Engine(allowed, event.IsDown(), Clock::now())) {
                    RequestBinding(context, "engine input");
                }
                return allowed;
            }
            if (Matches(settings.reset, key) && CanUsePhoneControls(context, Clock::now())) {
                if (resetEdge.Engine(true, event.IsDown(), Clock::now())) {
                    return RequestReset(context, "engine input");
                }
                return true;
            }
            return false;
        }

        void ProbeFromPhone(PhoneHand hand, unsigned inputGeneration, std::uint64_t trace)
        {
            const auto thread = GetCurrentThreadId();
            const auto* main = RE::Main::GetSingleton();
            const auto expectedMain = main ? main->threadID : 0;
            const bool mainThread = main && thread == expectedMain;
            const auto currentGeneration = loadGeneration.load();
            const bool sameGeneration = inputGeneration == currentGeneration;
            if (!mainThread || !sameGeneration) {
                if (trace) spdlog::debug("Probe {} TASK executed=true probeHand={} thread={} expectedMain={} mainThread={} "
                    "generationMatch={} expected={} current={}", trace, static_cast<int>(hand), thread, expectedMain,
                    mainThread, sameGeneration, inputGeneration, currentGeneration);
                return;
            }
            const auto context = CurrentContext();
            const bool hudActive = RemoteProbeHudActive(context, Clock::now());
            if (trace) spdlog::debug("Probe {} TASK executed=true probeHand={} thread={} expectedMain={} mainThread=true "
                "generationMatch=true gameplay={} hudOpen={} hudActive={} result={}", trace, static_cast<int>(hand), thread,
                expectedMain, context.gameplay, armed, hudActive, hudActive ? "accepted" : "hud-inactive");
            if (!hudActive) return;

            auto* actor = FindRemoteTarget(*context.player, trace);
            if (trace && !actor) spdlog::debug("Probe {} BIND skipped: no-target", trace);
            const bool bound = actor && TryBind(actor, *context.player, "handset ray", trace);
            if (bound) {
                nextHudUpdate = {};
            }
            if (trace) spdlog::debug("Probe {} HUD refreshRequested={} boundTarget={:08X}", trace, bound, control.Target());
        }

        void DrainRemoteProbes()
        {
            if (!MainThread()) return;
            const auto batch = pendingProbes.Drain(loadGeneration.load());
            for (std::size_t i = 0; i < batch.size && batch.epoch == pendingProbes.Epoch(); ++i) {
                const auto& request = batch.entries[i];
                try {
                    ProbeFromPhone(request.hand, request.generation, request.trace);
                } catch (const std::exception& error) {
                    if (request.trace) spdlog::debug("Probe {} TASK failed: {}", request.trace, error.what());
                }
            }
        }

        void InputFrameReceived(InputDispatcher dispatch, void* instance, RE::InputEvent** events, std::int32_t raw)
        {
            const bool mainThread = MainThread();
            if (!mainThread) {
                static std::atomic_flag reported;
                if (!reported.test_and_set()) {
                    const auto* main = RE::Main::GetSingleton();
                    spdlog::debug("Input dispatch outside main thread: current={} expected={}; using cached handset state",
                        GetCurrentThreadId(), main ? main->threadID : 0);
                }
            } else {
                static bool first = true;
                if (std::exchange(first, false)) {
                    spdlog::info("Input dispatch reached the main thread {}", GetCurrentThreadId());
                }
            }
            bool forwarded = false;
            auto attackState = handsetAttackState.load();
            std::size_t probes = 0;
            std::vector<std::uint64_t> probeTraces;
            try {
                Context context;
                if (mainThread) {
                    ApplyPendingSettings();
                    ProcessPowerRequest();
                    if (!toggleTimer && (armed || equipGrantCheck.Pending() || handsetEquipChanged.Pending() || waitingForPlayerEquip.load()
                        || MonitorHandset() || resetRequested.load() || settingsMenuOpen.load())) {
                        UpdatePhone(Clock::now());
                        TickScaleInput(Clock::now());
                    }
                    if (RuntimeReady() || armed || toggleVirtualKey || MonitorHandset()) context = CurrentContext();
                    if (!toggleTimer && (armed || toggleVirtualKey || MonitorHandset()) && context.gameplay) RefreshPhoneTimer();
                    if (resetRequested.exchange(false) || context.endSession) {
                        EndSession();
                    }
                    attackState = SampleHandsetAttack(context);
                    if (armed && !context.gameplay) {
                        StopMotion();
                    }
                }
                if (loadingSave.load() || resetRequested.load() || attackState.generation != loadGeneration.load()) attackState = {};
                const bool gameplayForeground = !settingsMenuOpen.load() && GameWindowForeground();
                if (!gameplayForeground) attackState.hudActive = false;
                const auto permit = !handsetEquipChanged.Pending() && gameplayForeground
                    ? scaleInputs.Current(Clock::now()) : ScaleInputBridge::Permit{};
                const auto input = inputRouting.load();
                thread_local WheelPoll wheel;
                thread_local std::uint64_t wheelSession{};
                if (!permit.canNudge || wheelSession != permit.id) {
                    wheel.Cancel();
                    wheelSession = permit.id;
                }
                wheel.Begin(permit.canNudge ? raw : 0);
                const bool handsetDrawn = attackState.drawn
                    && (attackState.equipment.equipped != PhoneHand::none || attackState.equipment.bothEquipped);
                const auto probeHand = attackState.ProbeHand();
                DispatchInput(events, [&](RE::InputEvent& event) {
                    const auto* button = event.AsButtonEvent();
                    if (!button) return false;
                    const auto attack = RoutePhoneAttack(*button, attackState);
                    std::uint64_t trace = 0;
                    const bool unmappedPress = (handsetDrawn || attackState.hudActive) && attackState.gameplayMapping && attack.event.empty();
                    if ((attack.attack || !attack.mapped.empty() || unmappedPress) && button->IsDown()
                        && spdlog::get_level() <= spdlog::level::debug) {
                        static std::atomic_uint64_t nextTrace{1};
                        trace = nextTrace.fetch_add(1, std::memory_order_relaxed);
                        spdlog::debug("Probe {} INPUT device={} idCode={} QUserEvent='{}' ControlMap='{}' action='{}' "
                            "value={} IsDown={} IsPressed={} HeldDuration={}", trace, static_cast<int>(button->GetDevice()),
                            button->GetIDCode(), attack.event, attack.mapped, attack.action, button->Value(), button->IsDown(),
                            button->IsPressed(), button->HeldDuration());
                        spdlog::debug("Probe {} STATE equippedHand={} lastValidHand={} probeHand={} bothEquipped={} drawn={} "
                            "gameplayMapping={} hudActive={} mainThread={} thread={} generation={}", trace,
                            static_cast<int>(attackState.equipment.equipped), static_cast<int>(attackState.lastValidHand),
                            static_cast<int>(probeHand), attackState.equipment.bothEquipped, attackState.drawn, attackState.gameplayMapping,
                            attackState.hudActive, mainThread, GetCurrentThreadId(), attackState.generation);
                    }
                    if (attack.route.probe) {
                        ++probes;
                        if (trace) {
                            probeTraces.resize(probes);
                            probeTraces.back() = trace;
                        }
                    }
                    const bool shortcut = !attack.attack && (RouteScaleInput(*button, permit, input, wheel, raw != 0, scaleInputs)
                        || (mainThread && button->GetDevice() == RE::INPUT_DEVICE::kKeyboard && ConsumeKey(*button, context)));
                    const bool consume = attack.route.consume || shortcut;
                    if (trace && !attack.route.probe) spdlog::debug("Probe {} DISPATCH consume={} probe=false probeHand={} hudActive={} mode=none",
                        trace, consume, static_cast<int>(probeHand), attackState.hudActive);
                    return consume;
                }, [&](RE::InputEvent** filtered) {
                    forwarded = true;
                    dispatch(instance, filtered);
                });
                wheel.End();
                if (mainThread) DrainRemoteProbes();
                for (std::size_t i = 0; i < probes; ++i) {
                    const auto trace = i < probeTraces.size() ? probeTraces[i] : 0;
                    const auto inputGeneration = attackState.generation;
                    if (trace) spdlog::debug("Probe {} DISPATCH consume=true probe=true probeHand={} hudActive=true mode={}", trace,
                        static_cast<int>(probeHand), mainThread ? "inline" : "queued-main-timer");
                    if (mainThread) {
                        ProbeFromPhone(probeHand, inputGeneration, trace);
                    } else {
                        const auto result = pendingProbes.Submit({probeHand, inputGeneration, trace}, attackState.probeEpoch);
                        if (trace && result != RemoteProbeMailbox::SubmitResult::queued) {
                            spdlog::debug("Probe {} DISPATCH queued=false reason={}", trace,
                                result == RemoteProbeMailbox::SubmitResult::full ? "mailbox-full" : "mailbox-invalidated");
                        }
                    }
                }
                // Let the input use the visible HUD before the equipment lifecycle can close it.
                if (mainThread) CheckHandset(context.player);
            } catch (const std::exception& error) {
                scaleInputs.Revoke();
                if (mainThread) {
                    EndSession();
                }
                spdlog::error("ScalerPhone controls closed: {}", error.what());
            }
            if (!forwarded) {
                DispatchInput(events, [&](RE::InputEvent& event) {
                    const auto* button = event.AsButtonEvent();
                    return button && RoutePhoneAttack(*button, attackState).route.consume;
                }, [&](RE::InputEvent** filtered) { dispatch(instance, filtered); });
            }
        }

        void InitializeRuntime()
        {
#if defined(SCALERPHONE_AE_PROBE)
            const auto* profile = FindRuntimeProfile(REL::Module::get().version());
            if (!profile) {
                spdlog::error("ScalerPhone DataLoaded received for an unsupported runtime");
                return;
            }
            if (profile->probeOnly) {
                RunAeRuntimeProbe();
                return;
            }
#endif
            RegisterSettingsMenu(settings, hasPersistedSettings, *languageCatalog, WakePhone, OnFrameworkMenu, QueueTargetRequest);
            auto* data = RE::TESDataHandler::GetSingleton();
            const auto* weapon = data ? data->LookupForm<RE::TESObjectWEAP>(handsetLocalId, recordsFile) : nullptr;
            const auto* power = data ? data->LookupForm<RE::SpellItem>(powerLocalId, recordsFile) : nullptr;
            const auto* firstPersonModel = data ? data->LookupForm<RE::TESObjectSTAT>(firstPersonModelId, recordsFile) : nullptr;
            auto* events = RE::ScriptEventSourceHolder::GetSingleton();
            auto* ui = RE::UI::GetSingleton();
            const auto* weaponSlot = weapon ? weapon->GetEquipSlot() : nullptr;
            const auto* powerSlot = power ? power->GetEquipSlot() : nullptr;
            if (!weaponSlot || weaponSlot->GetFormID() != eitherHandSlot || weapon->GetAttackDamage() != 0
                || !firstPersonModel || weapon->firstPersonModelObject != firstPersonModel
                || !powerSlot || powerSlot->GetFormID() != voiceSlot || power->GetSpellType() != RE::MagicSystem::SpellType::kLesserPower
                || !events || !ui || !SKSE::GetTaskInterface()) {
                spdlog::error("ScalerPhone disabled: missing or incompatible ScalerPhone.esp records or power event service");
                return;
            }
            nativeVerified = backend.Initialize();
            gtsStatus = gtsBackend.Connect();
            PublishGtsStatus(gtsStatus);
            spdlog::info("GTS installation: availability={} dll-loaded={} esp-loaded={}",
                         static_cast<int>(gtsStatus.availability), gtsStatus.dllLoaded, gtsStatus.espLoaded);
            backendsProbed = true;
            SelectBackend();
            if (const auto framework = GetModuleHandleW(L"SKSEMenuFramework.dll")) {
                const auto* versionData = std::bit_cast<const SKSE::PluginVersionData*>(GetProcAddress(framework, "SKSEPlugin_Version"));
                if (versionData && versionData->dataVersion == 1 && REL::Version::unpack(versionData->pluginVersion)[0] == 3 && REL::Version::unpack(versionData->pluginVersion)[1] >= 14) {
                    frameworkBlockingWindow = std::bit_cast<decltype(frameworkBlockingWindow)>(GetProcAddress(framework, "IsAnyBlockingWindowOpened"));
                }
            }
            if (!InstallInputHooks(InputFrameReceived)) {
                activeBackend = ScaleBackend::blocked;
                backendStatus = BackendStatus::inputRejected;
                TargetDiagnostics diagnostic;
                diagnostic.language = settings.language;
                diagnostic.backend = backendStatus;
                diagnostic.gtsStatus = gtsStatus;
                PublishTargetDiagnostics(std::move(diagnostic));
                spdlog::error("ScalerPhone disabled: input call-site signature mismatch or unsupported hook chain");
                return;
            }
            try {
                if (InstallRenderFrameHook(Screen::OnRenderFrame)) {
                    Screen::EnableDynamicScreen(settings.dynamicScreen, static_cast<unsigned>(settings.dynamicScreenMaxHz));
                }
            } catch (const std::exception& error) {
                spdlog::warn("ScalerPhone render hook unavailable; using static screen: {}", error.what());
            }
            const auto promptAvailable = InstallHudObserver(ObserveHud);
            phoneHud.Initialize();
            handset = weapon;
            handsetEquipSink.handsetForm = weapon->GetFormID();
            phonePower = power;
            events->AddEventSink(&handsetEquipSink);
            events->AddEventSink(&targetDeleteSink);
            ui->AddEventSink(&scaleMenuSink);
            runtimeState.store(GrantRuntimeState::ready);
            spdlog::info("Size Scaler power registered power={:08X} handset={:08X}", power->GetFormID(), handset->GetFormID());
            RefreshPhoneTimer();
            if (settings.ToggleKey()) {
                spdlog::info("Toggle input routes: engine events, Windows timer={}", toggleTimer != 0 && toggleVirtualKey != 0);
            }
            if (settings.bind) {
                spdlog::info("Bind input routes: engine events, Windows timer={}", toggleTimer != 0 && bindVirtualKey != 0);
            }
            spdlog::info("ScalerPhone initialized backend-status={} HUD-prompt={} framework-menu-gate={} hand-monitor={}",
                         static_cast<int>(backendStatus), promptAvailable,
                         frameworkBlockingWindow != nullptr, toggleTimer ? "timer and engine input" : "engine input");
            if (!promptAvailable) {
                spdlog::warn("Original HUD binding disabled; the bind key can resolve console or phone holder");
            }
        }

        void FinishRuntimeInitialization()
        {
            if (runtimeState.load() != GrantRuntimeState::awaitingDataLoaded) return;
            try {
                InitializeRuntime();
            } catch (const std::exception& error) {
                spdlog::error("ScalerPhone initialization failed: {}", error.what());
            }
            if (!RuntimeReady()) {
                runtimeState.store(GrantRuntimeState::terminated);
                grantRetryTimer.Cancel(CancelGrantTimer);
            }
        }

        void OnMessage(SKSE::MessagingInterface::Message* message)
        {
            switch (message->type) {
            case SKSE::MessagingInterface::kDataLoaded:
                spdlog::info("SKSE DataLoaded received; initializing GTS and the input chain");
                if (MainThread()) {
                    FinishRuntimeInitialization();
                } else if (const auto* tasks = SKSE::GetTaskInterface()) {
                    tasks->AddTask(FinishRuntimeInitialization);
                } else {
                    runtimeState.store(GrantRuntimeState::terminated);
                }
                break;
            case SKSE::MessagingInterface::kPreLoadGame:
                loadingSave.store(true);
                Screen::InvalidateSession();
                StartGrantSession(std::nullopt);
                ++targetMenuEpoch;
                rememberedBinding.store({});
                TakeLoadedState();
                backend.ReplaceOriginals({});
                resetRequested.store(true);
                scaleInputs.Revoke();
                break;
            case SKSE::MessagingInterface::kPostLoadGame: {
                ++targetMenuEpoch;
                auto state = TakeLoadedState();
                rememberedBinding.store(message->data ? state.target : BindingRecord{});
                backend.ReplaceOriginals(message->data ? std::move(state.originals) : OriginalTable{});
                resetRequested.store(true);
                const auto generation = StartGrantSession(message->data ? std::optional{state.grant} : std::nullopt, true);
                loadingSave.store(false);
                waitingForPlayerEquip.store(message->data != nullptr);
                if (message->data) {
                    if (MainThread()) ProcessHandsetGrant(generation);
                    else QueueHandsetGrant(generation);
                }
                WakePhone();
                break;
            }
            case SKSE::MessagingInterface::kNewGame:
                Screen::InvalidateSession();
                StartGrantSession(GrantState{});
                ++targetMenuEpoch;
                rememberedBinding.store({});
                TakeLoadedState();
                backend.ReplaceOriginals({});
                resetRequested.store(true);
                scaleInputs.Revoke();
                loadingSave.store(false);
                waitingForPlayerEquip.store(true);
                WakePhone();
                break;
            }
        }

    }

    using namespace RuntimeDetail;

    void PrepareRuntime(const RuntimeProfile& profile, std::uint32_t loadedSKSE)
    {
        const auto actualSKSE = REL::Version::unpack(loadedSKSE);
        InitializeLog();
        if (profile.probeOnly) {
            spdlog::info("ScalerPhone {}, runtime {}, SKSE {} (read-only probe)",
                         version.string("."), profile.game.string("."), actualSKSE.string("."));
            return;
        }
#if defined(SCALERPHONE_M5_PROBE)
        spdlog::info("ScalerPhone read-only screen probe enabled");
#endif
        const auto* edition = profile.game[1] >= 6 ? "AE" : "SE";
#if defined(SCALERPHONE_RELEASE_LABEL)
        constexpr auto releaseLabel = SCALERPHONE_RELEASE_LABEL;
#else
        const auto releaseLabel = version.string(".");
#endif
        spdlog::info("ScalerPhone {}, {} {}.{}.{}, SKSE {}.{}.{}", releaseLabel, edition,
                     profile.game[0], profile.game[1], profile.game[2],
                     actualSKSE[0], actualSKSE[1], actualSKSE[2]);
        ReadSettings();
    }

    bool RegisterRuntime([[maybe_unused]] const RuntimeProfile& profile)
    {
        const auto* messaging = SKSE::GetMessagingInterface();
#if defined(SCALERPHONE_AE_PROBE)
        if (profile.probeOnly) {
            if (REL::Module::get().version() != profile.game) {
                spdlog::error("ScalerPhone AE probe runtime does not match the loaded module");
                return false;
            }
            // Stay on the original DataLoaded thread and avoid the gameplay message and save handlers.
            if (!messaging || !messaging->RegisterListener([](SKSE::MessagingInterface::Message* message) {
                    if (message && message->type == SKSE::MessagingInterface::kDataLoaded) {
                        InitializeRuntime();
                    }
                })) {
                spdlog::error("ScalerPhone could not register its AE probe listener");
                return false;
            }
            return true;
        }
#endif
        const auto* papyrus = SKSE::GetPapyrusInterface();
        const bool powerBinding = papyrus && papyrus->Register(RegisterPowerBinding);
        if (!powerBinding) {
            spdlog::warn("ScalerPhone power script registration failed; the configured debug key remains available");
        } else {
            spdlog::info("ScalerPhone power script registration accepted");
        }
        if (!messaging || !messaging->RegisterListener(OnMessage)) {
            spdlog::error("ScalerPhone could not register its SKSE message listener");
            return false;
        }
        canSaveGrant.store(RegisterPersistence(
            [] { return SaveState{rememberedBinding.load(), backend.SavedOriginals(), SnapshotHandsetGrant()}; },
            [] {
                pendingProbes.Clear();
                rememberedBinding.store({});
                backend.ReplaceOriginals({});
            }));
        return true;
    }
}
