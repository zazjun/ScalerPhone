#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <Windows.h>

#include "SettingsMenu.h"
#include "Localization.h"
#include "SettingsDraft.h"
#include "ShortcutKeys.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <format>
#include <iterator>
#include <mutex>
#include <string_view>
#include <type_traits>

namespace ScalerPhone
{
    namespace
    {
        const LanguageCatalog* catalog{};
        std::array<std::string, 2> sidebarLabels;
        SettingsDraftStore draftStore;
        SettingsIssue editIssue;
        std::uint64_t settingsFrame{};
        bool nativeLocked{true};

        const Settings& Draft() { return draftStore.Draft(); }
        using SaveClock = std::chrono::steady_clock;
        SaveClock::time_point savedUntil{};
        bool saveFailed{};
        std::mutex settingsMutex;
        WakeSettings wakeSettings;
        SubmitTargetRequest submitTargetRequest;
        std::mutex diagnosticsMutex;
        TargetDiagnostics diagnostics;
        std::optional<TargetRequest> confirmation;
        std::uint64_t resultEpoch{};
        TargetActionResult actionResult{TargetActionResult::ready};
        using Render = void (__stdcall*)();
        void (*text)(const char*, const char*);
        void (*separatorText)(const char*);
        void (*separator)();
        void (*spacing)();
        void (*sameLine)(float, float);
        void (*textWrapped)(const char*, ...);
        void (*textDisabled)(const char*, ...);
        struct MenuColor { float r, g, b, a; };
        void (*textColored)(MenuColor, const char*, ...);
        bool (*isItemHovered)(int);
        bool (*beginTooltip)();
        bool (*beginItemTooltip)();
        void (*endTooltip)();
        void (*pushTextWrapPos)(float);
        void (*popTextWrapPos)();
        float (*fontSize)();
        void (*beginDisabled)(bool);
        void (*endDisabled)();
        bool (*beginTabBar)(const char*, int);
        void (*endTabBar)();
        bool (*beginTabItem)(const char*, bool*, int);
        void (*endTabItem)();
        bool (*collapsingHeader)(const char*, int);
        bool (*check)(const char*, bool*);
        bool (*number)(const char*, double*, double, double, const char*, int);
        bool (*integer)(const char*, int*, int, int, int);
        bool (*sliderInt)(const char*, int*, int, int, const char*, int);
        bool (*button)(const char*);
        struct MenuSize { float x{}, y{}; };
        bool (*beginCombo)(const char*, const char*, int);
        void (*endCombo)();
        bool (*selectable)(const char*, bool, int, MenuSize);
        void (*cursorPosition)(MenuSize*);
        void* (*windowDrawList)();
        void (*drawLine)(void*, MenuSize, MenuSize, std::uint32_t, float);
        std::uint32_t (*styleColor)(int, float);
        float (*frameHeight)();
        float (*lineHeight)();
        bool (*itemVisible)();
        bool (*isItemActive)();
        bool (*isItemDeactivatedAfterEdit)();

        struct MenuLanguage
        {
            const Language& language;

            const char* operator()(TextKey key) const { return language.Text(key).c_str(); }
            std::string Widget(TextKey key, const char* id) const { return language.Text(key) + "###" + id; }
        };

        struct EndScope
        {
            void (*end)();
            ~EndScope() { if (end) end(); }
        };

        void Heading(const char* label)
        {
            if (spacing) spacing();
            if (separatorText) {
                separatorText(label);
            } else {
                if (separator) separator();
                text(label, nullptr);
            }
        }

        void Paragraph(const char* value)
        {
            if (textWrapped) textWrapped("%s", value);
            else text(value, nullptr);
        }

        void MutedText(const char* value)
        {
            if (textDisabled) textDisabled("%s", value);
            else text(value, nullptr);
        }

        void ColoredText(MenuColor color, const char* value)
        {
            if (textColored) textColored(color, "%s", value);
            else text(value, nullptr);
        }

        void Help(MenuLanguage lang, const char* description)
        {
            if (!sameLine) return;
            sameLine(0.0F, -1.0F);
            MutedText(lang(TextKey::common_help));
            if (!isItemHovered || !isItemHovered(0) || !endTooltip) return;
            if (beginTooltip ? !beginTooltip() : (!beginItemTooltip || !beginItemTooltip())) return;
            const EndScope tooltip{endTooltip};
            if (pushTextWrapPos && popTextWrapPos && fontSize) {
                pushTextWrapPos(fontSize() * 32.0F);
                const EndScope wrap{popTextWrapPos};
                Paragraph(description);
            } else {
                Paragraph(description);
            }
        }

        bool DrawArrows()
        {
            return cursorPosition && windowDrawList && drawLine && styleColor && frameHeight && lineHeight && itemVisible;
        }

        std::string KeyName(unsigned key, MenuLanguage lang)
        {
            switch (key) {
            case 40: return lang(TextKey::menu_hotkey_quote);
            case 57: return lang(TextKey::menu_hotkey_space);
            case 199: return lang(TextKey::menu_hotkey_home);
            case 200: return lang(TextKey::menu_hotkey_up);
            case 201: return lang(TextKey::menu_hotkey_page_up);
            case 203: return lang(TextKey::menu_hotkey_left);
            case 205: return lang(TextKey::menu_hotkey_right);
            case 207: return lang(TextKey::menu_hotkey_end);
            case 208: return lang(TextKey::menu_hotkey_down);
            case 209: return lang(TextKey::menu_hotkey_page_down);
            case 210: return lang(TextKey::menu_hotkey_insert);
            case 211: return lang(TextKey::menu_hotkey_delete);
            default: break;
            }
            if (const auto digit = ShortcutNumpadDigit(key); digit >= 0) {
                return lang.language.Format(TextKey::menu_hotkey_numpad, {std::to_string(digit)});
            }
            const unsigned function = key >= 59 && key <= 68 ? key - 58 : key == 87 ? 11 : key == 88 ? 12 : 0;
            if (function) return lang.language.Format(TextKey::menu_hotkey_function, {std::to_string(function)});
            if (!key || key >= 255) return {};
            wchar_t name[64]{};
            const LONG scan = static_cast<LONG>(((key & 0x7F) << 16) | ((key & 0x80) << 17));
            const int length = GetKeyNameTextW(scan, name, static_cast<int>(std::size(name)));
            char utf8[192]{};
            const int bytes = length > 0 ? WideCharToMultiByte(CP_UTF8, 0, name, length, utf8, sizeof(utf8), nullptr, nullptr) : 0;
            return std::string(utf8, static_cast<std::size_t>(bytes));
        }

