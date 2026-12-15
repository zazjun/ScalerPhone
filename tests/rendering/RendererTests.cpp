#include "ScreenFrame.h"
#include "ScreenPresentation.h"
#include "ScreenSession.h"
#include "ScreenWorker.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <dwrite.h>
#include <wrl/client.h>
// Windows compatibility macros conflict with the existing test variable names.
#undef near
#undef small

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <thread>

namespace
{
    using namespace ScalerPhone;
    using namespace Screen;
    using namespace std::chrono_literals;

    void Verify(bool condition, const char* message)
    {
        if (!condition) throw std::runtime_error(message);
    }

    void VerifyScreenSessions()
    {
        using C = Content;
        ScreenSession session;
        Verify(!session.Invalidate() && !session.Present(C::hold), "inactive screen cannot hold stale content");
        Verify(session.Present(C::preview), "equipped screen did not start the preview");
        const auto generation = session.Generation();
        Verify(session.Present(C::live) && !session.Present(C::live), "live intent did not change exactly once");
        Verify(!session.AcceptsFrame(generation, C::preview) && !session.RestorePending(generation, true),
            "preview to live must reject stale pixels while retaining the original backup");
        Verify(session.Present(C::paused) && session.AcceptsFrame(generation, C::paused) &&
            !session.RestorePending(generation, true), "pause must work even before first live upload");
        const auto pauseRevision = session.Revision();
        Verify(session.Present(C::live) && session.Revision() != pauseRevision, "resume must fence prior work");
        Verify(session.Present(C::hold) && !session.AcceptsFrame(generation, C::hold) &&
            !session.RestorePending(generation, true), "sheathing holds the last upload without accepting new frames");
        Verify(session.Present(C::live) && !session.RestorePending(generation, true),
            "rapid redraw must keep the capture and get fresh live pixels");
        Verify(session.Present(C::hold) && session.Present(C::preview) && !session.RestorePending(generation, true),
            "only after sheathing finishes can the localized preview replace the held frame");
        Verify(session.Invalidate() && session.RestorePending(generation, true), "equipment loss must restore original mips");
        Verify(session.Present(C::live) && !session.AcceptsFrame(generation, C::live) &&
            !session.Degrade(generation), "work from an old equipment generation affected the new phone");
        const auto current = session.Generation();
        Verify(session.Degrade(current) && session.RestorePending(current, true) && !session.Present(C::live),
            "failed session must retire without an implicit draw retry");
        Verify(session.Present(C::live, true), "explicit reopen could not recover from a degraded session");

        Verify(HandsetContent(true, false, false, false, true) == C::preview, "sheathed phone should use preview");
        Verify(HandsetContent(true, true, false, true, true) == C::live, "drawn and armed phone should be live");
        Verify(HandsetContent(true, true, false, true, false) == C::paused, "menu/focus loss should pause the phone");
        Verify(HandsetContent(true, false, true, false, true) == C::hold, "logical close must preserve sheathing pixels");
        Verify(HandsetContent(false, false, true, false, false) == C::inactive, "unload must win over hold");
        std::cout << "PASS preview, live, pause, sheathing, rapid redraw and equipment generations\n";
    }

    const Language& OfficialLanguage(bool english)
    {
        static const LanguageCatalog catalog(SCALER_TEST_LANGUAGES);
        return catalog.Find(english ? "en" : "zh-CN");
    }

    void VerifyPreview(const std::filesystem::path& output)
    {
        ScreenRenderer renderer(SCALER_TEST_PREVIEW_ART);
        HudSnapshot snapshot{};
        snapshot.screenPreview = true;
        snapshot.english = OfficialLanguage(true);
        const auto english = renderer.Draw(snapshot, redesignSize);
        snapshot.english = OfficialLanguage(false);
        const auto chinese = renderer.Draw(snapshot, redesignSize);
        Verify(english != chinese, "localized preview did not change pixels");
        Verify(english[650 * 512 + 156] == chinese[650 * 512 + 156] &&
            english[660 * 512 + 155] == chinese[660 * 512 + 155], "language replaced silhouette artwork");
        snapshot.english = OfficialLanguage(true);
        Verify(renderer.Draw(snapshot, redesignSize) == english, "preview did not switch back to English");
        snapshot.timeFormat = TimeFormat::twentyFourHour;
        Verify(renderer.Draw(snapshot, redesignSize) == english, "preview clock must be fixed");
        Verify(BuildMipChain(english, redesignSize).size() == 11, "localized preview lacks full mip chain");
        SaveBitmap(output / "ScreenPreviewEnglish.bmp", english, redesignSize);
        SaveBitmap(output / "ScreenPreviewChinese.bmp", chinese, redesignSize);
        std::cout << "PASS localized preview, shared artwork and full mip chain\n";
    }

    HudSnapshot Pink()
    {
        HudSnapshot sample{};
        sample.name = "霜雪";
        sample.english = OfficialLanguage(false);
        sample.sex = Sex::female;
        sample.actual = 2.0;
        sample.estimatedHeightMeters = 3.64;
        sample.requested = 2.1;
        sample.effectiveLimit = 10.0;
        sample.step = 0.1;
        sample.canGrow = {true, true};
        sample.gameMinutes = 675;
        sample.feedback = 1;
        sample.feedbackAgeMs = 20;
        return sample;
    }

