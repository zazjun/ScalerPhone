#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>

#include <Windows.h>
#include <bcrypt.h>
#include <dinput.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstring>
#include <fstream>
#include <format>

#include "GTSScaleV1.h"
#include "InputGate.h"
#include "PrismaViewV1.h"

namespace ScalerPhone
{
    namespace
    {
        constexpr REL::Version runtime{ 1, 5, 97, 0 };
        constexpr REL::Version skseVersion{ 2, 0, 20, 0 };
        constexpr REL::Version probeVersion{ 0, 0, 1, 0 };
        constexpr auto hudPath = "ScalerPhone/m0.html";
        constexpr auto gtsDigest = "97059BC8C73988D44AD9B998EEF2A7530319949A96629092D0A735EC6FF34C34";
        static_assert(RE::BSWin32MouseDevice::Key::kWheelUp == 8);
        static_assert(RE::BSWin32MouseDevice::Key::kWheelDown == 9);

        PrismaViewV1* prisma{};
        GTSPluginAPI::GTSPluginAPIV1* gts{};
        PrismaHandle view{};
        std::atomic<PrismaHandle> readyView{};
        unsigned previewSerial{};
        std::atomic_uint acknowledgedSerial{};
        std::atomic_bool frameworkMenuOpen{};
        std::atomic_bool wheelExperiment{ false };
        unsigned wheelEvents{};
        bool previewRequested{};

        using RenderCallback = void (__stdcall*)();
        using MenuEventCallback = void (__stdcall*)(int);
        using FrameworkInputCallback = bool (__stdcall*)(RE::InputEvent*);
        void (*menuText)(const char*, const char*){};
        bool (*menuCheckbox)(const char*, bool*){};
        bool (*blockingWindowOpen)(){};
        bool frameworkFilterRegistered{};

        template <typename Function>
        Function FindExport(HMODULE module, const char* name)
        {
            return std::bit_cast<Function>(GetProcAddress(module, name));
        }

        HMODULE MatchPlugin(const wchar_t* name, REL::Version expected)
        {
            const auto module = GetModuleHandleW(name);
            if (!module) {
                return nullptr;
            }
            const auto symbol = GetProcAddress(module, "SKSEPlugin_Version");
            if (!symbol) {
                return nullptr;
            }
            const auto* version = std::bit_cast<const SKSE::PluginVersionData*>(symbol);
            return version->dataVersion == 1 && version->pluginVersion == expected.pack() ? module : nullptr;
        }

        bool HasKnownGTSBinary(HMODULE module)
        {
            wchar_t path[4096]{};
            const auto length = GetModuleFileNameW(module, path, static_cast<DWORD>(std::size(path)));
            if (!length || length >= std::size(path)) {
                return false;
            }
            std::ifstream file(std::filesystem::path(path), std::ios::binary | std::ios::ate);
            const auto size = file.tellg();
            if (size <= 0 || size > 32 * 1024 * 1024) {
                return false;
            }
            std::vector<unsigned char> bytes(static_cast<std::size_t>(size));
            file.seekg(0);
            if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
                return false;
            }
            BCRYPT_ALG_HANDLE sha{};
            if (BCryptOpenAlgorithmProvider(&sha, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) {
                return false;
            }
            BCRYPT_HASH_HANDLE hasher{};
            std::array<unsigned char, 32> hash{};
            const bool matched = BCryptCreateHash(sha, &hasher, nullptr, 0, nullptr, 0, 0) == 0
                && BCryptHashData(hasher, bytes.data(), static_cast<ULONG>(bytes.size()), 0) == 0
                && BCryptFinishHash(hasher, hash.data(), static_cast<ULONG>(hash.size()), 0) == 0;
            if (hasher) {
                BCryptDestroyHash(hasher);
            }
            BCryptCloseAlgorithmProvider(sha, 0);
            if (!matched) {
                return false;
            }
            std::string digest;
            for (const auto byte : hash) {
                std::format_to(std::back_inserter(digest), "{:02X}", byte);
            }
            return digest == gtsDigest;
        }