        struct KeyLabel
        {
            std::string name;
            ArrowDirection arrow{};
            MenuSize position{};
            void* list{};
            float height{};
            float fontHeight{};

            KeyLabel(unsigned key, MenuLanguage lang, bool frame = false) : name(KeyName(key, lang)), arrow(ShortcutArrow(key))
            {
                if (!(arrow.x || arrow.y) || !DrawArrows()) return;
                cursorPosition(&position);
                list = windowDrawList();
                fontHeight = lineHeight();
                height = frame ? frameHeight() : fontHeight;
                const float padding = frame ? (height - fontHeight) * 0.5F : 0.0F;
                position.x += padding + fontHeight * 0.34F;
                position.y += height * 0.5F;
                name.insert(0, "     ");
            }

            void Draw() const
            {
                if (!list) return;
                const float x = static_cast<float>(arrow.x);
                const float y = static_cast<float>(arrow.y);
                const float length = fontHeight * 0.29F;
                const MenuSize tip{position.x + x * length, position.y + y * length};
                const MenuSize tail{position.x - x * length, position.y - y * length};
                const MenuSize head{tip.x - x * length * 0.8F, tip.y - y * length * 0.8F};
                const auto color = styleColor(0, 1.0F); // ImGuiCol_Text
                const float width = std::max(1.0F, fontHeight * 0.09F);
                drawLine(list, tail, tip, color, width);
                drawLine(list, tip, {head.x + y * length * 0.65F, head.y - x * length * 0.65F}, color, width);
                drawLine(list, tip, {head.x - y * length * 0.65F, head.y + x * length * 0.65F}, color, width);
            }
        };

        void KeyPicker(const char* label, int& key, MenuLanguage lang, const char* disabled, const char* inherited = nullptr)
        {
            const KeyLabel preview(key, lang, true);
            const auto* off = inherited ? inherited : disabled;
            if (beginCombo(label, preview.name.empty() ? off : preview.name.c_str(), 0)) {
                if (selectable(std::format("{}###key0", off).c_str(), key == 0, 0, {})) key = 0;
                for (unsigned candidate = 2; candidate <= 211; ++candidate) {
                    if (!ShortcutKeyChoice(candidate) || !MapVirtualKeyW(WindowsScanCode(candidate), MAPVK_VSC_TO_VK_EX)) continue;
                    const KeyLabel option(candidate, lang);
                    if (option.name.empty()) continue;
                    if (selectable(std::format("{}###key{}", option.name, candidate).c_str(), key == static_cast<int>(candidate), 0, {})) {
                        key = static_cast<int>(candidate);
                    }
                    if (option.list && itemVisible()) option.Draw();
                }
                endCombo();
                preview.Draw();
            } else if (preview.list && itemVisible()) {
                preview.Draw();
            }
        }

        void SetEditIssue(SettingsIssue issue);

        void AcceptEdit(const Settings& candidate, double Settings::* roundScale = nullptr)
        {
            const auto previous = Draft();
            if (candidate == previous || draftStore.RestoringDefaults()) return;
            SetEditIssue(draftStore.Accept(candidate, nativeLocked, roundScale));
            if (editIssue.error != SettingsError::none || Draft() != previous) savedUntil = {};
        }

        template<class T, class Widget>
        void EditSetting(T Settings::* member, Widget widget)
        {
            auto candidate = Draft();
            widget(candidate.*member);
            AcceptEdit(candidate);
        }

        template<auto Member, class Widget>
        void EditNumber(Widget widget, bool roundScale = false)
        {
            using T = std::remove_cvref_t<decltype(Draft().*Member)>;
            static NumericSettingEdit<T> editor;
            T value = editor.Begin(Draft().*Member, settingsFrame);
            const bool changed = widget(&value);
            const auto committed = editor.Finish(value, changed, isItemActive(), isItemDeactivatedAfterEdit());
            if (!committed) return;
            auto candidate = Draft();
            candidate.*Member = *committed;
            if constexpr (std::is_same_v<T, double>) {
                AcceptEdit(candidate, roundScale ? Member : nullptr);
            } else {
                AcceptEdit(candidate);
            }
        }

        template<auto Member>
        void IntegerSetting(const char* label, int step, int fastStep)
        {
            EditNumber<Member>([&](int* value) { return integer(label, value, step, fastStep, 0); });
        }

        template<auto Member>
        void SliderSetting(const char* label, int low, int high, const char* format, int fastStep)
        {
            if (sliderInt) {
                EditNumber<Member>([&](int* value) { return sliderInt(label, value, low, high, format, 0); });
            } else {
                IntegerSetting<Member>(label, 1, fastStep);
            }
        }

        template<auto Member>
        void NumberSetting(const char* label, double step, double fastStep, const char* format,
                           bool roundScale = false)
        {
            EditNumber<Member>([&](double* value) { return number(label, value, step, fastStep, format, 0); }, roundScale);
        }