    std::string Utf8(std::wstring_view text)
    {
        if (text.empty()) return {};
        const auto length = static_cast<int>(text.size());
        const int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, nullptr, 0, nullptr, nullptr);
        Verify(count > 0, "invalid renderer text");
        std::string result(static_cast<std::size_t>(count), '\0');
        Verify(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, result.data(), count,
            nullptr, nullptr) == count, "UTF-8 encoding failed");
        return result;
    }

    void VerifyLengthPresentation()
    {
        std::ifstream cases(SCALER_TEST_LENGTH_CASES);
        std::string row;
        Verify(static_cast<bool>(std::getline(cases, row)) && row == "meters\tmetric\timperial", "missing shared length fixture");
        auto sample = Pink();
        sample.gts = true;
        sample.english = OfficialLanguage(true);
        auto expectedBadges = PresentScreen(sample);
        int count{};
        while (std::getline(cases, row)) {
            std::istringstream fields(row);
            std::string input, metric, imperial;
            std::getline(fields, input, '\t');
            std::getline(fields, metric, '\t');
            std::getline(fields, imperial);
            std::optional<double> meters;
            if (input != "missing") {
                if (input == "NaN") meters = std::numeric_limits<double>::quiet_NaN();
                else if (input == "Infinity") meters = std::numeric_limits<double>::infinity();
                else if (input == "-Infinity") meters = -std::numeric_limits<double>::infinity();
                else {
                    double value{};
                    const auto end = input.data() + input.size();
                    const auto parsed = std::from_chars(input.data(), end, value);
                    Verify(parsed.ptr == end && parsed.ec == std::errc{}, "invalid shared length vector");
                    meters = value;
                }
            }
            for (const auto unit : {LengthUnit::metric, LengthUnit::imperial}) {
                const auto& expected = unit == LengthUnit::metric ? metric : imperial;
                sample.estimatedHeightMeters = {meters, unit};
                const auto height = Utf8(FormatLength(meters, unit));
                if (height != expected) {
                    throw std::runtime_error(std::format("length {} (unit {}) expected [{}], got [{}]",
                        input, static_cast<int>(unit), expected, height));
                }
                const auto view = PresentScreen(sample);
                Verify(Utf8(view.height) == (expected.empty() ? "" : "≈ " + expected), "rendered height differs from shared fixture");
                Verify(view.readout == expectedBadges.readout && view.step == expectedBadges.step
                    && view.goal == expectedBadges.goal && view.primaryLimit == expectedBadges.primaryLimit,
                    "length unit modified a dimensionless badge");
            }
            ++count;
        }
        Verify(count > 0, "no shared length vectors");
        std::cout << "PASS " << count << " shared length vectors in both units\n";
    }

    void VerifyImperialGlyphs()
    {
        using Microsoft::WRL::ComPtr;
        ComPtr<IDWriteFactory> factory;
        ComPtr<IDWriteFontCollection> fonts;
        ComPtr<IDWriteFontFamily> family;
        ComPtr<IDWriteFont> font;
        ComPtr<IDWriteFontFace> face;
        UINT32 index{};
        BOOL exists{};
        Verify(SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                   reinterpret_cast<IUnknown**>(factory.GetAddressOf())))
            && SUCCEEDED(factory->GetSystemFontCollection(fonts.GetAddressOf()))
            && SUCCEEDED(fonts->FindFamilyName(L"Segoe UI", &index, &exists)) && exists
            && SUCCEEDED(fonts->GetFontFamily(index, family.GetAddressOf()))
            && SUCCEEDED(family->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_EXTRA_BOLD, DWRITE_FONT_STRETCH_NORMAL,
                   DWRITE_FONT_STYLE_NORMAL, font.GetAddressOf()))
            && SUCCEEDED(font->CreateFontFace(face.GetAddressOf())), "Segoe UI height face not available");
        const UINT32 codePoints[]{0x2032, 0x2033};
        UINT16 glyphs[std::size(codePoints)]{};
        Verify(SUCCEEDED(face->GetGlyphIndices(codePoints, static_cast<UINT32>(std::size(codePoints)), glyphs))
            && glyphs[0] != 0 && glyphs[1] != 0 && glyphs[0] != glyphs[1], "Segoe UI lacks distinct prime glyphs");
    }

    void VerifyPresentation()
    {
        struct Case { double ratio, target, comparison, targetShift, comparisonShift; };
        const std::array cases{
            Case{1.0, 200, 200, 0, 0},
            Case{2.0, 200, 100, 18.061800, 0},
            Case{0.5, 100, 200, 0, -18.061800},
            Case{10.0, 200, 20, 60, 0},
            Case{0.1, 20, 200, 0, -60},
            Case{25.0, 200, 8, 60, 0},
            Case{0.02, 4, 200, 0, -60}
        };
        const auto near = [](double lhs, double rhs) { return std::abs(lhs - rhs) < 0.00001; };
        for (const auto& expected : cases) {
            const auto layout = LayoutFigures(expected.ratio, 230, 230, 10);
            Verify(near(layout.target, expected.target) && near(layout.comparison, expected.comparison)
                && near(layout.targetWidth, expected.target * 0.55) && near(layout.comparisonWidth, expected.comparison * 0.55)
                && near(layout.targetShift, expected.targetShift) && near(layout.comparisonShift, expected.comparisonShift),
                "silhouette layout differs from PhonePresentation.js");
        }
        Verify(LayoutFigures(2, 6, 20, 10).target == 0 && LayoutFigures(2, 230, 100, 10).target == 100,
            "figure constraints lost the gap clamp or height limit");
        Verify(CaptionCenter(230, 300, 55, 0) == 115 && CaptionCenter(230, 20, 225, 15) == 220,
            "label escaped its stage");
        Verify(Compact(0.009) == L"9.00e-3" && Compact(0.01) == L"0.01" && Compact(1.125) == L"1.13"
            && Compact(2.675) == L"2.67" && Compact(999.0) == L"999.00" && Compact(1005.0) == L"1.01e+3",
            "compact number formatting differs from JS");
        Verify(FormatLength(0.005, LengthUnit::metric) == L"5.0 mm" && FormatLength(0.01, LengthUnit::metric) == L"0.01 m" && FormatLength(10, LengthUnit::metric) == L"10.0 m"
            && FormatLength(100.5, LengthUnit::metric) == L"101 m" && FormatLength(1000, LengthUnit::metric) == L"1.00 km" && FormatLength(10000, LengthUnit::metric) == L"10.0 km"
            && FormatLength(1e6, LengthUnit::metric) == L"1.00e+3 km", "height units differ from JS");
        using T = TimeFormat;
        Verify(FormatGameClock(0, T::twelveHour) == "12:00 AM" &&
            FormatGameClock(540, T::twelveHour) == "9:00 AM" &&
            FormatGameClock(720, T::twelveHour) == "12:00 PM" &&
            FormatGameClock(925, T::twelveHour) == "3:25 PM" &&
            FormatGameClock(1439, T::twelveHour) == "11:59 PM" &&
            FormatGameClock(0, T::twentyFourHour) == "00:00" &&
            FormatGameClock(540, T::twentyFourHour) == "09:00" &&
            FormatGameClock(925, T::twentyFourHour) == "15:25" &&
            FormatGameClock(1439, T::twentyFourHour) == "23:59" &&
            FormatGameClock(1440, T::twelveHour) == "--:--" &&
            FormatGameClock({}, T::twelveHour) == "--:--", "shared game clock formats and bounds");
        HudSnapshot clock;
        clock.gameMinutes = 925;
        clock.timeFormat = T::twentyFourHour;
        Verify(PresentScreen(clock).clock == L"15:25", "physical clock did not follow 24-hour setting");
        Pixels colors{0xFF123456u, 0x7F9ABCDEu};
        SwapBgraToRgba(colors);
        Verify(colors == Pixels{0xFF563412u, 0x7FDEBC9Au}, "BGRA channel swap");

        auto sample = Pink();
        auto view = PresentScreen(sample);
        Verify(view.readout == L"2.00×" && view.height == L"约 3.64 m" && view.sexBadge == L"♀ 女性"
            && view.targetCaption == L"当前" && view.comparisonCaption == L"1.00×" && view.growActive
            && view.clock == L"11:15 AM" && view.appEdition == L"1.0.2", "active pink presentation");
        sample.gts = sample.awaitingSettle = true;
        sample.english = OfficialLanguage(true);
        sample.actual = 10.0;
        sample.personalLimit = 20.0;
        sample.sex = Sex::male;
        sample.canGrow.grow = false;
        view = PresentScreen(sample);
        Verify(view.primaryLimit == L"Limit 20.00×" && view.secondaryLimit == L"Effective 10.00×"
            && view.atLimit == L"At limit" && view.mode == L"Pending" && view.modeEmphasis && !view.growActive
            && view.sexBadge == L"♂ Male", "GTS limit and pending badges");
        sample.gts = false;
        sample.actual = 1.23;
        for (const bool english : {false, true}) {
            sample.english = OfficialLanguage(english);
            sample.gtsReference = true;
            sample.personalLimit = 1.65;
            const auto* scale = english ? L"Scale 1.23×" : L"缩放 1.23×";
            view = PresentScreen(sample);
            Verify(view.primaryLimit == scale && view.secondaryLimit == (english ? L"Limit 1.65×" : L"上限 1.65×"),
                "native scale and known personal limit");
            sample.personalLimit.reset();
            view = PresentScreen(sample);
            Verify(view.primaryLimit == scale && view.secondaryLimit == (english ? L"Limit Unknown" : L"上限 未知"),
                "native scale and unknown personal limit");
            sample.gtsReference = false;
            sample.personalLimit = 1.65;
            view = PresentScreen(sample);
            Verify(view.primaryLimit == scale && view.secondaryLimit.empty(), "native scale without a reference pill");
        }
        sample.personalLimit.reset();
        sample.gtsReference = sample.backendFallback = sample.writesBlocked = true;
        view = PresentScreen(sample);
        Verify(view.primaryLimit == L"Scale 1.23×" && view.secondaryLimit == L"Limit Unknown"
            && view.writeStatus == L"Fallback · Writes off" && view.atLimit.empty() && view.shrinkDisabled,
            "fallback stop-write presentation");
        sample.paused = true;
        view = PresentScreen(sample);
        Verify(!view.active && view.primaryLimit.empty() && view.secondaryLimit.empty()
            && view.writeStatus.empty() && view.sexBadge.empty()
            && view.emptyHint == L"Resume gameplay to control", "paused presentation");
        sample = Pink();
        sample.actual = sample.backendTarget = 1.0885555;
        sample.requested = 1.2161195;
        sample.gts = sample.deferredScale = sample.awaitingSettle = true;
        view = PresentScreen(sample);
        Verify(view.ratio == *sample.actual && view.goal == L"\u76EE\u6807 1.22\u00D7",
            "handset must show the requested goal while held");
        sample.backendTarget = sample.requested;
        sample.requested.reset();
        sample.awaitingSettle = false;
        view = PresentScreen(sample);
        Verify(view.ratio == *sample.actual && view.goal == L"\u76EE\u6807 1.22\u00D7",
            "handset must retain the acknowledged goal while visual lags");
        sample = Pink();
        sample.requested = sample.actual;
        sample.feedback = 2;
        view = PresentScreen(sample);
        Verify(view.mode == L"重置体型" && view.modeEmphasis && view.goal == L"目标 2.00×",
            "reset emphasis or explicit goal missing");
        sample.immediate = sample.deferredScale = sample.gts = true;
        sample.feedback = 3;
        view = PresentScreen(sample);
        Verify(view.mode == L"即时目标" && view.stepEmphasis, "instant precedes delay; step should be emphasized");
        sample.feedbackAgeMs = 220;
        Verify(!PresentScreen(sample).stepEmphasis, "feedback did not expire at 220 ms");
    }

    void VerifyMipChainFidelity()
    {
        const auto verifyUniform = [](SurfaceSize size, std::uint32_t pixel, std::size_t expectedLevels) {
            const auto mips = BuildMipChain(Pixels(size.width * size.height, pixel), size);
            Verify(mips.size() == expectedLevels, "uniform color mip chain has the wrong level count");
            auto [width, height] = size;
            for (const auto& mip : mips) {
                Verify(mip.size() == width * height, "uniform color mip level has the wrong dimensions");
                Verify(std::all_of(mip.begin(), mip.end(), [pixel](auto value) { return value == pixel; }),
                    "uniform color changed during mip generation");
                width = std::max(1u, width / 2);
                height = std::max(1u, height / 2);
            }
        };
        verifyUniform(redesignSize, 0xFFC8C8C8u, 11);
        verifyUniform(redesignSize, 0xFFFFFFFFu, 11);
        verifyUniform({5, 3}, 0xFFF3E8DCu, 3);

        // Opaque BGRA words store red, green and blue in bits 16, 8 and 0.
        const auto averageRgb = [](const Pixels& mip) {
            std::array<double, 3> averages{};
            for (const auto pixel : mip) {
                averages[0] += (pixel >> 16) & 0xFFu;
                averages[1] += (pixel >> 8) & 0xFFu;
                averages[2] += pixel & 0xFFu;
            }
            for (auto& average : averages) average /= static_cast<double>(mip.size());
            return averages;
        };
        const auto mips = BuildMipChain(DrawScreen({}, redesignSize), redesignSize);
        Verify(mips.size() == 11 && mips.back().size() == 1, "neutral frame mip chain must reach 1x1");
        const auto base = averageRgb(mips.front());
        for (const auto& mip : mips) {
            const auto averages = averageRgb(mip);
            Verify(std::abs(averages[0] - base[0]) <= 2.0, "neutral frame mip red average drifted");
            Verify(std::abs(averages[1] - base[1]) <= 2.0, "neutral frame mip green average drifted");
            Verify(std::abs(averages[2] - base[2]) <= 2.0, "neutral frame mip blue average drifted");
        }
        std::cout << "PASS mip color fidelity\n";
    }

    void VerifyPlayerComparison()
    {
        auto sample = Pink();
        sample.playerComparison = true;
        sample.playerSex = Sex::female;
        struct Case { double actual, playerScale, target, comparison, targetShift, comparisonShift; };
        constexpr std::array cases{
            Case{2, 2, 200, 200, 0, 0},
            Case{2, 0.5, 200, 50, 36.123599, 0},
            Case{0.5, 2, 50, 200, 0, -36.123599},
            Case{20, 0.5, 200, 5, 60, 0},
            Case{0.5, 20, 5, 200, 0, -60}
        };
        const auto near = [](double actual, double expected) { return std::abs(actual - expected) < 0.00001; };
        for (const auto& expected : cases) {
            sample.actual = expected.actual;
            sample.playerComparisonScale = expected.playerScale;
            const auto layout = LayoutFigures(PresentScreen(sample).comparisonRatio, 230, 230, 10);
            Verify(near(layout.target, expected.target) && near(layout.comparison, expected.comparison)
                && near(layout.targetShift, expected.targetShift) && near(layout.comparisonShift, expected.comparisonShift),
                "player-relative geometry");
        }
        sample.actual = 2;
        sample.playerComparisonScale = 0;
        auto view = PresentScreen(sample);
        Verify(view.comparisonRatio == 2 && view.comparisonCaption == L"1.00×", "unavailable player scale uses the standard reference");
        sample.playerComparisonScale = 1.25;
        Verify(PresentScreen(sample).comparisonCaption == L"玩家 1.25×", "Chinese player caption");
        sample.english = OfficialLanguage(true);
        Verify(PresentScreen(sample).comparisonCaption == L"You 1.25×", "English player caption");
        sample.targetIsPlayer = true;
        for (const bool english : {false, true}) {
            sample.english = OfficialLanguage(english);
            for (const double actual : {0.5, 1.0, 2.0}) {
                sample.actual = actual;
                view = PresentScreen(sample);
                const auto self = LayoutFigures(view.comparisonRatio, 230, 230, 10);
                Verify(view.targetCaption == (english ? L"Target" : L"当前") && view.comparisonCaption == L"1.00×"
                    && near(self.target / self.comparison, actual), "self target uses the standard 1.00× comparison");
            }
        }
        sample.english = OfficialLanguage(false);
        sample.targetIsPlayer = false;
        sample.playerComparisonScale = 2;

        ScreenRenderer renderer;
        constexpr SurfaceSize size{272, 548};
        const auto purple = [](std::uint32_t pixel) {
            const auto red = (pixel >> 16) & 0xffu, green = (pixel >> 8) & 0xffu, blue = pixel & 0xffu;
            return red > green + 25 && blue > green + 25;
        };
        constexpr auto rightHead = 224 * size.width + 193;
        constexpr auto rightSkirt = 319 * size.width + 220;
        const auto feminine = renderer.Draw(sample, size);
        Verify(purple(feminine[rightHead]) && purple(feminine[rightSkirt]), "right figure is full-height, feminine and purple");
        sample.playerSex = Sex::unknown;
        const auto straight = renderer.Draw(sample, size);
        Verify(purple(straight[rightHead]) && !purple(straight[rightSkirt]), "unknown player sex uses the straight silhouette");
        sample.playerComparison = false;
        view = PresentScreen(sample);
        Verify(view.comparisonRatio == 2 && view.targetCaption == L"当前" && view.comparisonCaption == L"1.00×",
            "disabled player comparison restores neutral layout and captions");
        constexpr auto smallHead = 310 * size.width + 193;
        const auto neutral = renderer.Draw(sample, size);
        sample.playerComparison = true;
        sample.playerComparisonScale = 1;
        Verify(!purple(neutral[smallHead]) && purple(renderer.Draw(sample, size)[smallHead]), "only player mode uses the purple brush");
        sample.targetIsPlayer = true;
        sample.playerSex = Sex::female;
        Verify(renderer.Draw(sample, size) == neutral, "self target uses the standard gray figure, geometry, and captions");
    }

    void VerifyRenderer(const std::filesystem::path& directory)
    {
        auto pink = Pink();
        auto blue = pink;
        blue.name = "Whiterun Guard";
        blue.english = OfficialLanguage(true);
        blue.sex = Sex::male;
        blue.actual = 0.5;
        blue.estimatedHeightMeters = 0.91;
        blue.canGrow.grow = false;
        blue.feedback = -1;
        auto large = pink;
        large.actual = 10.0;
        auto small = blue;
        small.actual = 0.1;
        auto gts = pink;
        gts.gts = gts.awaitingSettle = true;
        gts.effectiveLimit = gts.actual;
        gts.personalLimit = 4.0;
        gts.canGrow.grow = false;
        auto fallback = gts;
        fallback.gts = false;
        fallback.gtsReference = fallback.backendFallback = fallback.writesBlocked = true;
        auto paused = pink;
        paused.paused = true;

        ScreenRenderer renderer;
        std::vector<Pixels> states;
        const auto render = [&](const HudSnapshot& sample, const char* name) {
            auto frame = renderer.Draw(sample, redesignSize);
            Verify(frame.size() == redesignSize.width * redesignSize.height
                && std::all_of(frame.begin(), frame.end(), [](auto pixel) { return (pixel >> 24) == 255; }),
                "rendered frame is not opaque BGRA");
            for (unsigned y = 120; y < 960; ++y) {
                const auto start = frame.begin() + y * redesignSize.width;
                Verify(std::find(start, start + redesignSize.width, 0xFFFFFFFFu) == start + redesignSize.width,
                    "pure white pixel in card");
            }
            Verify(std::find(states.begin(), states.end(), frame) == states.end(), "visual states were identical");
            SavePng(directory / name, frame, redesignSize);
            states.push_back(std::move(frame));
        };
        render(pink, "01_Female_Grow_ZH.png");
        render(blue, "02_Male_Shrink_EN.png");
        render(large, "03_Target_Centered.png");
        render(small, "04_Comparison_Centered.png");
        render(gts, "05_GTS_At_Limit.png");
        render(fallback, "06_Fallback_Writes_Off.png");
        render({}, "07_Unbound.png");
        render(paused, "08_Paused.png");
        const auto baseline = renderer.Draw(pink, baselineSize);
        SavePng(directory / "09_Baseline.png", baseline, baselineSize);
        Verify(renderer.Draw(pink, redesignSize) == states.front(), "size switch changed earlier renderer output");
        auto imperial = pink;
        imperial.estimatedHeightMeters.unit = LengthUnit::imperial;
        render(imperial, "10_Imperial.png");
        imperial.estimatedHeightMeters = std::numeric_limits<double>::max();
        render(imperial, "11_Imperial_Extreme.png");

        const auto start = ScreenWorker::Clock::now();
        constexpr int count = 20;
        for (int i = 0; i < count; ++i) {
            auto sample = pink;
            sample.actual = 1.2 + static_cast<double>(i) / 10;
            sample.requested = *sample.actual + 0.1;
            Verify(!renderer.Draw(sample, redesignSize).empty(), "benchmark produced empty frame");
        }
        const auto ms = std::chrono::duration<double, std::milli>(ScreenWorker::Clock::now() - start).count() / count;
        std::cout << "512x1024, 20 changing frames: " << ms << " ms/frame (target < 3 ms)\n";
    }

    std::shared_ptr<const ReadyFrame> Await(ScreenWorker& worker, std::uint64_t& sequence,
        ScreenWorker::Clock::time_point until)
    {
        do {
            if (auto frame = worker.AcquireLatest(sequence)) return frame;
            std::this_thread::sleep_for(1ms);
        } while (ScreenWorker::Clock::now() < until);
        return {};
    }

    void VerifyThirdPartyLanguage()
    {
        const auto directory = std::filesystem::temp_directory_path() /
            ("scalerphone-render-language-" + std::to_string(GetCurrentProcessId()));
        Verify(std::filesystem::create_directory(directory), "could not create renderer language fixture");
        struct Cleanup {
            std::filesystem::path directory;
            ~Cleanup() { std::error_code error; std::filesystem::remove_all(directory, error); }
        } cleanup{directory};
        std::string longText = "拡大 é Ω Ж ■ ";
        for (int i = 0; i < 1300; ++i) longText += "長";
        {
            std::ofstream language(directory / "ja-JP.ini", std::ios::binary);
            language << "[Language]\nName=日本語\n[Strings]\nhud_grow=" << longText
                << "\nhud_shrink=" << longText << "\nhud_target=" << longText
                << "\nhud_female=" << longText << "\nhud_resume_hint=" << longText
                << "\nhud_smooth=移動中\u2028複数行\nhud_limit={0} が上限\nhud_meters={0} メートル\n";
            Verify(static_cast<bool>(language), "could not write renderer language fixture");
        }
        const LanguageCatalog languages(directory);
        const auto& japanese = languages.Find("ja-JP");
        auto sample = Pink();
        sample.english = languages.Find("en");
        sample.gts = true;
        sample.feedback = 0;
        const auto now = ScreenWorker::Clock::now();
        ScreenWorker worker(1);
        worker.Start();
        std::uint64_t sequence{};
        worker.Submit(sample, baselineSize, now);
        const auto english = Await(worker, sequence, now + 2s);
        Verify(english != nullptr, "worker did not draw the original language");

        sample.english = japanese;
        const auto view = PresentScreen(sample);
        Verify(view.growLabel.starts_with(L"拡大 é Ω Ж ■ ") && view.growLabel.size() > 1024
            && view.primaryLimit == L"10.00× が上限" && view.height == L"≈ 3.64 メートル",
            "DirectWrite presentation did not receive the third-party Unicode strings");
        const auto change = ScreenWorker::Clock::now();
        worker.Submit(sample, baselineSize, change);
        const auto translated = Await(worker, sequence, change + 850ms);
        Verify(translated && translated->sessionEpoch == english->sessionEpoch
            && translated->mips.front() != english->mips.front() && translated->mips.front() == DrawScreen(sample, baselineSize)
            && !worker.Failed(), "language-only change was not drawn immediately within the existing session");

        sample.english = languages.Find("en");
        sample.estimatedHeightMeters.unit = LengthUnit::imperial;
        const auto combinedChange = ScreenWorker::Clock::now();
        worker.Submit(sample, baselineSize, combinedChange);
        const auto imperial = Await(worker, sequence, combinedChange + 850ms);
        Verify(imperial && imperial->sessionEpoch == english->sessionEpoch
            && imperial->mips.front() != translated->mips.front() && imperial->mips.front() == DrawScreen(sample, baselineSize)
            && !worker.Failed(), "combined language and unit change was not drawn within the existing session");

        HudSnapshot paused;
        paused.paused = true;
        paused.english = japanese;
        HudSnapshot refreshed = paused;
        refreshed.english = languages.Find("en");
        Verify(PresentScreen(paused).emptyHint.starts_with(L"拡大") &&
            PresentScreen(refreshed).emptyHint == L"Resume gameplay to control", "paused snapshots lost the captured catalog");
        Verify(DrawScreen(paused, redesignSize) != DrawScreen(refreshed, redesignSize), "paused Unicode and ellipsis did not draw");
        ScreenRenderer preview(SCALER_TEST_PREVIEW_ART);
        paused.screenPreview = refreshed.screenPreview = true;
        Verify(japanese.Text(TextKey::preview_title) == languages.Find("en").Text(TextKey::preview_title),
            "missing third-party preview translation did not fall back to English");
        Verify(preview.Draw(paused, redesignSize) != preview.Draw(refreshed, redesignSize),
            "third-party action labels did not reach the preview");
        paused.english = languages.Find("missing-language");
        Verify(preview.Draw(paused, redesignSize) == preview.Draw(refreshed, redesignSize),
            "unknown preview language did not fall back to English");
        std::cout << "PASS third-party Unicode/ellipsis, live language and unit changes, and paused frame rendering\n";
    }

    void VerifyWorkerUpdates()
    {
        using Clock = ScreenWorker::Clock;
        constexpr SurfaceSize size{256, 128};
        ScreenWorker worker(15);
        worker.Start();
        std::uint64_t seq{};
        auto sample = Pink();
        sample.estimatedHeightMeters = std::numeric_limits<double>::quiet_NaN();
        sample.feedback = 1;
        sample.feedbackAgeMs = feedbackDurationMs;
        worker.Submit(sample, size, Clock::now());
        const auto first = Await(worker, seq, Clock::now() + 2s);
        Verify(first != nullptr, "worker did not render the initial snapshot");
        for (int i = 0; i < 10; ++i) {
            ++sample.feedbackAgeMs;
            ++sample.hudScale;
            ++sample.marginX;
            worker.Submit(sample, size, Clock::now());
        }
        Verify(!Await(worker, seq, Clock::now() + 200ms), "idle snapshots produced redundant frames");

        sample.playerComparison = true;
        sample.playerComparisonScale = 1.0;
        worker.Submit(sample, size, Clock::now());
        const auto playerReference = Await(worker, seq, Clock::now() + 350ms);
        Verify(playerReference && playerReference->mips.front() != first->mips.front(), "comparison toggle did not redraw");
        sample.playerComparisonScale = 2.0;
        worker.Submit(sample, size, Clock::now());
        const auto referenceScale = Await(worker, seq, Clock::now() + 350ms);
        Verify(referenceScale && referenceScale->mips.front() != playerReference->mips.front(), "player scale change did not redraw");

        sample.actual = 3.0;
        worker.Submit(sample, size, Clock::now());
        const auto changed = Await(worker, seq, Clock::now() + 350ms);
        Verify(changed && changed->frameSequence == referenceScale->frameSequence + 1
            && changed->mips.front() != referenceScale->mips.front(), "displayed change did not redraw");

        worker.SetMaxHz(0); // Clamp to 1 Hz.
        sample.actual = 4.0;
        worker.Submit(sample, size, Clock::now());
        Verify(!Await(worker, seq, Clock::now() + 150ms), "lower rate did not throttle a pending update");
        worker.SetMaxHz(100); // Clamp to 60 Hz and wake the pending update.
        const auto faster = Await(worker, seq, Clock::now() + 350ms);
        Verify(faster && faster->frameSequence == changed->frameSequence + 1
            && faster->mips.front() != changed->mips.front(), "higher rate did not reschedule pending work");

        sample.estimatedHeightMeters = 1.82;
        worker.Submit(sample, size, Clock::now());
        const auto metric = Await(worker, seq, Clock::now() + 350ms);
        Verify(metric != nullptr, "worker did not publish the metric height");
        sample.estimatedHeightMeters.unit = LengthUnit::imperial;
        worker.Submit(sample, size, Clock::now());
        const auto imperial = Await(worker, seq, Clock::now() + 350ms);
        Verify(imperial && imperial->sessionEpoch == metric->sessionEpoch
            && imperial->mips.front() != metric->mips.front()
            && imperial->mips.front() == DrawScreen(sample, size), "a unit-only change did not redraw in place");

        worker.SetMaxHz(1);
        sample.feedbackAgeMs = 0;
        const auto trigger = Clock::now();
        worker.Submit(sample, size, trigger, 0, trigger);
        const auto highlighted = Await(worker, seq, trigger + 180ms);
        Verify(highlighted && highlighted->mips.front() != faster->mips.front(), "fresh feedback was throttled");
        // Exact trigger times distinguish repeated actions even within one millisecond.
        const auto repeat = trigger + 500us;
        const auto submitted = Clock::now();
        sample.feedbackAgeMs = std::chrono::duration_cast<std::chrono::milliseconds>(submitted - repeat).count();
        worker.Submit(sample, size, submitted, 0, repeat);
        const auto retriggered = Await(worker, seq, trigger + 210ms);
        Verify(retriggered && retriggered->frameSequence == highlighted->frameSequence + 1
            && retriggered->mips.front() == highlighted->mips.front(), "repeated feedback was not urgent");

        sample.feedbackAgeMs = feedbackDurationMs;
        auto epoch = retriggered->sessionEpoch;
        for (int i = 0; i < 100; ++i) {
            worker.Submit(sample, {128, 64}, Clock::now());
            worker.InvalidateSession();
            std::uint64_t unconsumed{};
            Verify(!worker.AcquireLatest(unconsumed), "invalidated epoch remained visible");
            worker.Submit(sample, size, Clock::now());
            const auto frame = Await(worker, seq, Clock::now() + 2s);
            Verify(frame && frame->sessionEpoch == ++epoch && frame->size == size && !worker.Failed(),
                "rapid session did not publish a current frame");
        }
        std::cout << "PASS idle deduplication, refresh-rate updates, fresh feedback and 100 render sessions\n";
    }

    void VerifyWorker()
    {
        using Clock = ScreenWorker::Clock;
        ScreenWorker worker(2);
        worker.Start();
        std::uint64_t seq = 0;
        auto sample = Pink();
        sample.feedback = 0;
        worker.Submit(sample, baselineSize, Clock::now());
        const auto first = Await(worker, seq, Clock::now() + 2s);
        Verify(first && first->mips.size() == 10 && first->size == baselineSize, "worker did not produce first frame");
        const auto burstStart = Clock::now();
        for (int i = 0; i < 50; ++i) {
            sample.actual = 2.0 + static_cast<double>(i + 1) / 100;
            worker.Submit(sample, baselineSize, Clock::now());
        }
        Verify(!Await(worker, seq, burstStart + 150ms), "smooth snapshots bypassed throttle");
        const auto coalesced = Await(worker, seq, burstStart + 2s);
        Verify(coalesced && coalesced->frameSequence == first->frameSequence + 1
            && coalesced->mips == BuildMipChain(DrawScreen(sample, baselineSize), baselineSize),
            "mailbox did not retain latest smooth snapshot");
        Verify(first->mips.front() != coalesced->mips.front(), "consumer-held frame was overwritten");

        const auto submitPriority = [&](const HudSnapshot& next, std::uint32_t targetId = 0) {
            const auto now = Clock::now();
            worker.Submit(next, baselineSize, now, targetId);
            const auto frame = Await(worker, seq, now + 350ms);
            Verify(frame && frame->mips.front() == DrawScreen(next, baselineSize), "priority event was throttled");
        };
        sample.name = "Changed target";
        submitPriority(sample);
        sample.paused = true;
        submitPriority(sample);
        sample.paused = false;
        submitPriority(sample);
        sample.sex = Sex::male;
        submitPriority(sample);
        sample.english = OfficialLanguage(true);
        submitPriority(sample);
        sample.step = 0.2;
        submitPriority(sample);
        sample.immediate = true;
        submitPriority(sample);
        submitPriority(sample, 0x1234); // Same display name and presentation, different target.
        const auto beforeShrinkLock = DrawScreen(sample, baselineSize);
        sample.canGrow.shrink = false;
        Verify(DrawScreen(sample, baselineSize) != beforeShrinkLock, "shrink-only permission must change the rendered frame");
        submitPriority(sample, 0x1234);
        sample.feedback = -1;
        sample.feedbackAgeMs = 0;
        const auto locked = PresentScreen(sample);
        Verify(locked.shrinkDisabled && !locked.growDisabled && !locked.shrinkActive,
            "disabled shrink must not flash and must leave grow enabled");

        sample.feedback = 1;
        sample.feedbackAgeMs = 0;
        const auto feedbackStart = Clock::now();
        worker.Submit(sample, baselineSize, feedbackStart, 0x1234);
        const auto highlighted = Await(worker, seq, feedbackStart + 180ms);
        Verify(highlighted && highlighted->mips.front() == DrawScreen(sample, baselineSize), "new feedback was throttled");
        Verify(!Await(worker, seq, feedbackStart + 200ms), "feedback faded before its deadline");
        const auto expired = Await(worker, seq, feedbackStart + 470ms);
        sample.feedbackAgeMs = 220;
        Verify(expired && expired->mips.front() == DrawScreen(sample, baselineSize), "no automatic fade frame");

        // Queue a frame and invalidate while it may be pending or in flight.
        sample.name = "Old generation";
        worker.Submit(sample, redesignSize, Clock::now());
        worker.InvalidateSession();
        Verify(!Await(worker, seq, Clock::now() + 100ms), "old epoch remained visible after invalidation");
        sample.name = "New generation";
        worker.Submit(sample, baselineSize, Clock::now());
        const auto next = Await(worker, seq, Clock::now() + 350ms);
        Verify(next && next->sessionEpoch > expired->sessionEpoch && next->frameSequence > expired->frameSequence
            && next->mips.front() == DrawScreen(sample, baselineSize), "new session did not publish its first frame");
        Verify(!worker.Failed(), "worker reported a render failure");

        worker.Submit(sample, {0, 1}, Clock::now());
        const auto failureDeadline = Clock::now() + 2s;
        while (!worker.Failed() && Clock::now() < failureDeadline) std::this_thread::sleep_for(2ms);
        Verify(worker.Failed(), "invalid dimensions did not report a worker failure");
        worker.InvalidateSession();
        Verify(!worker.Failed(), "worker exposed an invalidated session's failure");
        worker.Submit(sample, baselineSize, Clock::now());
        Verify(Await(worker, seq, Clock::now() + 2s) != nullptr, "new session did not recover from a worker failure");
        worker.Stop();

        for (int i = 0; i < 16; ++i) {
            worker.Start();
            worker.Submit(sample, baselineSize, Clock::now());
            const auto frame = Await(worker, seq, Clock::now() + 2s);
            Verify(frame && frame->mips.back().size() == 1, "worker did not restart");
            worker.Stop();
            Verify(!worker.AcquireLatest(seq), "stopped worker exposed an old frame");
        }
        std::cout << "PASS worker mailbox, priority, feedback expiry, session invalidation and 16 restarts\n";
    }
}

int wmain(int argc, wchar_t** argv)
{
    if (argc != 2 || !std::filesystem::is_directory(argv[1])) {
        std::cerr << "Usage: ScalerPhone_M5_RendererTests <existing output directory>\n";
        return 2;
    }
    try {
        VerifyScreenSessions();
        VerifyPreview(argv[1]);
        VerifyPresentation();
        VerifyLengthPresentation();
        VerifyImperialGlyphs();
        VerifyPlayerComparison();
        VerifyMipChainFidelity();
        VerifyRenderer(argv[1]);
        VerifyWorker();
        VerifyWorkerUpdates();
        VerifyThirdPartyLanguage();
        std::cout << "PASS HUD presentation and off-screen PNG rendering\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