        void RegisterGTSReader()
        {
            const auto module = MatchPlugin(L"GtsPlugin.dll", { 3, 5, 2, 5 });
            if (module && HasKnownGTSBinary(module)) {
                const auto request = FindExport<void* (*)(GTSPluginAPI::InterfaceVersion)>(module, "RequestPluginAPI");
                if (request) {
                    gts = static_cast<GTSPluginAPI::GTSPluginAPIV1*>(request(GTSPluginAPI::InterfaceVersion::V1));
                }
            }
            spdlog::info("GTS V1 read-only probe available={}", gts != nullptr);
        }

        std::string ReadGTS(RE::Actor* actor, GTSPluginAPI::APIResult (GTSPluginAPI::GTSPluginAPIV1::*getter)(RE::Actor*, float&) noexcept)
        {
            float value{};
            if (!gts || !actor || !actor->Is3DLoaded()
                || (gts->*getter)(actor, value) != GTSPluginAPI::APIResult::kOk
                || !std::isfinite(value) || value <= 0) {
                return "unknown";
            }
            return std::format("{:.5f}", value);
        }

        bool HasPreview()
        {
            return previewRequested && acknowledgedSerial.load() == previewSerial && prisma && readyView.load() == view
                && prisma->IsValid(view) && !prisma->IsHidden(view) && !prisma->HasAnyActiveFocus();
        }

        bool IsGameplay()
        {
            auto* ui = RE::UI::GetSingleton();
            auto* player = RE::PlayerCharacter::GetSingleton();
            return ui && player && player->Is3DLoaded() && ui->IsShowingMenus()
                && !ui->GameIsPaused() && !ui->IsItemMenuOpen() && !ui->IsModalMenuOpen()
                && !ui->IsMenuOpen(RE::Console::MENU_NAME) && !ui->IsMenuOpen("Loading Menu")
                && !ui->IsMenuOpen("Main Menu") && !ui->IsMenuOpen(RE::DialogueMenu::MENU_NAME);
        }

        void ObserveActor(std::string_view source, RE::TESObjectREFR* ref)
        {
            auto* actor = ref ? ref->As<RE::Actor>() : nullptr;
            if (!actor || !actor->Is3DLoaded()) {
                spdlog::info("{} ref={:08X} actor={} loaded=false", source, ref ? ref->GetFormID() : 0, actor != nullptr);
                return;
            }
            const auto* base = actor->GetActorBase();
            const auto* race = actor->GetRace();
            const auto sex = base ? static_cast<int>(base->GetSex()) : -1;
            const auto* third = actor->Get3D(false);
            const auto* first = actor->Get3D(true);
            spdlog::info("{} ref={:08X} base={:08X} race={:08X} sex={} NAM6={} raceHeight={} "
                         "refScaleRaw={} GetScale={} GetBaseHeight={} thirdLocal={} thirdWorld={} firstLocal={}",
                         source, actor->GetFormID(), base ? base->GetFormID() : 0, race ? race->GetFormID() : 0, sex,
                         base ? base->height : -1.0F, race && sex >= 0 && sex <= 1 ? race->data.height[sex] : -1.0F,
                         actor->GetReferenceRuntimeData().refScale, actor->GetScale(), actor->GetBaseHeight(),
                         third ? third->local.scale : -1.0F, third ? third->world.scale : -1.0F,
                         first ? first->local.scale : -1.0F);
            if (gts) {
                using API = GTSPluginAPI::GTSPluginAPIV1;
                spdlog::info("{} GTS ref={:08X} natural={} visual={} target={} max={}", source, actor->GetFormID(),
                             ReadGTS(actor, &API::GetNaturalScale), ReadGTS(actor, &API::GetVisualScale),
                             ReadGTS(actor, &API::GetTargetScale), ReadGTS(actor, &API::GetMaxScale));
            }
        }