        template<auto Member>
        void ScaleNumber(const char* label)
        {
            if constexpr (Member == &Settings::minimum || Member == &Settings::maximum) {
                // Keep a typed positive bound positive, including sub-hundredth values.
                NumberSetting<Member>(label, scaleSettingStep, scaleSettingStep, "%.9g");
            } else {
                NumberSetting<Member>(label, scaleSettingStep, scaleSettingStep, "%.2f", true);
            }
        }

        void CheckSetting(const char* label, bool Settings::* member)
        {
            EditSetting(member, [&](bool& value) { check(label, &value); });
        }

        void KeySetting(const char* label, int Settings::* member, MenuLanguage lang, const char* disabled,
                        const char* inherited = nullptr)
        {
            EditSetting(member, [&](int& value) { KeyPicker(label, value, lang, disabled, inherited); });
        }

        template<class T, std::size_t N>
        void ChooseSetting(const char* label, T Settings::* member, const std::array<T, N>& choices,
                           const std::array<const char*, N>& names)
        {
            EditSetting(member, [&](T& value) {
                const auto selected = std::find(choices.begin(), choices.end(), value);
                const auto selectedIndex = selected == choices.end() ? 0 : selected - choices.begin();
                if (!beginCombo(label, names[selectedIndex], 0)) return;
                const EndScope combo{endCombo};
                for (std::size_t index = 0; index < N; ++index) {
                    if (selectable(std::format("{}###option{}", names[index], index).c_str(), choices[index] == value, 0, {})) {
                        value = choices[index];
                    }
                }
            });
        }

        template<class T>
        auto Export(HMODULE module, const char* name)
        {
            return std::bit_cast<T>(GetProcAddress(module, name));
        }

        const char* BackendDescription(BackendStatus backend, MenuLanguage lang)
        {
            switch (backend) {
            case BackendStatus::vanilla: return lang(TextKey::menu_backend_vanilla);
            case BackendStatus::gtsV1: return lang(TextKey::menu_backend_gts);
            case BackendStatus::creatureVanilla: return lang(TextKey::menu_backend_creature);
            case BackendStatus::forcedVanilla: return lang(TextKey::menu_backend_native_forced);
            case BackendStatus::fallbackVanilla: return lang(TextKey::menu_backend_fallback);
            case BackendStatus::vanillaRejected: return lang(TextKey::menu_backend_native_rejected);
            case BackendStatus::inputRejected: return lang(TextKey::menu_backend_input_rejected);
            case BackendStatus::unavailable: break;
            }
            return lang(TextKey::menu_backend_unavailable);
        }

