// SPDX-License-Identifier: Apache-2.0
#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <Windows.h>

#include "SettingsMenu.h"
#include "Localization.h"
#include "MenuComboFocus.h"
#include "MenuLayout.h"
#include "SettingsDraft.h"
#include "ShortcutKeys.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <format>
#include <initializer_list>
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
        bool (*pageButton)(const char*, MenuSize);
        void (*contentAvailable)(MenuSize*);
        void (*calcTextSize)(MenuSize*, const char*, const char*, bool, float);
        void (*alignTextToFrame)();
        bool (*itemClicked)(int);
        void (*pushItemWidth)(float);
        void (*popItemWidth)();
        void (*pushStyleColor)(int, MenuColor);
        void (*popStyleColor)(int);
        const char* (*styleColorName)(int);
        void (*pushStyleVarFloat)(int, float);
        void (*pushStyleVarVec2)(int, MenuSize);
        void (*popStyleVar)(int);
        void (*dummy)(MenuSize);
        bool (*beginCombo)(const char*, const char*, int);
        void (*endCombo)();
        bool (*selectable)(const char*, bool, int, MenuSize);
        MenuComboFocus comboFocus;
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

        float AvailableWidth()
        {
            MenuSize size;
            if (contentAvailable) contentAvailable(&size);
            return size.x;
        }

        float TextWidth(const char* value, bool hideId = false)
        {
            MenuSize size;
            if (calcTextSize) calcTextSize(&size, value, nullptr, hideId, -1.0F);
            return size.x;
        }

        bool FitsOnOneLine(const char* first, const char* second)
        {
            return sameLine && calcTextSize && fontSize
                && TextWidth(first, true) + TextWidth(second, true) + fontSize() * 2.5F <= AvailableWidth();
        }

        struct ScopedMenuStyle
        {
            ScopedMenuStyle()
            {
                if (pushStyleColor && popStyleColor && styleColorName) {
                    for (int slot = 18; slot <= 37; ++slot) {
                        const auto* name = styleColorName(slot);
                        if (!name) continue;
                        const std::string_view role{name};
                        MenuColor tint{};
                        if (role == "CheckMark") {
                            tint = {0.90F, 0.73F, 0.42F, 1.0F};
                        } else if (role == "SliderGrab") {
                            tint = {0.75F, 0.57F, 0.30F, 1.0F};
                        } else if (role == "SliderGrabActive") {
                            tint = {0.95F, 0.79F, 0.47F, 1.0F};
                        } else if (role == "Header") {
                            tint = {0.19F, 0.18F, 0.16F, 1.0F};
                        } else if (role == "HeaderHovered" || role == "TabHovered") {
                            tint = {0.30F, 0.26F, 0.19F, 1.0F};
                        } else if (role == "HeaderActive" || role == "TabActive" || role == "TabSelected") {
                            tint = {0.36F, 0.29F, 0.18F, 1.0F};
                        } else if (role == "Button") {
                            tint = {0.28F, 0.24F, 0.17F, 1.0F};
                        } else if (role == "ButtonHovered") {
                            tint = {0.43F, 0.34F, 0.20F, 1.0F};
                        } else if (role == "ButtonActive") {
                            tint = {0.52F, 0.40F, 0.22F, 1.0F};
                        } else {
                            continue;
                        }
                        pushStyleColor(slot, tint);
                        ++colors;
                    }
                }
                if (popStyleVar && pushStyleVarVec2 && fontSize) {
                    const float font = fontSize();
                    pushStyleVarVec2(11, {font * 0.38F, font * 0.17F}); // FramePadding
                    pushStyleVarVec2(14, {font * 0.46F, font * 0.26F}); // ItemSpacing
                    pushStyleVarVec2(15, {font * 0.36F, font * 0.20F}); // ItemInnerSpacing
                    vars = 3;
                    if (pushStyleVarFloat) {
                        pushStyleVarFloat(12, 3.0F); // FrameRounding
                        ++vars;
                    }
                }
            }
            ~ScopedMenuStyle()
            {
                if (vars) popStyleVar(vars);
                if (colors) popStyleColor(colors);
            }
            ScopedMenuStyle(const ScopedMenuStyle&) = delete;
            ScopedMenuStyle& operator=(const ScopedMenuStyle&) = delete;
        private:
            int colors{};
            int vars{};
        };

        void Heading(const char* label)
        {
            if (dummy && fontSize) dummy({0.0F, fontSize() * 0.27F});
            else if (spacing) spacing();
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

        void StatusLine(const char* message, MenuColor color);

        void AccentHeading(const char* label, bool wrap = false)
        {
            if (dummy && fontSize) dummy({0.0F, fontSize() * 0.10F});
            constexpr MenuColor gold{0.93F, 0.78F, 0.49F, 1.0F};
            if (wrap) StatusLine(label, gold);
            else ColoredText(gold, label);
            if (separator) separator();
        }

        bool Section(MenuLanguage lang, TextKey key, const char* id)
        {
            const char* title = lang(key);
            if (!collapsingHeader || (contentAvailable && calcTextSize && fontSize
                    && TextWidth(title) + fontSize() * 1.75F > AvailableWidth() && textWrapped)) {
                if (contentAvailable && calcTextSize && TextWidth(title) > AvailableWidth() && textWrapped) {
                    Paragraph(title);
                    if (separator) separator();
                } else {
                    AccentHeading(title);
                }
                return true;
            }
            constexpr int defaultOpen = 1 << 5;
            return collapsingHeader(lang.Widget(key, id).c_str(), defaultOpen);
        }

        MenuLayout::AdjacentPair PagePair(const char* first, const char* second, float framePadding,
                                          bool hideWidgetId = true)
        {
            if (!sameLine || !calcTextSize || !fontSize) return {};
            const float font = fontSize();
            return MenuLayout::PlanAdjacentPair(AvailableWidth(), font, TextWidth(first, hideWidgetId),
                TextWidth(second, hideWidgetId), font * framePadding);
        }

        void ReadoutPair(const std::string& first, const std::string& second)
        {
            const bool singleLine = first.find_first_of("\r\n") == std::string::npos
                && second.find_first_of("\r\n") == std::string::npos;
            const auto plan = singleLine ? PagePair(first.c_str(), second.c_str(), 0.0F, false)
                                         : MenuLayout::AdjacentPair{};
            Paragraph(first.c_str());
            if (plan.beside) sameLine(0.0F, plan.gap);
            Paragraph(second.c_str());
        }

        bool PageAction(const char* label)
        {
            return pageButton ? pageButton(label, {}) : button(label);
        }

        void StatusLine(const char* message, MenuColor color)
        {
            if (pushStyleColor && popStyleColor) {
                pushStyleColor(0, color); // Text, scoped to this wrapped status.
                const EndScope restore{+[] { popStyleColor(1); }};
                Paragraph(message);
            } else {
                Paragraph(message); // Older hosts still get wrapping without scoped tint.
            }
        }

        constexpr MenuColor statusSuccess{0.35F, 0.88F, 0.47F, 1.0F};
        constexpr MenuColor statusWarning{1.0F, 0.75F, 0.32F, 1.0F};
        constexpr MenuColor statusFailure{1.0F, 0.48F, 0.37F, 1.0F};

        bool SquareCheckbox(const char* label, bool* value)
        {
            const bool square = pushStyleVarFloat && popStyleVar;
            if (square) pushStyleVarFloat(12, 0.0F); // FrameRounding
            const EndScope rounding{square ? +[] { popStyleVar(1); } : nullptr};
            return check(label, value);
        }

        void Note(const char* value)
        {
            const bool dim = styleColor && pushStyleColor && popStyleColor;
            if (dim) {
                const auto rgba = styleColor(1, 1.0F); // TextDisabled from the host theme.
                const auto channel = [rgba](int shift) {
                    return static_cast<float>((rgba >> shift) & 0xFFU) / 255.0F;
                };
                pushStyleColor(0, {channel(0), channel(8), channel(16), channel(24)});
            }
            Paragraph(value);
            if (dim) popStyleColor(1);
        }

        class Rows
        {
        public:
            Rows(MenuLanguage language, std::initializer_list<TextKey> labels) : lang_(language)
            {
                if (!fontSize || !calcTextSize || !contentAvailable || !pushItemWidth || !popItemWidth) return;
                float widest = 0.0F;
                for (const auto key : labels) widest = std::max(widest, TextWidth(lang_(key)));
                const float available = AvailableWidth();
                plan_ = MenuLayout::PlanRow(available, fontSize(), widest);
                if (plan_.labelBeside && !sameLine) plan_ = {false, 0.0F, available};
            }

            template<class Widget>
            void Draw(TextKey key, const char* id, Widget&& widget, const char* preservedId = nullptr) const
            {
                if (!plan_.controlWidth) {
                    const auto fallback = preservedId ? std::string(preservedId) : lang_.Widget(key, id);
                    widget(fallback.c_str());
                    return;
                }

                const auto* label = lang_(key);
                if (!plan_.labelBeside) Paragraph(label);
                {
                    pushItemWidth(plan_.controlWidth);
                    const EndScope width{popItemWidth};
                    const auto hidden = preservedId ? std::string(preservedId) : std::string("###") + id;
                    widget(hidden.c_str());
                }
                if (plan_.labelBeside) {
                    sameLine(0.0F, plan_.labelGap);
                    if (alignTextToFrame) alignTextToFrame();
                    Paragraph(label);
                }
            }

            void DrawCheck(TextKey key, const char* id, bool& value) const;
            void Check(TextKey key, const char* id, bool Settings::* member) const;

        private:
            MenuLanguage lang_;
            MenuLayout::Row plan_;
        };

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

        std::string KeyName(unsigned key, MenuLanguage lang, bool closedReset = false)
        {
            if (UseResetSlashCaption(key, closedReset)) return lang(TextKey::menu_hotkey_quote);
            switch (key) {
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
            if (!bytes && key == 40) return "'"; // Keep this physical option available on older key-name providers.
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

            KeyLabel(unsigned key, MenuLanguage lang, bool frame = false, bool closedReset = false)
                : name(KeyName(key, lang, closedReset)), arrow(ShortcutArrow(key))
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

        bool DrawComboOption(const char* label, bool current)
        {
            const bool chosen = selectable(label, current, 0, {});
            // The current row might initially be clipped; focus/scroll must still see it.
            comboFocus.OnOption(current);
            return chosen;
        }

        void KeyPicker(const char* label, int& key, MenuLanguage lang, const char* disabled,
                       const char* inherited, bool resetField)
        {
            const int currentKey = key;
            const KeyLabel preview(currentKey, lang, true, resetField);
            const auto* off = inherited ? inherited : disabled;
            if (beginCombo(label, preview.name.empty() ? off : preview.name.c_str(), 0)) {
                if (DrawComboOption(std::format("{}###key0", off).c_str(), currentKey == 0)) key = 0;
                for (const auto candidate : shortcutPickerOrder) {
                    if (!MapVirtualKeyW(WindowsScanCode(candidate), MAPVK_VSC_TO_VK_EX)) continue;
                    const KeyLabel option(candidate, lang);
                    if (option.name.empty()) continue;
                    if (DrawComboOption(std::format("{}###key{}", option.name, candidate).c_str(),
                            currentKey == static_cast<int>(candidate))) {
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

        void Rows::DrawCheck(TextKey key, const char* id, bool& value) const
        {
            using MenuLayout::CheckboxLabel;
            const auto* label = lang_(key);
            const auto form = fontSize && frameHeight && calcTextSize && contentAvailable
                ? MenuLayout::PlanCheckboxLabel(AvailableWidth(), fontSize(), frameHeight(), TextWidth(label),
                    itemClicked && textWrapped && sameLine)
                : CheckboxLabel::native;
            if (form == CheckboxLabel::native) {
                SquareCheckbox(lang_.Widget(key, id).c_str(), &value);
                return;
            }

            bool labelClicked = false;
            if (form == CheckboxLabel::stacked) {
                Paragraph(label);
                labelClicked = itemClicked(0);
            }
            const auto hidden = std::string("###") + id;
            const bool boxChanged = SquareCheckbox(hidden.c_str(), &value);
            if (form == CheckboxLabel::wrapped) {
                sameLine(0.0F, fontSize() * 0.45F);
                if (alignTextToFrame) alignTextToFrame();
                Paragraph(label);
                labelClicked = itemClicked(0);
            }
            if (!boxChanged && labelClicked) value = !value;
        }

        void Rows::Check(TextKey key, const char* id, bool Settings::* member) const
        {
            EditSetting(member, [&](bool& value) { DrawCheck(key, id, value); });
        }

        void KeySetting(const char* label, int Settings::* member, MenuLanguage lang, const char* disabled,
                        const char* inherited = nullptr)
        {
            EditSetting(member, [&](int& value) {
                KeyPicker(label, value, lang, disabled, inherited, member == &Settings::reset);
            });
        }

        template<class T, std::size_t N>
        void ChooseSetting(const char* label, T Settings::* member, const std::array<T, N>& choices,
                           const std::array<const char*, N>& names)
        {
            EditSetting(member, [&](T& value) {
                const auto selected = std::find(choices.begin(), choices.end(), value);
                const auto selectedIndex = selected == choices.end()
                    ? 0U : static_cast<std::size_t>(selected - choices.begin());
                if (!beginCombo(label, names[selectedIndex], 0)) return;
                const EndScope combo{endCombo};
                for (std::size_t index = 0; index < N; ++index) {
                    if (DrawComboOption(std::format("{}###option{}", names[index], index).c_str(),
                            selected != choices.end() && index == selectedIndex)) {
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
                const ScopedMenuStyle style;
                const auto line = [](const std::string& value) { Paragraph(value.c_str()); };
                const auto scale = [&lang](std::optional<double> value) {
                    return value ? std::format("{:.2f}×", *value) : std::string(lang(TextKey::common_unknown));
                };

                AccentHeading(lang(TextKey::menu_targets_live), true);
                Paragraph(BackendDescription(view.backend, lang));
                const auto current = lang.language.Format(TextKey::menu_diag_value, {
                    view.gtsReference ? lang(TextKey::menu_targets_native_scale) : lang(TextKey::menu_targets_current_scale),
                    scale(view.actual)});
                if (view.personalMaximum) {
                    ReadoutPair(current, lang.language.Format(TextKey::menu_diag_value, {
                        view.gtsReference ? lang(TextKey::menu_targets_gts_reference_limit) : lang(TextKey::menu_targets_gts_personal_limit),
                        scale(view.personalMaximum)}));
                } else {
                    line(current);
                }
                line(lang.language.Format(TextKey::menu_diag_range, {scale(view.minimum), scale(view.effectiveMaximum)}));
                if (view.readbackBlocked) {
                    StatusLine(lang(TextKey::menu_targets_gts_readback), statusWarning);
                }
                if (view.nativeBlocked) {
                    StatusLine(lang(TextKey::menu_targets_native_readback), statusWarning);
                } else if (view.needsModel) {
                    Paragraph(lang(TextKey::menu_targets_waiting_model));
                }

                AccentHeading(lang(TextKey::menu_targets_bound_actor), true);
                const auto& selected = view.selection;
                if (selected.bound) {
                    const auto identity = lang.language.Format(TextKey::menu_diag_actor, {
                        view.targetName.empty() ? lang(TextKey::menu_targets_identity_unavailable) : view.targetName.c_str(),
                        std::format("{:08X}", selected.bound)});
                    const char* sex = view.sex == Sex::female ? lang(TextKey::menu_targets_female)
                        : view.sex == Sex::male ? lang(TextKey::menu_targets_male) : lang(TextKey::menu_targets_sex_unknown);
                    ReadoutPair(identity, lang.language.Format(TextKey::menu_diag_actor_state, {
                        sex, view.loaded ? lang(TextKey::menu_targets_loaded) : lang(TextKey::menu_targets_unloaded),
                        view.targetScene ? (view.sameScene ? lang(TextKey::menu_targets_same_scene) : lang(TextKey::menu_targets_other_scene))
                                         : lang(TextKey::menu_targets_scene_unknown)}));
                    const auto* skeleton = view.humanoidSkeleton == true ? lang(TextKey::menu_targets_humanoid)
                        : view.humanoidSkeleton == false ? lang(TextKey::menu_targets_non_humanoid)
                        : lang(TextKey::menu_targets_skeleton_unknown);
                    if (view.targetScene) {
                        ReadoutPair(skeleton, lang.language.Format(TextKey::menu_diag_value, {
                            lang(TextKey::menu_targets_scene), std::format("{:08X}", view.targetScene)}));
                    } else {
                        Paragraph(skeleton);
                    }
                    if (view.staged) {
                        Paragraph(lang(TextKey::menu_targets_restore_wait));
                    } else if (view.loaded && !view.alive) {
                        StatusLine(lang(TextKey::menu_targets_ineligible), statusWarning);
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
                    Paragraph(lang(TextKey::menu_targets_unbound));
                }

                AccentHeading(lang(TextKey::menu_targets_bind_release), true);
                if (confirmation && CheckTargetRequest(*confirmation, selected) != TargetActionResult::ready) {
                    confirmation.reset();
                    outcome = TargetActionResult::changed;
                }
                if (!selected.available) {
                    Paragraph(lang(TextKey::menu_targets_open_hud));
                    return;
                }
                if (outcome == TargetActionResult::waiting) {
                    Paragraph(lang(TextKey::menu_targets_waiting));
                    return;
                }
                if (!confirmation) {
                    if (outcome == TargetActionResult::applied) StatusLine(lang(TextKey::menu_targets_applied), statusSuccess);
                    if (outcome == TargetActionResult::unavailable) StatusLine(lang(TextKey::menu_targets_unavailable), statusWarning);
                    if (outcome == TargetActionResult::changed) StatusLine(lang(TextKey::menu_targets_changed), statusWarning);
                    if (outcome == TargetActionResult::failed) StatusLine(lang(TextKey::menu_targets_failed), statusFailure);

                    const auto choose = [&](TargetAction action, const char* label, const char* help) {
                        const auto target = TargetFor(action, selected);
                        if (!target || confirmation) return;
                        const auto helpRow = PagePair(label, lang(TextKey::common_help), 1.25F);
                        if (PageAction(label)) {
                            confirmation = TargetRequest{action, selected.epoch, selected.bound, target};
                        }
                        if (helpRow.beside && isItemHovered && endTooltip && (beginTooltip || beginItemTooltip)) {
                            Help(lang, help);
                        } else {
                            Note(help);
                        }
                    };
                    choose(TargetAction::bindPlayer, lang.Widget(TextKey::menu_bind_player, "bindPlayer").c_str(),
                           lang(TextKey::menu_targets_bind_player_help));
                    if (selected.console) {
                        line(lang.language.Format(TextKey::menu_diag_console, {view.consoleName, std::format("{:08X}", selected.console)}));
                        choose(TargetAction::bindConsole, lang.Widget(TextKey::menu_bind_console, "bindConsole").c_str(),
                               lang(TextKey::menu_targets_bind_console_help));
                    } else {
                        Paragraph(lang(TextKey::menu_targets_console_unavailable));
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
                const auto confirm = lang.Widget(TextKey::menu_target_confirm, "targetConfirm");
                const auto cancel = lang.Widget(TextKey::menu_target_cancel, "targetCancel");
                const auto actions = PagePair(confirm.c_str(), cancel.c_str(), 2.0F);
                if (PageAction(confirm.c_str())) {
                    confirmation.reset();
                    SetTargetMenuResult(request.epoch, TargetActionResult::waiting);
                    if (!submitTargetRequest(request)) {
                        SetTargetMenuResult(request.epoch, TargetActionResult::failed);
                    }
                } else {
                    if (actions.beside) sameLine(0.0F, actions.gap);
                    if (PageAction(cancel.c_str())) {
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
            const Rows rows(lang, {TextKey::menu_language, TextKey::menu_length_unit, TextKey::menu_time_format,
                TextKey::menu_hud_scale, TextKey::menu_hud_corner, TextKey::menu_margin_x, TextKey::menu_margin_y,
                TextKey::menu_comparison_mode, TextKey::menu_max_hz});
            AccentHeading(lang(TextKey::menu_format_heading));
            rows.Draw(TextKey::menu_language, "language", [&](const char* label) {
                EditSetting(&Settings::language, [&](std::string& id) {
                    const auto& current = catalog->Find(id);
                    if (!beginCombo(label, current.Name().c_str(), 0)) return;
                    const EndScope combo{endCombo};
                    std::size_t row = 0;
                    for (const auto& option : catalog->Choices()) {
                        const auto optionLabel = std::format("{}###languageOption{}", option.Name(), row++);
                        if (DrawComboOption(optionLabel.c_str(), &option == &current)) id = option.Id();
                    }
                });
            });
            rows.Draw(TextKey::menu_length_unit, "lengthUnit", [&](const char* label) {
                ChooseSetting(label, &Settings::lengthUnit, std::array{LengthUnit::metric, LengthUnit::imperial},
                    std::array{lang(TextKey::menu_unit_metric), lang(TextKey::menu_unit_imperial)});
            });
            rows.Draw(TextKey::menu_time_format, "timeFormat", [&](const char* label) {
                ChooseSetting(label, &Settings::timeFormat, std::array{TimeFormat::twelveHour, TimeFormat::twentyFourHour},
                    std::array{lang(TextKey::menu_time_12hour), lang(TextKey::menu_time_24hour)});
            });

            if (Section(lang, TextKey::menu_hud_heading, "v2Hud")) {
                rows.Draw(TextKey::menu_hud_scale, "hudScale", [](const char* label) {
                    SliderSetting<&Settings::hudScale>(label, 50, 200, "%d%%", 10);
                });
                rows.Draw(TextKey::menu_hud_corner, "hudCorner", [&](const char* label) {
                    ChooseSetting(label, &Settings::hudCorner, std::array{0, 1, 2, 3},
                        std::array{lang(TextKey::menu_corner_bottom_right), lang(TextKey::menu_corner_bottom_left),
                            lang(TextKey::menu_corner_top_right), lang(TextKey::menu_corner_top_left)});
                });
                rows.Draw(TextKey::menu_margin_x, "marginX", [](const char* label) {
                    IntegerSetting<&Settings::marginX>(label, 1, 5);
                });
                rows.Draw(TextKey::menu_margin_y, "marginY", [](const char* label) {
                    IntegerSetting<&Settings::marginY>(label, 1, 5);
                });
            }

            AccentHeading(lang(TextKey::menu_comparison_heading));
            rows.Draw(TextKey::menu_comparison_mode, "playerComparison", [&](const char* label) {
                ChooseSetting(label, &Settings::playerComparison, std::array{false, true},
                    std::array{lang(TextKey::menu_comparison_default), lang(TextKey::menu_comparison_player)});
            }, "##playerComparison");

            if (Section(lang, TextKey::menu_handset_heading, "v2Handset")) {
                rows.Check(TextKey::menu_dynamic_screen, "dynamicScreen", &Settings::dynamicScreen);
                if (Draft().dynamicScreen) {
                    rows.Draw(TextKey::menu_max_hz, "maxHz", [](const char* label) {
                        SliderSetting<&Settings::dynamicScreenMaxHz>(label, 1, 60, "%d Hz", 5);
                    });
                }
                rows.Check(TextKey::menu_unequipped_hud, "unequippedHUD", &Settings::allowUnequippedHUD);
            }
        }

        void DrawControls(MenuLanguage lang, GtsRuntimeStatus)
        {
            const Rows rows(lang, {TextKey::menu_toggle_hud, TextKey::menu_bind_target, TextKey::menu_reset_size,
                TextKey::menu_grow, TextKey::menu_shrink, TextKey::menu_release_target, TextKey::menu_cycle_step,
                TextKey::menu_hold_delay, TextKey::menu_repeat_interval});
            const auto* disabled = lang(TextKey::menu_shortcut_disabled);
            const auto keyRow = [&](TextKey key, const char* id, int Settings::* member) {
                rows.Draw(key, id, [&](const char* label) { KeySetting(label, member, lang, disabled); });
            };
            AccentHeading(lang(TextKey::menu_shortcut_heading));
            rows.Draw(TextKey::menu_toggle_hud, "toggleHUD", [&](const char* label) {
                KeySetting(label, &Settings::toggle, lang, lang(TextKey::menu_shortcut_power_only),
                    Draft().allowUnequippedHUD ? lang(TextKey::menu_shortcut_default_f6) : nullptr);
            });
            keyRow(TextKey::menu_bind_target, "bindTarget", &Settings::bind);
            keyRow(TextKey::menu_reset_size, "resetSize", &Settings::reset);

            if (Section(lang, TextKey::menu_scaling_shortcut_heading, "v2ScalingKeys")) {
                keyRow(TextKey::menu_grow, "grow", &Settings::grow);
                keyRow(TextKey::menu_shrink, "shrink", &Settings::shrink);
                keyRow(TextKey::menu_release_target, "releaseTarget", &Settings::stepDown);
                keyRow(TextKey::menu_cycle_step, "cycleStep", &Settings::stepUp);
            }

            if (Section(lang, TextKey::menu_input_heading, "v2Input")) {
                rows.Check(TextKey::menu_wheel, "wheel", &Settings::wheel);
                rows.Check(TextKey::menu_arrows, "arrows", &Settings::arrows);
                rows.Draw(TextKey::menu_hold_delay, "holdDelay", [](const char* label) {
                    NumberSetting<&Settings::delay>(label, .05, .1, "%.3f");
                });
                rows.Draw(TextKey::menu_repeat_interval, "repeatInterval", [](const char* label) {
                    NumberSetting<&Settings::interval>(label, .01, .1, "%.3f");
                });
            }
        }

        void DrawScaling(MenuLanguage lang, GtsRuntimeStatus)
        {
            const Rows rows(lang, {TextKey::menu_scale_mode, TextKey::menu_scale_rate, TextKey::menu_default_step,
                TextKey::menu_reset_mode, TextKey::menu_maximum_scale, TextKey::menu_minimum_scale});
            AccentHeading(lang(TextKey::menu_scale_heading));
            rows.Draw(TextKey::menu_scale_mode, "scaleMode", [&](const char* label) {
                ChooseSetting(label, &Settings::mode,
                    std::array{ScaleMode::smooth, ScaleMode::delayed, ScaleMode::immediate},
                    std::array{lang(TextKey::menu_scale_smooth), lang(TextKey::menu_scale_delayed), lang(TextKey::menu_scale_instant)});
            });
            if (Draft().mode != ScaleMode::immediate) {
                rows.Draw(TextKey::menu_scale_rate, "scaleRate", [](const char* label) {
                    ScaleNumber<&Settings::rate>(label);
                });
            }
            rows.Draw(TextKey::menu_default_step, "defaultStep", [&](const char* label) {
                ChooseSetting(label, &Settings::defaultStep, std::array{0.01, 0.10, 1.00},
                    std::array{lang(TextKey::menu_step_small), lang(TextKey::menu_step_medium), lang(TextKey::menu_step_large)});
            });
            rows.Draw(TextKey::menu_reset_mode, "resetMode", [&](const char* label) {
                ChooseSetting(label, &Settings::overallOneReset, std::array{false, true},
                    std::array{lang(TextKey::menu_reset_natural), lang(TextKey::menu_reset_one)});
            });

            if (Section(lang, TextKey::menu_safety_heading, "v2Bounds")) {
                rows.Draw(TextKey::menu_maximum_scale, "maximumScale", [](const char* label) {
                    ScaleNumber<&Settings::maximum>(label);
                });
                rows.Draw(TextKey::menu_minimum_scale, "minimumScale", [](const char* label) {
                    ScaleNumber<&Settings::minimum>(label);
                });
            }

            if (Section(lang, TextKey::menu_backend_override_heading, "v2Backend")) {
                if (nativeLocked) {
                    if (beginDisabled && endDisabled) {
                        beginDisabled(true);
                        const EndScope disabled{endDisabled};
                        bool forcedChecked = true;
                        rows.DrawCheck(TextKey::menu_force_vanilla, "forceVanilla", forcedChecked);
                    } else {
                        Paragraph(lang(TextKey::menu_force_vanilla_checked));
                    }
                } else {
                    rows.Check(TextKey::menu_force_vanilla, "forceVanilla", &Settings::forceNative);
                }
                rows.Check(TextKey::menu_only_female_growth, "onlyFemaleGrowth", &Settings::onlyFemaleGrowth);
            }
        }

        void DrawAdvanced(MenuLanguage lang, GtsRuntimeStatus gtsStatus)
        {
            const Rows rows(lang, {});
            AccentHeading(lang(TextKey::menu_diagnostics), true);
            switch (gtsStatus.availability) {
            case GtsAvailability::compatible:
                StatusLine(lang(TextKey::menu_gts_connected), statusSuccess);
                break;
            case GtsAvailability::incompatible:
                StatusLine(lang(TextKey::menu_gts_incompatible), statusWarning);
                break;
            case GtsAvailability::absent:
                Paragraph(lang(TextKey::menu_gts_absent));
                break;
            }
            if (gtsStatus.dllLoaded || gtsStatus.espLoaded) {
                const auto* loaded = lang(TextKey::menu_gts_loaded);
                const auto* missing = lang(TextKey::menu_gts_not_loaded);
                Note(lang.language.Format(TextKey::menu_gts_load_state,
                    {gtsStatus.dllLoaded ? loaded : missing, gtsStatus.espLoaded ? loaded : missing}).c_str());
            }

            if (Section(lang, TextKey::menu_logging_heading, "v4Logging")) {
                rows.Check(TextKey::menu_verbose, "verbose", &Settings::verbose);
                Note(lang(TextKey::menu_verbose_help));
            }

            if (Section(lang, TextKey::menu_configuration_heading, "v4Configuration")) {
                rows.Check(TextKey::menu_auto_save, "autoSave", &Settings::autoSave);
                Note(lang(TextKey::menu_auto_save_help));
                if (PageAction(lang.Widget(TextKey::menu_reset_defaults, "resetDefaults").c_str())) {
                    draftStore.RequestDefaults();
                }
                Note(lang(TextKey::menu_reset_defaults_help));
            }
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
            const ScopedMenuStyle style;
            const MenuLanguage lang{catalog->Find(Draft().language)};
            const auto save = lang.Widget(TextKey::menu_save_settings, "saveSettings");
            const auto* saved = lang(TextKey::menu_settings_saved);
            const bool showSaved = !draftStore.Dirty() && SaveClock::now() < savedUntil;
            const bool shareStatusLine = showSaved && FitsOnOneLine(save.c_str(), saved);
            const bool manualSave = button(save.c_str());
            if (showSaved) {
                if (shareStatusLine) sameLine(0.0F, -1.0F);
                ColoredText({0.35F, 0.88F, 0.47F, 1.0F}, saved);
            }
            if (editIssue.error != SettingsError::none) {
                Paragraph(ValidationMessage(editIssue, lang));
            }
            if (saveFailed) {
                Paragraph(lang(TextKey::menu_settings_write_failed));
            }
            if (separator) separator();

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
        contentAvailable = Export<decltype(contentAvailable)>(module, "igGetContentRegionAvail");
        calcTextSize = Export<decltype(calcTextSize)>(module, "igCalcTextSize");
        alignTextToFrame = Export<decltype(alignTextToFrame)>(module, "igAlignTextToFramePadding");
        itemClicked = Export<decltype(itemClicked)>(module, "igIsItemClicked");
        pushItemWidth = Export<decltype(pushItemWidth)>(module, "igPushItemWidth");
        popItemWidth = Export<decltype(popItemWidth)>(module, "igPopItemWidth");
        pushStyleColor = Export<decltype(pushStyleColor)>(module, "igPushStyleColor_Vec4");
        popStyleColor = Export<decltype(popStyleColor)>(module, "igPopStyleColor");
        styleColorName = Export<decltype(styleColorName)>(module, "igGetStyleColorName");
        pushStyleVarFloat = Export<decltype(pushStyleVarFloat)>(module, "igPushStyleVar_Float");
        pushStyleVarVec2 = Export<decltype(pushStyleVarVec2)>(module, "igPushStyleVar_Vec2");
        popStyleVar = Export<decltype(popStyleVar)>(module, "igPopStyleVar");
        dummy = Export<decltype(dummy)>(module, "igDummy");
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
        pageButton = Export<decltype(pageButton)>(module, "igButton");
        beginCombo = Export<decltype(beginCombo)>(module, "igBeginCombo");
        endCombo = Export<decltype(endCombo)>(module, "igEndCombo");
        selectable = Export<decltype(selectable)>(module, "igSelectable_Bool");
        comboFocus = {Export<decltype(comboFocus.setDefaultFocus)>(module, "igSetItemDefaultFocus"),
            Export<decltype(comboFocus.isAppearing)>(module, "igIsWindowAppearing"),
            Export<decltype(comboFocus.scrollHereY)>(module, "igSetScrollHereY")};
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
        const std::string section{"Scaler Phone/"};
        sidebarLabels = {section + lang(TextKey::menu_sidebar_settings), section + lang(TextKey::menu_sidebar_targets)};
        add(sidebarLabels[0].c_str(), DrawSettings);
        add(sidebarLabels[1].c_str(), DrawTargets);
        spdlog::info("ScalerPhone settings page registered");
        return true;
    }
}