        void ObserveConsole(std::string_view source)
        {
            const auto selected = RE::Console::GetSelectedRef();
            ObserveActor(source, selected.get());
        }

        void SendPreview()
        {
            if (!previewRequested || !prisma || !view || readyView.load() != view || !prisma->IsValid(view)) {
                return;
            }
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* camera = RE::PlayerCamera::GetSingleton();
            const auto* base = player ? player->GetActorBase() : nullptr;
            const auto color = base && static_cast<int>(base->GetSex()) == 0 ? "blue" : "pink";
            const auto maxScale = gts ? ReadGTS(player, &GTSPluginAPI::GTSPluginAPIV1::GetMaxScale) : "";
            const auto payload = std::format("{}|{:.2f}|{}|{}|{}|{}", color, player ? player->GetScale() : 0.0F,
                                             wheelEvents, camera && camera->IsInFirstPerson() ? "1P" : "3P", previewSerial, maxScale);
            prisma->InteropCall(view, "scalerPhoneObserve", payload.c_str());
        }

        void ClosePreview()
        {
            previewRequested = false;
            acknowledgedSerial.store(0);
            if (prisma && view && prisma->IsValid(view)) {
                prisma->Hide(view);
            }
        }

        void TogglePreview()
        {
            if (previewRequested) {
                ClosePreview();
                spdlog::info("F10 preview closed");
                return;
            }
            if (!IsGameplay() || frameworkMenuOpen.load() || (blockingWindowOpen && blockingWindowOpen())) {
                return;
            }
            if (!prisma || !view || readyView.load() != view || !prisma->IsValid(view)) {
                spdlog::warn("F10 preview unavailable: Prisma view not DOM-ready");
                return;
            }
            ++previewSerial;
            acknowledgedSerial.store(0);
            previewRequested = true;
            prisma->Show(view);
            SendPreview();
            spdlog::info("F10 preview requested, serial={}", previewSerial);
        }

        void OnDomReady(PrismaHandle handle)
        {
            if (!prisma || handle != view) {
                return;
            }
            prisma->RegisterJSListener(handle, "scalerPhoneAck", [](const char* value) {
                if (!value) {
                    return;
                }
                const auto* end = value + std::strlen(value);
                unsigned serial{};
                const auto result = std::from_chars(value, end, serial);
                if (result.ec == std::errc() && result.ptr == end) {
                    acknowledgedSerial.store(serial);
                }
            });
            readyView.store(handle);
            spdlog::info("Prisma DOM ready, handle={}", handle);
        }

        void RegisterPrisma()
        {
            const auto module = MatchPlugin(L"PrismaUI.dll", { 1, 4, 1, 0 });
            if (!module || !std::filesystem::is_regular_file("Data/PrismaUI/views/ScalerPhone/m0.html")) {
                spdlog::info("Prisma HUD skipped: expected Prisma 1.4.1 and the M0 view asset");
                return;
            }
            if (auto request = FindExport<void* (*)(std::uint8_t)>(module, "RequestPluginAPI")) {
                prisma = static_cast<PrismaViewV1*>(request(0));  // V1
            }
            if (prisma) {
                view = prisma->CreateView(hudPath, OnDomReady);
                if (view) {
                    ClosePreview();
                }
            }
            spdlog::info("Prisma view requested, handle={}", view);
        }

        void __stdcall RenderMenu()
        {
            menuText("M0 接口验证 · 尺寸只读", nullptr);
            menuText("F8 采样   F10 切换 HUD 测试", nullptr);
            bool enabled = wheelExperiment.load();
            if (frameworkFilterRegistered && menuCheckbox("试验性滚轮拦截", &enabled)) {
                wheelExperiment.store(enabled);
            }
        }

        void __stdcall FrameworkMenuEvent(int type)
        {
            if (type == 1 || type == 2) {
                frameworkMenuOpen.store(type == 1);
            }
        }