        void __stdcall DrawTargets()
        {
            try {
                TargetDiagnostics view;
                TargetActionResult outcome;
                {
                    const std::scoped_lock lock(diagnosticsMutex);
                    view = diagnostics;
                    outcome = resultEpoch == view.selection.epoch ? actionResult : TargetActionResult::ready;
                }
                const MenuLanguage lang{catalog->Find(view.language)};
                const auto line = [](const std::string& value) { text(value.c_str(), nullptr); };
                const auto scale = [&lang](std::optional<double> value) {
                    return value ? std::format("{:.2f}×", *value) : std::string(lang(TextKey::common_unknown));
                };

                Heading(lang(TextKey::menu_targets_live));
                Paragraph(BackendDescription(view.backend, lang));
                line(lang.language.Format(TextKey::menu_diag_value, {view.gtsReference ? lang(TextKey::menu_targets_native_scale)
                                                            : lang(TextKey::menu_targets_current_scale), scale(view.actual)}));
                if (view.personalMaximum) {
                    line(lang.language.Format(TextKey::menu_diag_value, {view.gtsReference ? lang(TextKey::menu_targets_gts_reference_limit)
                                                                : lang(TextKey::menu_targets_gts_personal_limit), scale(view.personalMaximum)}));
                }
                line(lang.language.Format(TextKey::menu_diag_range, {scale(view.minimum), scale(view.effectiveMaximum)}));
                if (view.readbackBlocked) {
                    text(lang(TextKey::menu_targets_gts_readback), nullptr);
                }
                if (view.nativeBlocked) {
                    text(lang(TextKey::menu_targets_native_readback), nullptr);
                } else if (view.needsModel) {
                    text(lang(TextKey::menu_targets_waiting_model), nullptr);
                }

                Heading(lang(TextKey::menu_targets_bound_actor));
                const auto& selected = view.selection;
                if (selected.bound) {
                    line(lang.language.Format(TextKey::menu_diag_actor,
                        {view.targetName.empty() ? lang(TextKey::menu_targets_identity_unavailable) : view.targetName.c_str(), std::format("{:08X}", selected.bound)}));
                    const char* sex = view.sex == Sex::female ? lang(TextKey::menu_targets_female)
                        : view.sex == Sex::male ? lang(TextKey::menu_targets_male) : lang(TextKey::menu_targets_sex_unknown);
                    line(lang.language.Format(TextKey::menu_diag_actor_state, {sex, view.loaded ? lang(TextKey::menu_targets_loaded) : lang(TextKey::menu_targets_unloaded),
                                     view.targetScene ? (view.sameScene ? lang(TextKey::menu_targets_same_scene) : lang(TextKey::menu_targets_other_scene))
                                                      : lang(TextKey::menu_targets_scene_unknown)}));
                    text(view.humanoidSkeleton == true ? lang(TextKey::menu_targets_humanoid)
                         : view.humanoidSkeleton == false ? lang(TextKey::menu_targets_non_humanoid)
                         : lang(TextKey::menu_targets_skeleton_unknown), nullptr);
                    if (view.targetScene) {
                        line(lang.language.Format(TextKey::menu_diag_value, {lang(TextKey::menu_targets_scene), std::format("{:08X}", view.targetScene)}));
                    }
                    if (view.staged) {
                        text(lang(TextKey::menu_targets_restore_wait), nullptr);
                    } else if (view.loaded && !view.alive) {
                        text(lang(TextKey::menu_targets_ineligible), nullptr);
                    }
                    const char* source = lang(TextKey::common_unknown);
                    switch (view.naturalSource) {
                    case NaturalSource::authored: source = lang(TextKey::menu_targets_authored_baseline); break;
                    case NaturalSource::savedAuthored: source = lang(TextKey::menu_targets_saved_baseline); break;
                    case NaturalSource::indexPending:
                    case NaturalSource::dynamicWithoutBaseline:
                    case NaturalSource::unknown: break;
                    }
                    line(lang.language.Format(TextKey::menu_diag_natural, {scale(view.natural), source}));
                } else {
                    text(lang(TextKey::menu_targets_unbound), nullptr);
                }

                Heading(lang(TextKey::menu_targets_bind_release));
                if (confirmation && CheckTargetRequest(*confirmation, selected) != TargetActionResult::ready) {
                    confirmation.reset();
                    outcome = TargetActionResult::changed;
                }
                if (!selected.available) {
                    text(lang(TextKey::menu_targets_open_hud), nullptr);
                    return;
                }
                if (outcome == TargetActionResult::waiting) {
                    text(lang(TextKey::menu_targets_waiting), nullptr);
                    return;
                }
                if (!confirmation) {
                    if (outcome == TargetActionResult::applied) text(lang(TextKey::menu_targets_applied), nullptr);
                    if (outcome == TargetActionResult::unavailable) text(lang(TextKey::menu_targets_unavailable), nullptr);
                    if (outcome == TargetActionResult::changed) text(lang(TextKey::menu_targets_changed), nullptr);
                    if (outcome == TargetActionResult::failed) text(lang(TextKey::menu_targets_failed), nullptr);

                    const auto choose = [&](TargetAction action, const char* label, const char* help) {
                        const auto target = TargetFor(action, selected);
                        if (!target || confirmation) return;
                        if (button(label)) {
                            confirmation = TargetRequest{action, selected.epoch, selected.bound, target};
                        }
                        Help(lang, help);
                    };
                    choose(TargetAction::bindPlayer, lang.Widget(TextKey::menu_bind_player, "bindPlayer").c_str(),
                           lang(TextKey::menu_targets_bind_player_help));
                    if (selected.console) {
                        line(lang.language.Format(TextKey::menu_diag_console, {view.consoleName, std::format("{:08X}", selected.console)}));
                        choose(TargetAction::bindConsole, lang.Widget(TextKey::menu_bind_console, "bindConsole").c_str(),
                               lang(TextKey::menu_targets_bind_console_help));
                    } else {
                        text(lang(TextKey::menu_targets_console_unavailable), nullptr);
                    }
                    choose(TargetAction::unbind, lang.Widget(TextKey::menu_unbind, "unbind").c_str(),
                           lang(TextKey::menu_targets_unbind_help));
                    return;
                }
                const auto request = *confirmation;
                const char* label = request.action == TargetAction::bindPlayer ? lang(TextKey::menu_targets_confirm_player)
                    : request.action == TargetAction::bindConsole ? lang(TextKey::menu_targets_confirm_console)
                    : lang(TextKey::menu_targets_confirm_unbind);
                line(lang.language.Format(TextKey::menu_diag_actor, {label, std::format("{:08X}", request.expectedTarget)}));
                if (button(lang.Widget(TextKey::menu_target_confirm, "targetConfirm").c_str())) {
                    confirmation.reset();
                    SetTargetMenuResult(request.epoch, TargetActionResult::waiting);
                    if (!submitTargetRequest(request)) {
                        SetTargetMenuResult(request.epoch, TargetActionResult::failed);
                    }
                } else {
                    if (sameLine) sameLine(0.0F, -1.0F);
                    if (button(lang.Widget(TextKey::menu_target_cancel, "targetCancel").c_str())) {
                        confirmation.reset();
                        SetTargetMenuResult(request.epoch, TargetActionResult::ready);
                    }
                }
            } catch (const std::exception& error) {
                OutputDebugStringA(error.what());
            }
        }

        void DrawGeneral(MenuLanguage lang, GtsRuntimeStatus)
        {
            EditSetting(&Settings::language, [&](std::string& id) {
                const auto& current = catalog->Find(id);
                if (!beginCombo(lang.Widget(TextKey::menu_language, "language").c_str(), current.Name().c_str(), 0)) return;
                const EndScope combo{endCombo};
                std::size_t row = 0;
                for (const auto& option : catalog->Choices()) {
                    const auto label = std::format("{}###languageOption{}", option.Name(), row++);
                    if (selectable(label.c_str(), &option == &current, 0, {})) id = option.Id();
                }
            });
            MutedText(lang(TextKey::menu_sidebar_restart));
            Help(lang, lang(TextKey::menu_language_help));
            ChooseSetting(lang.Widget(TextKey::menu_length_unit, "lengthUnit").c_str(), &Settings::lengthUnit,
                std::array{LengthUnit::metric, LengthUnit::imperial}, std::array{lang(TextKey::menu_unit_metric), lang(TextKey::menu_unit_imperial)});
            Help(lang, lang(TextKey::menu_length_unit_help));

            Heading(lang(TextKey::menu_hud_heading));
            const auto hudSize = lang.Widget(TextKey::menu_hud_scale, "hudScale");
            SliderSetting<&Settings::hudScale>(hudSize.c_str(), 50, 200, "%d%%", 10);
            Help(lang, lang(TextKey::menu_hud_scale_help));
            ChooseSetting(lang.Widget(TextKey::menu_hud_corner, "hudCorner").c_str(), &Settings::hudCorner, std::array{0, 1, 2, 3},
                std::array{lang(TextKey::menu_corner_bottom_right), lang(TextKey::menu_corner_bottom_left),
                           lang(TextKey::menu_corner_top_right), lang(TextKey::menu_corner_top_left)});
            Help(lang, lang(TextKey::menu_hud_corner_help));
            IntegerSetting<&Settings::marginX>(lang.Widget(TextKey::menu_margin_x, "marginX").c_str(), 1, 5);
            Help(lang, lang(TextKey::menu_margin_x_help));
            IntegerSetting<&Settings::marginY>(lang.Widget(TextKey::menu_margin_y, "marginY").c_str(), 1, 5);
            Help(lang, lang(TextKey::menu_margin_y_help));

            Heading(lang(TextKey::menu_comparison_heading));
            ChooseSetting("##playerComparison", &Settings::playerComparison, std::array{false, true},
                std::array{lang(TextKey::menu_comparison_default),
                           lang(TextKey::menu_comparison_player)});
            Help(lang, lang(TextKey::menu_comparison_help));

            Heading(lang(TextKey::menu_dynamic_screen_heading));
            CheckSetting(lang.Widget(TextKey::menu_dynamic_screen, "dynamicScreen").c_str(), &Settings::dynamicScreen);
            Help(lang, lang(TextKey::menu_dynamic_screen_help));
            if (Draft().dynamicScreen) {
                const auto maxHz = lang.Widget(TextKey::menu_max_hz, "maxHz");
                SliderSetting<&Settings::dynamicScreenMaxHz>(maxHz.c_str(), 1, 60, "%d Hz", 5);
                Help(lang, lang(TextKey::menu_refresh_rate_help));
            }

            Heading(lang(TextKey::menu_handset_heading));
            CheckSetting(lang.Widget(TextKey::menu_unequipped_hud, "unequippedHUD").c_str(), &Settings::allowUnequippedHUD);
            Help(lang, lang(TextKey::menu_unequipped_hud_help));
        }

        void DrawControls(MenuLanguage lang, GtsRuntimeStatus)
        {
            const auto* disabled = lang(TextKey::menu_shortcut_disabled);
            Heading(lang(TextKey::menu_shortcut_heading));
            KeySetting(lang.Widget(TextKey::menu_toggle_hud, "toggleHUD").c_str(), &Settings::toggle, lang, lang(TextKey::menu_shortcut_power_only),
                      Draft().allowUnequippedHUD ? lang(TextKey::menu_shortcut_default_f6) : nullptr);
            Help(lang, lang(TextKey::menu_toggle_help));
            KeySetting(lang.Widget(TextKey::menu_bind_target, "bindTarget").c_str(), &Settings::bind, lang, disabled);
            Help(lang, lang(TextKey::menu_bind_help));
            KeySetting(lang.Widget(TextKey::menu_reset_size, "resetSize").c_str(), &Settings::reset, lang, disabled);
            Help(lang, lang(TextKey::menu_reset_help));
            Heading(lang(TextKey::menu_scaling_shortcut_heading));
            KeySetting(lang.Widget(TextKey::menu_grow, "grow").c_str(), &Settings::grow, lang, disabled);
            Help(lang, lang(TextKey::menu_grow_help));
            KeySetting(lang.Widget(TextKey::menu_shrink, "shrink").c_str(), &Settings::shrink, lang, disabled);
            Help(lang, lang(TextKey::menu_shrink_help));
            KeySetting(lang.Widget(TextKey::menu_release_target, "releaseTarget").c_str(), &Settings::stepDown, lang, disabled);
            Help(lang, lang(TextKey::menu_release_help));
            KeySetting(lang.Widget(TextKey::menu_cycle_step, "cycleStep").c_str(), &Settings::stepUp, lang, disabled);
            Help(lang, lang(TextKey::menu_cycle_step_help));

            Heading(lang(TextKey::menu_input_heading));
            CheckSetting(lang.Widget(TextKey::menu_wheel, "wheel").c_str(), &Settings::wheel);
            Help(lang, lang(TextKey::menu_wheel_help));
            CheckSetting(lang.Widget(TextKey::menu_arrows, "arrows").c_str(), &Settings::arrows);
            Help(lang, lang(TextKey::menu_arrows_help));
            NumberSetting<&Settings::delay>(lang.Widget(TextKey::menu_hold_delay, "holdDelay").c_str(), .05, .1, "%.3f");
            Help(lang, lang(TextKey::menu_hold_delay_help));
            NumberSetting<&Settings::interval>(lang.Widget(TextKey::menu_repeat_interval, "repeatInterval").c_str(), .01, .1, "%.3f");
            Help(lang, lang(TextKey::menu_repeat_interval_help));
        }