        bool __stdcall FilterInput(RE::InputEvent* event)
        {
            if (!wheelExperiment.load() || !previewRequested || !event || event->GetDevice() != RE::INPUT_DEVICE::kMouse) {
                return false;
            }
            const auto* button = event->AsButtonEvent();
            if (!button || !IsWheel(button->GetIDCode())) {
                return false;
            }
            const auto* main = RE::Main::GetSingleton();
            const bool foreground = main && GetForegroundWindow() == reinterpret_cast<HWND>(main->wnd);
            const bool config = frameworkMenuOpen.load() || (blockingWindowOpen && blockingWindowOpen());
            if (!ConsumeWheel(true, button->GetIDCode(), HasPreview(), IsGameplay(), config, foreground)) {
                return false;
            }
            if (button->Value() > 0) {
                ++wheelEvents;
                spdlog::info("framework consumed wheel id={:02X} value={} total={}", button->GetIDCode(), button->Value(), wheelEvents);
            }
            return true;
        }

        void RegisterMenu()
        {
            const auto module = MatchPlugin(L"SKSEMenuFramework.dll", { 3, 14, 0, 0 });
            if (!module) {
                spdlog::info("Menu probe skipped: expected SKSE Menu Framework 3.14.0");
                return;
            }
            const auto addSection = FindExport<void (*)(const char*, RenderCallback)>(module, "AddSectionItem");
            const auto addMenuEvent = FindExport<std::int64_t (*)(MenuEventCallback, float)>(module, "RegisterEventPriority");
            const auto addInput = FindExport<std::int64_t (*)(FrameworkInputCallback)>(module, "RegisterInpoutEvent");
            blockingWindowOpen = FindExport<bool (*)()>(module, "IsAnyBlockingWindowOpened");
            menuText = FindExport<decltype(menuText)>(module, "igTextUnformatted");
            menuCheckbox = FindExport<decltype(menuCheckbox)>(module, "igCheckbox");
            if (!addSection || !menuText || !menuCheckbox) {
                spdlog::warn("Menu probe skipped: missing render exports");
                return;
            }
            if (addMenuEvent && addInput && blockingWindowOpen && addMenuEvent(FrameworkMenuEvent, 0.0F) >= 0) {
                frameworkFilterRegistered = addInput(FilterInput) >= 0;
            }
            addSection("Size Scaler – Smartphone/M0 诊断", RenderMenu);
            spdlog::info("Menu probe registered; filter available={}", frameworkFilterRegistered);
        }

        class Observer final :
            public RE::BSTEventSink<RE::InputEvent*>,
            public RE::BSTEventSink<RE::MenuOpenCloseEvent>
        {
        public:
            RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* events, RE::BSTEventSource<RE::InputEvent*>*) override
            {
                for (const auto* event = events ? *events : nullptr; event; event = event->next) {
                    const auto* button = event->AsButtonEvent();
                    if (!button || !button->IsDown()) {
                        continue;
                    }
                    const auto key = button->GetIDCode();
                    if (button->GetDevice() == RE::INPUT_DEVICE::kKeyboard) {
                        if (key == DIK_F8) {
                            ObserveConsole("F8 console");
                            if (const auto* pick = RE::CrosshairPickData::GetSingleton()) {
                                ObserveActor("F8 pick.target", pick->target.get().get());
                                ObserveActor("F8 pick.targetActor", pick->targetActor.get().get());
                            }
                            if (auto* player = RE::PlayerCharacter::GetSingleton()) {
                                ObserveActor("F8 player", player);
                                const auto* left = player->GetEquippedObject(true);
                                const auto* right = player->GetEquippedObject(false);
                                spdlog::info("F8 equip left={:08X} right={:08X} drawn={}", left ? left->GetFormID() : 0,
                                             right ? right->GetFormID() : 0, player->AsActorState()->IsWeaponDrawn());
                            }
                            SendPreview();
                        } else if (key == DIK_F10) {
                            TogglePreview();
                        } else if (key == DIK_UP || key == DIK_DOWN || key == DIK_LEFT || key == DIK_RIGHT) {
                            spdlog::info("observer keyboard id={:02X}", key);
                        }
                    } else if (button->GetDevice() == RE::INPUT_DEVICE::kMouse && IsWheel(key)) {
                        spdlog::info("observer wheel id={:02X} value={}", key, button->Value());
                    }
                }
                return RE::BSEventNotifyControl::kContinue;
            }

            RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
            {
                if (event && event->menuName == RE::Console::MENU_NAME) {
                    ObserveConsole(event->opening ? "console open event" : "console close event");
                } else if (event && event->opening && (event->menuName == "Loading Menu" || event->menuName == "Main Menu")) {
                    ClosePreview();
                }
                return RE::BSEventNotifyControl::kContinue;
            }
        };

        void OnMessage(SKSE::MessagingInterface::Message* message)
        {
            if (message->type == SKSE::MessagingInterface::kDataLoaded) {
                static Observer observer;
                if (auto* input = RE::BSInputDeviceManager::GetSingleton()) {
                    input->AddEventSink(&observer);
                }
                if (auto* ui = RE::UI::GetSingleton()) {
                    ui->AddEventSink<RE::MenuOpenCloseEvent>(&observer);
                }
                RegisterMenu();
                RegisterPrisma();
                RegisterGTSReader();
                spdlog::info("DataLoaded; F8 observes, F10 toggles the test-only preview");
            } else if (message->type == SKSE::MessagingInterface::kPreLoadGame
                       || message->type == SKSE::MessagingInterface::kNewGame) {
                ClosePreview();
            }
        }
    }
}

extern "C" __declspec(dllexport) constinit const auto SKSEPlugin_Version = []() {
    SKSE::PluginVersionData version;
    version.PluginName("ScalerPhone");
    version.PluginVersion(ScalerPhone::probeVersion);
    version.CompatibleVersions({ ScalerPhone::runtime });
    return version;
}();

extern "C" __declspec(dllexport) bool SKSEPlugin_Query(const SKSE::QueryInterface* skse, SKSE::PluginInfo* info)
{
    if (!skse || !info) {
        return false;
    }
    info->infoVersion = SKSE::PluginInfo::kVersion;
    info->name = "ScalerPhone";
    info->version = ScalerPhone::probeVersion.pack();
    return !skse->IsEditor() && skse->RuntimeVersion() == ScalerPhone::runtime
        && skse->SKSEVersion() == ScalerPhone::skseVersion.pack();
}

extern "C" __declspec(dllexport) bool SKSEPlugin_Load(const SKSE::LoadInterface* skse)
{
    SKSE::PluginInfo info{};
    if (!SKSEPlugin_Query(skse, &info)) {
        return false;
    }
    wchar_t logDir[4096]{};
    const auto size = GetEnvironmentVariableW(L"SCALERPHONE_M0_LOG_DIR", logDir, static_cast<DWORD>(std::size(logDir)));
    if (!size || size >= std::size(logDir)) {
        return false;
    }
    try {
        const std::filesystem::path output(logDir);
        if (!output.is_absolute() || !std::filesystem::is_directory(output)
            || !std::filesystem::is_regular_file("Data/SKSE/Plugins/version-1-5-97-0.bin")) {
            return false;
        }
        auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>((output / "ScalerPhone.log").string(), true);
        spdlog::set_default_logger(std::make_shared<spdlog::logger>("ScalerPhone", std::move(sink)));
        spdlog::flush_on(spdlog::level::info);
        spdlog::info("ScalerPhone M0 probe; runtime 1.5.97, SKSE 2.0.20");
        SKSE::Init(skse);
        auto* messaging = SKSE::GetMessagingInterface();
        return messaging && messaging->RegisterListener(ScalerPhone::OnMessage);
    } catch (const std::exception& error) {
        OutputDebugStringA(error.what());
        return false;
    }
}