        void DrawScaling(MenuLanguage lang, GtsRuntimeStatus)
        {
            Heading(lang(TextKey::menu_scale_heading));
            ChooseSetting(lang.Widget(TextKey::menu_default_step, "defaultStep").c_str(), &Settings::defaultStep,
                std::array{0.01, 0.10, 1.00}, std::array{lang(TextKey::menu_step_small), lang(TextKey::menu_step_medium), lang(TextKey::menu_step_large)});
            Help(lang, lang(TextKey::menu_default_step_help));
            ChooseSetting(lang.Widget(TextKey::menu_scale_mode, "scaleMode").c_str(), &Settings::mode,
                std::array{ScaleMode::smooth, ScaleMode::delayed, ScaleMode::immediate},
                std::array{lang(TextKey::menu_scale_smooth), lang(TextKey::menu_scale_delayed), lang(TextKey::menu_scale_instant)});
            Help(lang, lang(TextKey::menu_scale_mode_help));
            if (Draft().mode != ScaleMode::immediate) {
                ScaleNumber<&Settings::rate>(lang.Widget(TextKey::menu_scale_rate, "scaleRate").c_str());
                Help(lang, lang(TextKey::menu_scale_rate_help));
            }

            ChooseSetting(lang.Widget(TextKey::menu_reset_mode, "resetMode").c_str(), &Settings::overallOneReset,
                std::array{false, true}, std::array{lang(TextKey::menu_reset_natural), lang(TextKey::menu_reset_one)});
            Help(lang, lang(TextKey::menu_reset_mode_help));

            Heading(lang(TextKey::menu_safety_heading));
            ScaleNumber<&Settings::maximum>(lang.Widget(TextKey::menu_maximum_scale, "maximumScale").c_str());
            Help(lang, lang(TextKey::menu_maximum_scale_help));
            ScaleNumber<&Settings::minimum>(lang.Widget(TextKey::menu_minimum_scale, "minimumScale").c_str());
            Help(lang, lang(TextKey::menu_minimum_scale_help));

            Heading(lang(TextKey::menu_backend_override_heading));
            const auto nativeLabel = lang.Widget(TextKey::menu_force_vanilla, "forceVanilla");
            if (nativeLocked) {
                if (beginDisabled && endDisabled) {
                    beginDisabled(true);
                    const EndScope disabled{endDisabled};
                    bool forcedChecked = true;
                    check(nativeLabel.c_str(), &forcedChecked);
                } else {
                    MutedText(lang(TextKey::menu_force_vanilla_checked));
                }
                Help(lang, lang(TextKey::menu_force_vanilla_locked_help));
            } else {
                CheckSetting(nativeLabel.c_str(), &Settings::forceNative);
                Help(lang, lang(TextKey::menu_force_vanilla_help));
            }
            CheckSetting(lang.Widget(TextKey::menu_only_female_growth, "onlyFemaleGrowth").c_str(), &Settings::onlyFemaleGrowth);
            Help(lang, lang(TextKey::menu_only_female_growth_help));
        }

        void DrawAdvanced(MenuLanguage lang, GtsRuntimeStatus gtsStatus)
        {
            switch (gtsStatus.availability) {
            case GtsAvailability::compatible:
                ColoredText({0.35F, 0.88F, 0.47F, 1.0F},
                    lang(TextKey::menu_gts_connected));
                break;
            case GtsAvailability::incompatible:
                ColoredText({1.0F, 0.75F, 0.32F, 1.0F},
                    lang(TextKey::menu_gts_incompatible));
                break;
            case GtsAvailability::absent:
                MutedText(lang(TextKey::menu_gts_absent));
                break;
            }
            if (gtsStatus.dllLoaded || gtsStatus.espLoaded) {
                const auto* loaded = lang(TextKey::menu_gts_loaded);
                const auto* missing = lang(TextKey::menu_gts_not_loaded);
                MutedText(lang.language.Format(TextKey::menu_gts_load_state,
                    {gtsStatus.dllLoaded ? loaded : missing, gtsStatus.espLoaded ? loaded : missing}).c_str());
            }

            Heading(lang(TextKey::menu_logging_heading));
            CheckSetting(lang.Widget(TextKey::menu_verbose, "verbose").c_str(), &Settings::verbose);
            Help(lang, lang(TextKey::menu_verbose_help));

            Heading(lang(TextKey::menu_configuration_heading));
            CheckSetting(lang.Widget(TextKey::menu_auto_save, "autoSave").c_str(), &Settings::autoSave);
            Help(lang, lang(TextKey::menu_auto_save_help));
            if (button(lang.Widget(TextKey::menu_reset_defaults, "resetDefaults").c_str())) {
                draftStore.RequestDefaults();
            }
            Help(lang, lang(TextKey::menu_reset_defaults_help));
        }

        const char* HotkeyActionName(HotkeyAction action, MenuLanguage lang)
        {
            switch (action) {
            case HotkeyAction::toggle: return lang(TextKey::menu_action_toggle);
            case HotkeyAction::bind: return lang(TextKey::menu_action_bind);
            case HotkeyAction::reset: return lang(TextKey::menu_action_reset);
            case HotkeyAction::grow: return lang(TextKey::menu_action_grow);
            case HotkeyAction::shrink: return lang(TextKey::menu_action_shrink);
            case HotkeyAction::unbind: return lang(TextKey::menu_action_unbind);
            case HotkeyAction::cycleStep: return lang(TextKey::menu_action_cycle_step);
            case HotkeyAction::implicitToggle: return lang(TextKey::menu_action_implicit_toggle);
            case HotkeyAction::none: return "";
            }
            return "";
        }

        void SetEditIssue(SettingsIssue issue)
        {
            editIssue = issue;
            if (issue.error == SettingsError::none) return;
            // Menu rendering can hold settingsMutex. Keep this diagnostic off the file logger.
            OutputDebugStringA(std::format("ScalerPhone settings change rejected: SettingsIssue(error={}, key={}, occupiedBy={} {})\n",
                static_cast<int>(issue.error), issue.key, static_cast<int>(issue.occupiedBy),
                HotkeyActionName(issue.occupiedBy, MenuLanguage{Language::BuiltInEnglish()})).c_str());
        }

        const char* ValidationMessage(SettingsIssue issue, MenuLanguage lang)
        {
            switch (issue.error) {
            case SettingsError::keys: {
                if (issue.occupiedBy == HotkeyAction::none) return lang(TextKey::menu_invalid_hotkey);
                const auto& message = lang.language.Text(TextKey::menu_hotkey_conflict);
                // Older third-party catalogs can still contain the parameterized conflict message.
                return message.find('{') == std::string::npos ? message.c_str()
                    : Language::BuiltInEnglish().Text(TextKey::menu_hotkey_conflict).c_str();
            }
            case SettingsError::repeat: return lang(TextKey::menu_invalid_repeat);
            case SettingsError::scale: return lang(TextKey::menu_invalid_scale);
            case SettingsError::invertedBounds:
                return lang(TextKey::menu_invalid_bounds);
            case SettingsError::mode: return lang(TextKey::menu_invalid_mode);
            case SettingsError::step: return lang(TextKey::menu_invalid_step);
            case SettingsError::display: return lang(TextKey::menu_invalid_display);
            case SettingsError::backend: return lang(TextKey::menu_invalid_backend);
            case SettingsError::none: return "";
            }
            return "";
        }

        void DrawSettingsPage()
        {
            ++settingsFrame;
            const MenuLanguage lang{catalog->Find(Draft().language)};
            if (!draftStore.Dirty() && SaveClock::now() < savedUntil) {
                ColoredText({0.35F, 0.88F, 0.47F, 1.0F}, lang(TextKey::menu_settings_saved));
            }
            if (editIssue.error != SettingsError::none) {
                ColoredText({1.0F, 0.48F, 0.37F, 1.0F}, ValidationMessage(editIssue, lang));
            }
            if (saveFailed) {
                Paragraph(lang(TextKey::menu_settings_write_failed));
            }
            const bool manualSave = button(lang.Widget(TextKey::menu_save_settings, "saveSettings").c_str());
            Help(lang, lang(TextKey::menu_save_settings_help));

            GtsRuntimeStatus gtsStatus;
            {
                const std::scoped_lock diagnosticsLock(diagnosticsMutex);
                gtsStatus = diagnostics.gtsStatus;
            }
            nativeLocked = gtsStatus.availability != GtsAvailability::compatible;

            const bool disableTabs = draftStore.RestoringDefaults() && beginDisabled && endDisabled;
            if (disableTabs) beginDisabled(true);
            const EndScope disabled{disableTabs ? endDisabled : nullptr};

            struct Page
            {
                std::string label;
                void (*draw)(MenuLanguage, GtsRuntimeStatus);
            };
            // ImGui hashes the suffix after ###, keeping the ID stable across translations.
            const Page pages[]{
                {lang.Widget(TextKey::menu_general, "general"), DrawGeneral},
                {lang.Widget(TextKey::menu_controls, "controls"), DrawControls},
                {lang.Widget(TextKey::menu_scaling, "scaling"), DrawScaling},
                {lang.Widget(TextKey::menu_diagnostics, "diagnostics"), DrawAdvanced},
            };
            if (beginTabBar && endTabBar && beginTabItem && endTabItem) {
                if (beginTabBar("ScalerPhoneSettings", 0)) {
                    const EndScope tabBar{endTabBar};
                    for (const auto& page : pages) {
                        if (beginTabItem(page.label.c_str(), nullptr, 0)) {
                            const EndScope tabItem{endTabItem};
                            page.draw(lang, gtsStatus);
                        }
                    }
                }
            } else {
                constexpr int defaultOpen = 1 << 5; // ImGuiTreeNodeFlags_DefaultOpen
                for (const auto& page : pages) {
                    if (!collapsingHeader) {
                        const std::string_view label(page.label);
                        Heading(std::string(label.substr(0, label.find("###"))).c_str());
                    }
                    if (!collapsingHeader || collapsingHeader(page.label.c_str(), &page == pages ? defaultOpen : 0)) {
                        page.draw(lang, gtsStatus);
                    }
                }
            }

            if (manualSave) draftStore.RequestSave(SettingsAction::saveManually);
        }

        void __stdcall DrawSettings()
        {
            try {
                WakeSettings wake{};
                {
                    const std::scoped_lock lock(settingsMutex);
                    DrawSettingsPage();
                    if (draftStore.HasPending()) wake = wakeSettings;
                }
                if (wake) wake();
            } catch (const std::exception& error) {
                OutputDebugStringA(error.what());
            }
        }
    }

    void QueueSettingsSaveOnClose()
    {
        const std::scoped_lock lock(settingsMutex);
        ++settingsFrame; // Discard numeric input whose widget did not commit before close.
        if (wakeSettings) draftStore.RequestSave(SettingsAction::saveOnClose);
    }

    std::vector<SettingsCommand> TakePendingSettings()
    {
        const std::scoped_lock lock(settingsMutex);
        return draftStore.TakePending();
    }

    std::optional<Settings> ApplySettingsDefaults(Settings defaults)
    {
        const std::scoped_lock lock(settingsMutex);
        const auto previous = Draft();
        ++settingsFrame;
        SetEditIssue(draftStore.ApplyDefaults(std::move(defaults), nativeLocked));
        if (editIssue.error != SettingsError::none || Draft() != previous) savedUntil = {};
        return Draft() != previous ? std::optional{Draft()} : std::nullopt;
    }

    bool ShouldSaveSettings(const Settings& applied, SettingsAction action)
    {
        const std::scoped_lock lock(settingsMutex);
        return draftStore.ShouldSave(applied, action);
    }

    void CompleteSettingsSave(const Settings& saved, bool verified)
    {
        const std::scoped_lock lock(settingsMutex);
        const auto result = draftStore.CompleteSave(saved, verified);
        saveFailed = result == MenuResult::writeFailed;
        savedUntil = result == MenuResult::saved ? SaveClock::now() + std::chrono::seconds{3} : SaveClock::time_point{};
    }

    void PublishGtsStatus(GtsRuntimeStatus status)
    {
        const std::scoped_lock lock(diagnosticsMutex);
        diagnostics.gtsStatus = status;
    }

    void PublishTargetDiagnostics(TargetDiagnostics snapshot)
    {
        const std::scoped_lock lock(diagnosticsMutex);
        diagnostics = std::move(snapshot);
    }

    void SetTargetMenuResult(std::uint64_t epoch, TargetActionResult value)
    {
        const std::scoped_lock lock(diagnosticsMutex);
        if (epoch >= resultEpoch) {
            resultEpoch = epoch;
            actionResult = value;
        }
    }

    bool RegisterSettingsMenu(const Settings& initial, bool hasPersisted, const LanguageCatalog& languages,
                              WakeSettings wake, FrameworkMenuEvent event,
                              SubmitTargetRequest submitTarget)
    {
        const auto module = GetModuleHandleW(L"SKSEMenuFramework.dll");
        const auto* metadata = module ? Export<const SKSE::PluginVersionData*>(module, "SKSEPlugin_Version") : nullptr;
        if (!metadata || metadata->dataVersion != 1 || (REL::Version::unpack(metadata->pluginVersion)[0] != 3 || REL::Version::unpack(metadata->pluginVersion)[1] < 14)) {
            spdlog::info("ScalerPhone settings menu unavailable: expected SKSE Menu Framework 3.14 or later in 3.x; using INI");
            return false;
        }
        const auto add = Export<void (*)(const char*, Render)>(module, "AddSectionItem");
        const auto addEvent = Export<std::int64_t (*)(FrameworkMenuEvent, float)>(module, "RegisterEventPriority");
        text = Export<decltype(text)>(module, "igTextUnformatted");
        separatorText = Export<decltype(separatorText)>(module, "igSeparatorText");
        separator = Export<decltype(separator)>(module, "igSeparator");
        spacing = Export<decltype(spacing)>(module, "igSpacing");
        sameLine = Export<decltype(sameLine)>(module, "igSameLine");
        textWrapped = Export<decltype(textWrapped)>(module, "igTextWrapped");
        textDisabled = Export<decltype(textDisabled)>(module, "igTextDisabled");
        textColored = Export<decltype(textColored)>(module, "igTextColored");
        isItemHovered = Export<decltype(isItemHovered)>(module, "igIsItemHovered");
        beginTooltip = Export<decltype(beginTooltip)>(module, "igBeginTooltip");
        beginItemTooltip = Export<decltype(beginItemTooltip)>(module, "igBeginItemTooltip");
        endTooltip = Export<decltype(endTooltip)>(module, "igEndTooltip");
        pushTextWrapPos = Export<decltype(pushTextWrapPos)>(module, "igPushTextWrapPos");
        popTextWrapPos = Export<decltype(popTextWrapPos)>(module, "igPopTextWrapPos");
        fontSize = Export<decltype(fontSize)>(module, "igGetFontSize");
        beginDisabled = Export<decltype(beginDisabled)>(module, "igBeginDisabled");
        endDisabled = Export<decltype(endDisabled)>(module, "igEndDisabled");
        beginTabBar = Export<decltype(beginTabBar)>(module, "igBeginTabBar");
        endTabBar = Export<decltype(endTabBar)>(module, "igEndTabBar");
        beginTabItem = Export<decltype(beginTabItem)>(module, "igBeginTabItem");
        endTabItem = Export<decltype(endTabItem)>(module, "igEndTabItem");
        collapsingHeader = Export<decltype(collapsingHeader)>(module, "igCollapsingHeader_TreeNodeFlags");
        check = Export<decltype(check)>(module, "igCheckbox");
        number = Export<decltype(number)>(module, "igInputDouble");
        integer = Export<decltype(integer)>(module, "igInputInt");
        sliderInt = Export<decltype(sliderInt)>(module, "igSliderInt");
        button = Export<decltype(button)>(module, "igSmallButton");
        beginCombo = Export<decltype(beginCombo)>(module, "igBeginCombo");
        endCombo = Export<decltype(endCombo)>(module, "igEndCombo");
        selectable = Export<decltype(selectable)>(module, "igSelectable_Bool");
        cursorPosition = Export<decltype(cursorPosition)>(module, "igGetCursorScreenPos");
        windowDrawList = Export<decltype(windowDrawList)>(module, "igGetWindowDrawList");
        drawLine = Export<decltype(drawLine)>(module, "ImDrawList_AddLine");
        styleColor = Export<decltype(styleColor)>(module, "igGetColorU32_Col");
        frameHeight = Export<decltype(frameHeight)>(module, "igGetFrameHeight");
        lineHeight = Export<decltype(lineHeight)>(module, "igGetTextLineHeight");
        itemVisible = Export<decltype(itemVisible)>(module, "igIsItemVisible");
        isItemActive = Export<decltype(isItemActive)>(module, "igIsItemActive");
        isItemDeactivatedAfterEdit = Export<decltype(isItemDeactivatedAfterEdit)>(module, "igIsItemDeactivatedAfterEdit");
        if (!add || !addEvent || !text || !check || !number || !integer || !button
            || !beginCombo || !endCombo || !selectable || !isItemActive || !isItemDeactivatedAfterEdit
            || addEvent(event, 0.0F) < 0) {
            spdlog::warn("ScalerPhone settings menu unavailable: framework widgets or menu events missing; using INI");
            return false;
        }
        {
            const std::scoped_lock lock(settingsMutex);
            catalog = &languages;
            editIssue = {};
            ++settingsFrame;
            draftStore = SettingsDraftStore(initial, hasPersisted);
            savedUntil = {};
            saveFailed = false;
            wakeSettings = wake;
        }
        submitTargetRequest = submitTarget;
        diagnostics.language = initial.language;
        const MenuLanguage lang{languages.Find(initial.language)};
        const auto section = std::format("Size Scaler – {}/", lang(TextKey::menu_sidebar_smartphone));
        sidebarLabels = {section + lang(TextKey::menu_sidebar_settings), section + lang(TextKey::menu_sidebar_targets)};
        add(sidebarLabels[0].c_str(), DrawSettings);
        add(sidebarLabels[1].c_str(), DrawTargets);
        spdlog::info("ScalerPhone settings page registered");
        return true;
    }
}
