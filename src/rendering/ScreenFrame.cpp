// SPDX-License-Identifier: Apache-2.0
#include "ScreenFrame.h"
#include "ScreenPresentation.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <array>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace ScalerPhone::Screen
{
    ScreenPresentation PresentScreen(const HudSnapshot& sample)
    {
        const auto& language = sample.english.Get();
        const auto text = [&](TextKey key) { return Utf8ToWide(language.Text(key)); };
        const auto label = [&](TextKey key, std::wstring_view value) {
            return Utf8ToWide(language.Format(key, {WideToUtf8(value)}));
        };
        const auto ratio = [&](double value) { return Ratio(value, language); };
        ScreenPresentation view;
        const bool active = !sample.paused && Positive(sample.actual);
        const bool writable = active && !sample.writesBlocked;
        const bool recent = writable && FeedbackRecent(sample);
        const bool female = sample.sex == Sex::female;
        view.active = active;
        view.theme = !active ? Theme::neutral : female ? Theme::pink : Theme::blue;
        view.ratio = active ? *sample.actual : 1.0;
        view.comparisonRatio = view.ratio;
        view.readout = active ? ratio(view.ratio) : text(TextKey::hud_unavailable_value);
        view.clock = Utf8ToWide(FormatGameClock(sample.gameMinutes, sample.timeFormat, language));
        view.appEdition = L"1.0.2";
        view.network = text(TextKey::hud_network);
        view.growLabel = text(TextKey::hud_grow);
        view.shrinkLabel = text(TextKey::hud_shrink);
        view.nameFallback = text(sample.paused ? TextKey::hud_paused : TextKey::hud_unbound);
        view.targetCaption = text(TextKey::hud_target);
        view.comparisonCaption = ratio(1.0);
        view.playerComparison = sample.playerComparison && !sample.targetIsPlayer && Positive(sample.playerComparisonScale);
        if (view.playerComparison) {
            if (active) {
                view.comparisonRatio = std::clamp(view.ratio / *sample.playerComparisonScale,
                    std::numeric_limits<double>::denorm_min(), std::numeric_limits<double>::max());
            }
            view.comparisonCaption = label(TextKey::hud_player, ratio(*sample.playerComparisonScale));
        }
        view.emptyHint = text(sample.paused ? TextKey::hud_resume_hint : TextKey::hud_bind_hint);
        if (active) {
            if (female) view.sexBadge = text(TextKey::hud_female);
            else if (sample.sex == Sex::male) view.sexBadge = text(TextKey::hud_male);
            view.height = FormatLength(sample.estimatedHeightMeters.meters, sample.estimatedHeightMeters.unit, language);
            if (!view.height.empty()) view.height = label(TextKey::hud_height, view.height);
        }

        const auto personal = active && Positive(sample.personalLimit) ? sample.personalLimit : std::nullopt;
        const auto effective = active && Positive(sample.effectiveLimit) ? sample.effectiveLimit : std::nullopt;
        if (active && !sample.gts) {
            view.primaryLimit = label(TextKey::hud_native_scale, view.readout);
            if (sample.gtsReference) {
                view.secondaryLimit = label(TextKey::hud_limit, personal ? ratio(*personal) : text(TextKey::hud_unknown));
            }
        } else if (personal || effective) {
            view.primaryLimit = label(TextKey::hud_limit, ratio(personal ? *personal : *effective));
            if (personal && effective && std::abs(*personal - *effective) >= 0.005) {
                view.secondaryLimit = label(TextKey::hud_effective_limit, ratio(*effective));
            }
        }
        if (!sample.paused) {
            if (sample.writesBlocked) {
                view.writeStatus = text(sample.backendFallback ? TextKey::hud_fallback_blocked : TextKey::hud_writes_blocked);
            } else if (sample.backendFallback) {
                view.writeStatus = text(TextKey::hud_native_fallback);
            }
            if (!sample.writesBlocked && effective && view.ratio >= *effective - 0.0001) {
                view.atLimit = text(TextKey::hud_at_limit);
            }
        }

        if (Positive(sample.step)) view.step = label(TextKey::hud_step, ratio(sample.step));
        if (active) {
            if (Positive(sample.requested)) view.goal = label(TextKey::hud_goal, ratio(*sample.requested));
            else if (Positive(sample.backendTarget) && std::abs(*sample.backendTarget - view.ratio) > 0.005) {
                view.goal = label(TextKey::hud_goal, ratio(*sample.backendTarget));
            }
        }
        const bool pending = active && sample.awaitingSettle;
        const bool reset = recent && sample.feedback == 2;
        view.modeEmphasis = pending || reset;
        view.stepEmphasis = recent && sample.feedback == 3;
        if (pending) view.mode = text(TextKey::hud_pending);
        else if (reset) view.mode = text(TextKey::hud_reset);
        else if (sample.immediate) view.mode = text(sample.gts ? TextKey::hud_immediate_target : TextKey::hud_immediate);
        else view.mode = text(sample.deferredScale ? TextKey::hud_delayed : TextKey::hud_smooth);
        view.growDisabled = !writable || !sample.canGrow.grow;
        view.shrinkDisabled = !writable || !sample.canGrow.shrink;
        view.growActive = !view.growDisabled && recent && sample.feedback == 1;
        view.shrinkActive = !view.shrinkDisabled && recent && sample.feedback == -1;
        return view;
    }

    namespace
    {
        using Microsoft::WRL::ComPtr;
        using namespace D2D1;
        constexpr float logicalWidth = 272;
        constexpr float logicalHeight = 548;
        constexpr unsigned bytesPerPixel = sizeof(std::uint32_t);

        void Check(HRESULT result, const char* step)
        {
            if (FAILED(result)) throw std::runtime_error(std::format("{} failed ({:#010x})", step, static_cast<unsigned>(result)));
        }

        struct Apartment
        {
            Apartment() : status(CoInitializeEx(nullptr, COINIT_MULTITHREADED))
            {
                if (status == RPC_E_CHANGED_MODE) status = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
                if (status != RPC_E_CHANGED_MODE) Check(status, "CoInitializeEx");
            }

            ~Apartment() { if (SUCCEEDED(status)) CoUninitialize(); }
            Apartment(const Apartment&) = delete;
            Apartment& operator=(const Apartment&) = delete;

            HRESULT status;
        };

        ComPtr<IWICImagingFactory> WicFactory()
        {
            ComPtr<IWICImagingFactory> factory;
            Check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.GetAddressOf())),
                "create WIC factory");
            return factory;
        }

        unsigned PixelCount(SurfaceSize size)
        {
            constexpr auto maxPixels = (std::numeric_limits<unsigned>::max() - sizeof(BITMAPFILEHEADER) -
                sizeof(BITMAPINFOHEADER)) / bytesPerPixel;
            if (size.width == 0 || size.height == 0 || size.height > maxPixels / size.width) {
                throw std::invalid_argument("invalid screen dimensions");
            }
            return size.width * size.height;
        }

        unsigned VerifyPixels(const Pixels& pixels, SurfaceSize size)
        {
            const auto count = PixelCount(size);
            if (pixels.size() != count) throw std::invalid_argument("incorrect screen pixel count");
            return count * bytesPerPixel;
        }

        std::wstring WideName(std::string_view name)
        {
            if (name.empty() || name.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) return {};
            const auto length = static_cast<int>(name.size());
            const auto count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name.data(), length, nullptr, 0);
            if (!count) return {};
            std::wstring result(static_cast<std::size_t>(count), L'\0');
            MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name.data(), length, result.data(), count);
            for (auto& c : result) {
                if (c == L'\r' || c == L'\n' || c == L'\t' || c == L'\u2028' || c == L'\u2029') c = L' ';
            }
            return result;
        }

        ComPtr<ID2D1PathGeometry> FigureShape(ID2D1Factory& factory, bool female)
        {
            ComPtr<ID2D1PathGeometry> path;
            ComPtr<ID2D1GeometrySink> sink;
            Check(factory.CreatePathGeometry(path.GetAddressOf()), "create silhouette path");
            Check(path->Open(sink.GetAddressOf()), "open silhouette path");
            sink->SetFillMode(D2D1_FILL_MODE_WINDING);
            const auto move = [&](float x, float y) { sink->BeginFigure(Point2F(x, y), D2D1_FIGURE_BEGIN_FILLED); };
            const auto line = [&](float x, float y) { sink->AddLine(Point2F(x, y)); };
            const auto quad = [&](float x, float y, float x2, float y2) {
                sink->AddQuadraticBezier(QuadraticBezierSegment(Point2F(x, y), Point2F(x2, y2)));
            };
            const auto cubic = [&](float x, float y, float x2, float y2, float x3, float y3) {
                sink->AddBezier(BezierSegment(Point2F(x, y), Point2F(x2, y2), Point2F(x3, y3)));
            };
            const auto close = [&] { sink->EndFigure(D2D1_FIGURE_END_CLOSED); };

            // SizeScaler.html feminineShape / straightShape, viewBox 0 0 110 200.
            if (female) {
                move(42, 42); line(68, 42); quad(75, 42, 77, 49); cubic(75, 64, 74, 72, 76, 80);
                line(89, 123); quad(90.5f, 130, 83.5f, 130); line(26.5f, 130); quad(19.5f, 130, 21, 123);
                line(34, 80); cubic(36, 72, 35, 64, 33, 49); quad(35, 42, 42, 42); close();
                move(36, 44); line(35, 60); line(24.5f, 97.5f); quad(22.5f, 104, 17, 102.5f);
                quad(11.5f, 100.5f, 13, 94); line(25, 51); quad(28, 43, 36, 44); close();
                move(74, 44); quad(82, 43, 85, 51); line(97, 94); quad(98.5f, 100.5f, 93, 102.5f);
                quad(87.5f, 104, 85.5f, 97.5f); line(75, 60); close();
            } else {
                move(36, 42); line(74, 42); quad(82, 42, 82, 51); line(82, 110); quad(82, 117, 75, 117);
                line(35, 117); quad(28, 117, 28, 110); line(28, 51); quad(28, 42, 36, 42); close();
                move(33, 44); line(33, 60); line(27.5f, 99.5f); quad(26.5f, 106, 21, 105.5f);
                quad(15, 104.5f, 16, 98); line(22, 52); quad(24, 44, 33, 44); close();
                move(77, 44); quad(86, 44, 88, 52); line(94, 98); quad(95, 104.5f, 89, 105.5f);
                quad(83.5f, 106, 82.5f, 99.5f); line(77, 60); close();
            }
            const auto arc = [&](float x, float y, float radius) {
                sink->AddArc(ArcSegment(Point2F(x, y), SizeF(radius, radius), 0,
                    D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            };
            move(55, 3.5f); arc(55, 36.5f, 16.5f); arc(55, 3.5f, 16.5f); close();

            const auto leg = [&](float left) {
                const float radius = female ? 6.25f : 8.0f;
                const float top = female ? 124.0f : 110.0f;
                const float right = left + 2 * radius;
                move(left, top + radius); arc(right, top + radius, radius); line(right, 199 - radius);
                arc(left, 199 - radius, radius); close();
            };
            leg(female ? 39.0f : 35.0f);
            leg(female ? 58.5f : 59.0f);
            Check(sink->Close(), "close silhouette path");
            return path;
        }

        struct Palette
        {
            unsigned accent, high, low, soft, cardTop, cardBottom;
            float tint, strong, glow, ring;
        };

        constexpr std::array palettes{
            Palette{0x6b7383, 0x8d95a5, 0x525a69, 0x7a808c, 0xf3f3f5, 0xe3e4e8, .10f, .18f, .30f, .38f},
            Palette{0xc41f5f, 0xe0558c, 0x9c1348, 0x9a5f76, 0xf7f1f3, 0xe9e0e4, .09f, .16f, .34f, .42f},
            Palette{0x1f63c4, 0x4f8ee0, 0x144a9c, 0x5d7596, 0xf1f4f8, 0xe0e6ee, .09f, .16f, .32f, .42f}
        };
        constexpr unsigned shadowInk = 0x1e2430;
        constexpr unsigned lightInk = 0xfcfcfd;
        constexpr unsigned playerHigh = 0xb77cff, playerAccent = 0x9b5de5, playerLow = 0x6d28d9;

        enum class Font : std::size_t { clock, network, title, version, pill, number, longNumber, height, name,
            emptyName, hint, action, count };
        struct FontSpec { float size; DWRITE_FONT_WEIGHT weight; };
        constexpr std::array fonts{
            FontSpec{10, DWRITE_FONT_WEIGHT_SEMI_BOLD}, FontSpec{7.6f, DWRITE_FONT_WEIGHT_BOLD},
            FontSpec{19, DWRITE_FONT_WEIGHT_EXTRA_BOLD}, FontSpec{11, DWRITE_FONT_WEIGHT_SEMI_BOLD},
            FontSpec{10, DWRITE_FONT_WEIGHT_BOLD}, FontSpec{34, DWRITE_FONT_WEIGHT_EXTRA_BOLD},
            FontSpec{27, DWRITE_FONT_WEIGHT_EXTRA_BOLD}, FontSpec{13, DWRITE_FONT_WEIGHT_EXTRA_BOLD},
            FontSpec{15, DWRITE_FONT_WEIGHT_EXTRA_BOLD}, FontSpec{15, DWRITE_FONT_WEIGHT_BOLD},
            FontSpec{11.5f, DWRITE_FONT_WEIGHT_BOLD}, FontSpec{13, DWRITE_FONT_WEIGHT_EXTRA_BOLD}
        };

        struct ThemeBrushes
        {
            ComPtr<ID2D1LinearGradientBrush> card, accent, figure, grow;
            ComPtr<ID2D1RadialGradientBrush> stage;
        };

        struct Surface
        {
            SurfaceSize size{};
            ComPtr<IWICBitmap> bitmap;
            ComPtr<ID2D1RenderTarget> target;
            ComPtr<ID2D1Bitmap> preview;
            ComPtr<ID2D1SolidColorBrush> solid;
            ComPtr<ID2D1LinearGradientBrush> reference, playerReference;
            ComPtr<ID2D1RadialGradientBrush> camera, cardLight;
            std::array<ThemeBrushes, palettes.size()> themes;
            Matrix3x2F transform = Matrix3x2F::Identity();
        };

        ComPtr<ID2D1GradientStopCollection> Stops(ID2D1RenderTarget& target, std::initializer_list<D2D1_GRADIENT_STOP> stops)
        {
            ComPtr<ID2D1GradientStopCollection> result;
            Check(target.CreateGradientStopCollection(stops.begin(), static_cast<UINT32>(stops.size()),
                D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, result.GetAddressOf()), "create gradient stops");
            return result;
        }

        ComPtr<ID2D1LinearGradientBrush> Linear(ID2D1RenderTarget& target, std::initializer_list<D2D1_GRADIENT_STOP> stops)
        {
            ComPtr<ID2D1LinearGradientBrush> brush;
            Check(target.CreateLinearGradientBrush(LinearGradientBrushProperties(Point2F(), Point2F(0, 1)),
                Stops(target, stops).Get(), brush.GetAddressOf()), "create linear gradient");
            return brush;
        }

        ComPtr<ID2D1RadialGradientBrush> Radial(ID2D1RenderTarget& target, std::initializer_list<D2D1_GRADIENT_STOP> stops)
        {
            ComPtr<ID2D1RadialGradientBrush> brush;
            Check(target.CreateRadialGradientBrush(RadialGradientBrushProperties(Point2F(), Point2F(), 1, 1),
                Stops(target, stops).Get(), brush.GetAddressOf()), "create radial gradient");
            return brush;
        }

        struct TextLayout
        {
            ComPtr<IDWriteTextLayout> layout;
            float width{}, height{}, baseline{};
        };

        struct TextCacheEntry
        {
            std::wstring value;
            Font font{};
            float limit{};
            TextLayout text;
        };
    }

    struct ScreenRenderer::Impl
    {
        explicit Impl(std::filesystem::path art) : wic(WicFactory()), previewArt(std::move(art))
        {
            Check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.GetAddressOf()), "create Direct2D factory");
            Check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_ISOLATED, __uuidof(IDWriteFactory),
                reinterpret_cast<IUnknown**>(write.GetAddressOf())), "create DirectWrite factory");
            straight = FigureShape(*d2d.Get(), false);
            feminine = FigureShape(*d2d.Get(), true);
            Check(d2d->CreateStrokeStyle(StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND), nullptr, 0, roundStroke.GetAddressOf()), "create round stroke");
            constexpr float dashes[]{4, 3};
            Check(d2d->CreateStrokeStyle(StrokeStyleProperties(D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT,
                D2D1_CAP_STYLE_FLAT, D2D1_LINE_JOIN_MITER, 10, D2D1_DASH_STYLE_CUSTOM), dashes, ARRAYSIZE(dashes),
                rulerStroke.GetAddressOf()), "create ruler stroke");
            for (std::size_t i = 0; i < formats.size(); ++i) {
                const auto& spec = fonts[i];
                auto& format = formats[i];
                Check(write->CreateTextFormat(L"Segoe UI", nullptr, spec.weight, DWRITE_FONT_STYLE_NORMAL,
                    DWRITE_FONT_STRETCH_NORMAL, spec.size, L"en-US", format.GetAddressOf()), "create text format");
                Check(format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP), "set text wrapping");
                ComPtr<IDWriteInlineObject> ellipsis;
                Check(write->CreateEllipsisTrimmingSign(format.Get(), ellipsis.GetAddressOf()), "create ellipsis");
                const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
                Check(format->SetTrimming(&trimming, ellipsis.Get()), "set ellipsis");
            }
        }

        Surface& SurfaceFor(SurfaceSize size)
        {
            for (auto& surface : surfaces) {
                if (surface.size == size) return surface;
            }
            Surface surface;
            surface.size = size;
            Check(wic->CreateBitmap(size.width, size.height, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad,
                surface.bitmap.GetAddressOf()), "create WIC bitmap");
            const auto props = RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
            Check(d2d->CreateWicBitmapRenderTarget(surface.bitmap.Get(), props, surface.target.GetAddressOf()),
                "create WIC render target");
            surface.target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
            Check(surface.target->CreateSolidColorBrush(ColorF(0), surface.solid.GetAddressOf()), "create solid brush");
            auto& target = *surface.target.Get();
            for (std::size_t i = 0; i < palettes.size(); ++i) {
                const auto& p = palettes[i];
                auto& b = surface.themes[i];
                b.card = Linear(target, {{0, ColorF(p.cardTop)}, {1, ColorF(p.cardBottom)}});
                b.accent = Linear(target, {{0, ColorF(p.high)}, {1, ColorF(p.low)}});
                b.figure = Linear(target, {{0, ColorF(p.high)}, {.55f, ColorF(p.accent)}, {1, ColorF(p.low)}});
                b.grow = Linear(target, {{0, ColorF(p.high)}, {.52f, ColorF(p.accent)}, {1, ColorF(p.low)}});
                b.stage = Radial(target, {{0, ColorF(p.accent, p.strong)}, {.70f, ColorF(p.accent, 0)},
                    {1, ColorF(p.accent, 0)}});
            }
            surface.reference = Linear(target, {{0, ColorF(0xb9bec8)}, {1, ColorF(0x8e95a2)}});
            surface.reference->SetOpacity(.85f);
            surface.playerReference = Linear(target, {{0, ColorF(playerHigh)}, {.55f, ColorF(playerAccent)}, {1, ColorF(playerLow)}});
            surface.camera = Radial(target, {{0, ColorF(0x3c4a6e)}, {.45f, ColorF(0x141824)},
                {.72f, ColorF(0x020203)}, {1, ColorF(0x020203)}});
            surface.cardLight = Radial(target, {{0, ColorF(lightInk, .65f)}, {.72f, ColorF(lightInk, 0)},
                {1, ColorF(lightInk, 0)}});
            const auto w = static_cast<float>(size.width), h = static_cast<float>(size.height);
            const auto scale = std::min(w / logicalWidth, h / logicalHeight);
            surface.transform = Matrix3x2F::Scale(scale, scale) *
                Matrix3x2F::Translation((w - logicalWidth * scale) / 2, (h - logicalHeight * scale) / 2);
            auto& cached = surfaces[nextSurface];
            nextSurface = (nextSurface + 1) % surfaces.size();
            cached = std::move(surface);
            return cached;
        }

        TextLayout Text(std::wstring_view value, Font font, float limit = logicalWidth)
        {
            if (value.empty() || limit <= 0) return {};
            // Text slots are one line. Flatten explicit line breaks and bound the
            // UTF-16 input while keeping a trailing surrogate pair intact.
            constexpr std::size_t maxUnits = 1024;
            if (value.size() > maxUnits) {
                const auto last = value[maxUnits - 1];
                value = value.substr(0, last >= 0xd800 && last <= 0xdbff ? maxUnits - 1 : maxUnits);
            }
            constexpr std::wstring_view breaks = L"\r\n\v\f\x0085\u2028\u2029";
            std::wstring singleLine;
            if (value.find_first_of(breaks) != std::wstring_view::npos) {
                singleLine = value;
                std::replace_if(singleLine.begin(), singleLine.end(), [&](wchar_t ch) {
                    return breaks.find(ch) != std::wstring_view::npos;
                }, L' ');
                value = singleLine;
            }
            for (const auto& cached : textCache) {
                if (cached.font == font && cached.limit == limit && cached.value == value) return cached.text;
            }
            TextLayout text;
            Check(write->CreateTextLayout(value.data(), static_cast<UINT32>(value.size()), formats[static_cast<std::size_t>(font)].Get(),
                limit, logicalHeight, text.layout.GetAddressOf()), "create text layout");
            DWRITE_TEXT_METRICS metrics{};
            Check(text.layout->GetMetrics(&metrics), "measure text");
            text.width = std::min(metrics.width, limit);
            text.height = metrics.height;
            DWRITE_LINE_METRICS line{};
            UINT32 lines{};
            Check(text.layout->GetLineMetrics(&line, 1, &lines), "measure baseline");
            text.baseline = line.baseline;
            textCache[nextText] = {std::wstring(value), font, limit, text};
            nextText = (nextText + 1) % textCache.size();
            return text;
        }

        ID2D1Bitmap* PreviewArt(Surface& surface)
        {
            if (!previewPixels) {
                ComPtr<IWICBitmapDecoder> decoder;
                Check(wic->CreateDecoderFromFilename(previewArt.c_str(), nullptr, GENERIC_READ,
                    WICDecodeMetadataCacheOnLoad, decoder.GetAddressOf()), "open handset preview artwork");
                ComPtr<IWICBitmapFrameDecode> frame;
                Check(decoder->GetFrame(0, frame.GetAddressOf()), "read handset preview artwork");
                UINT width{}, height{};
                Check(frame->GetSize(&width, &height), "read handset preview dimensions");
                if (width != 512 || height != 1024) throw std::runtime_error("invalid handset preview dimensions");
                ComPtr<IWICFormatConverter> converted;
                Check(wic->CreateFormatConverter(converted.GetAddressOf()), "create preview pixel converter");
                Check(converted->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                    nullptr, 0.0, WICBitmapPaletteTypeCustom), "convert handset preview artwork");
                Check(wic->CreateBitmapFromSource(converted.Get(), WICBitmapCacheOnLoad,
                    previewPixels.GetAddressOf()), "cache handset preview artwork");
            }
            if (!surface.preview) {
                Check(surface.target->CreateBitmapFromWicBitmap(previewPixels.Get(), nullptr,
                    surface.preview.GetAddressOf()), "create handset preview bitmap");
            }
            return surface.preview.Get();
        }

        Apartment apartment;
        ComPtr<IWICImagingFactory> wic;
        const std::filesystem::path previewArt;
        ComPtr<IWICBitmap> previewPixels;
        ComPtr<ID2D1Factory> d2d;
        ComPtr<IDWriteFactory> write;
        ComPtr<ID2D1PathGeometry> straight, feminine;
        ComPtr<ID2D1StrokeStyle> roundStroke, rulerStroke;
        std::array<ComPtr<IDWriteTextFormat>, fonts.size()> formats;
        std::array<TextCacheEntry, 96> textCache{};
        std::array<Surface, 2> surfaces{};
        std::size_t nextText{}, nextSurface{};

        struct Canvas
        {
            Impl& renderer;
            Surface& surface;
            ID2D1RenderTarget& target;

            ID2D1SolidColorBrush* Ink(unsigned color, float opacity = 1) const
            {
                surface.solid->SetColor(ColorF(color, opacity));
                return surface.solid.Get();
            }

            void Round(D2D1_RECT_F rect, float radius, ID2D1Brush* fill) const
            {
                target.FillRoundedRectangle(RoundedRect(rect, radius, radius), fill);
            }

            void Outline(D2D1_RECT_F rect, float radius, ID2D1Brush* brush, float stroke) const
            {
                target.DrawRoundedRectangle(RoundedRect(rect, radius, radius), brush, stroke);
            }

            void Gradient(D2D1_RECT_F rect, float radius, ID2D1LinearGradientBrush& brush) const
            {
                brush.SetStartPoint(Point2F(0, rect.top));
                brush.SetEndPoint(Point2F(0, rect.bottom));
                Round(rect, radius, &brush);
            }

            void Line(float x, float y, float x2, float y2, ID2D1Brush* brush, float width = 1,
                ID2D1StrokeStyle* stroke = nullptr) const
            {
                target.DrawLine(Point2F(x, y), Point2F(x2, y2), brush, width, stroke);
            }

            void Dot(float x, float y, float r, ID2D1Brush* brush) const
            {
                target.FillEllipse(Ellipse(Point2F(x, y), r, r), brush);
            }

            void Label(const TextLayout& text, float x, float y, unsigned color, float opacity = 1) const
            {
                if (text.layout) target.DrawTextLayout(Point2F(x, y), text.layout.Get(), Ink(color, opacity),
                    D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }

            void Center(const TextLayout& text, float x, float y, unsigned color, float opacity = 1) const
            {
                Label(text, x - text.width / 2, y - text.height / 2, color, opacity);
            }

            void Bar(const ScreenPresentation& view, const Palette& p, ThemeBrushes& brushes) const
            {
                constexpr unsigned icons = 0xc8c9cc;
                const auto time = renderer.Text(view.clock, Font::clock, 76);
                Label(time, 18, 14 - time.height / 2, icons);
                Dot(136, 12.5f, 8, Ink(lightInk, .05f));
                Dot(136, 12.5f, 7, Ink(0x111216));
                surface.camera->SetCenter(Point2F(136, 12.5f));
                surface.camera->SetGradientOriginOffset(Point2F(-1.3f, -1.5f));
                surface.camera->SetRadiusX(5.5f);
                surface.camera->SetRadiusY(5.5f);
                Dot(136, 12.5f, 5.5f, surface.camera.Get());

                const auto network = renderer.Text(view.network, Font::network, 11);
                Label(network, 210, 17.4f - network.baseline, icons);
                for (int i = 0; i < 4; ++i) {
                    const auto x = 221 + static_cast<float>(i) * 2.8f;
                    Round(RectF(x, 15 - static_cast<float>(i) * 1.6f, x + 1.8f, 18), .6f, Ink(icons));
                }
                Outline(RectF(236.5f, 10.5f, 250.5f, 17.5f), 2, Ink(icons), 1);
                Round(RectF(238, 12, 247.6f, 16), .9f, Ink(icons));
                Line(252, 13, 252, 15, Ink(icons), 1.3f, renderer.roundStroke.Get());

                const auto title = renderer.Text(L"Size Scaler", Font::title);
                const auto edition = renderer.Text(view.appEdition, Font::version);
                Label(title, 16, 49 - title.baseline, lightInk);
                Label(edition, 21 + title.width, 49 - edition.baseline, 0xb8bfce);
                if (!view.sexBadge.empty()) {
                    const auto sex = renderer.Text(view.sexBadge, Font::pill, std::max(0.0f, 211 - title.width - edition.width));
                    const auto left = 256 - sex.width - 16;
                    const auto badge = RectF(left, 35, 256, 53);
                    Round(RectF(left - 1, 36, 257, 55), 9, Ink(p.accent, p.glow * .5f));
                    Gradient(badge, 9, *brushes.accent.Get());
                    Center(sex, (left + 256) / 2, 44, lightInk);
                }
            }

            struct Pill
            {
                std::wstring_view label;
                bool emphasis{};
            };

            void Pills(const std::array<Pill, 3>& pills, float y, const Palette& p, ThemeBrushes& brushes, bool motion) const
            {
                std::array<float, 3> widths{};
                std::array<TextLayout, 3> labels;
                const float padding = motion ? 7.0f : 8.0f;
                const float gap = motion ? 9.0f : 4.0f;
                float total = 0;
                int count = 0;
                for (std::size_t i = 0; i < pills.size(); ++i) {
                    if (pills[i].label.empty()) continue;
                    labels[i] = renderer.Text(pills[i].label, Font::pill);
                    widths[i] = labels[i].width + 2 * padding;
                    total += widths[i];
                    ++count;
                }
                if (count == 0) return;
                const auto gaps = static_cast<float>(count - 1) * gap;
                const float available = (motion ? 230.0f : 240.0f) - gaps;
                if (total > available) {
                    float fixed = 0, flexiblePadding = 0;
                    for (std::size_t i = 0; i < pills.size(); ++i) {
                        if (pills[i].emphasis) fixed += widths[i];
                        else if (widths[i] > 0) flexiblePadding += 2 * padding;
                    }
                    const float minimum = 2 * padding * static_cast<float>(count);
                    const bool shrinkAll = fixed + flexiblePadding >= available;
                    const float ratio = shrinkAll ? (available - minimum) / (total - minimum) :
                        (available - fixed - flexiblePadding) / (total - fixed - flexiblePadding);
                    total = 0;
                    for (std::size_t i = 0; i < pills.size(); ++i) {
                        if (widths[i] == 0) continue;
                        if (shrinkAll || !pills[i].emphasis) {
                            const auto limit = (widths[i] - 2 * padding) * std::max(0.0f, ratio);
                            widths[i] = limit + 2 * padding;
                            labels[i] = renderer.Text(pills[i].label, Font::pill, limit);
                        }
                        total += widths[i];
                    }
                }
                float x = (logicalWidth - total - gaps) / 2;
                bool previous = false;
                for (std::size_t i = 0; i < pills.size(); ++i) {
                    if (widths[i] == 0) continue;
                    if (motion && previous) Dot(x - gap / 2, y, 1.5f, Ink(shadowInk, .22f));
                    const auto rect = RectF(x, y - 9.5f, x + widths[i], y + 9.5f);
                    if (pills[i].emphasis) {
                        Round(RectF(x, y - 8, x + widths[i], y + 11.5f), 10, Ink(p.accent, p.glow * .4f));
                        Gradient(rect, 10, *brushes.accent.Get());
                    } else if (!motion) {
                        Round(rect, 10, Ink(p.accent, p.tint));
                    }
                    Center(labels[i], x + widths[i] / 2, y, pills[i].emphasis ? lightInk : motion ? p.soft : p.low);
                    x += widths[i] + gap;
                    previous = true;
                }
            }

            void Hero(const HudSnapshot& snapshot, const ScreenPresentation& view, const Palette& p,
                ThemeBrushes& brushes) const
            {
                const auto readout = renderer.Text(view.readout, view.readout.size() > 6 ? Font::longNumber : Font::number, 240);
                const auto estimate = renderer.Text(view.height, Font::height, 240 - readout.width - 8);
                const auto gap = estimate.width > 0 ? 8.0f : 0.0f;
                const auto x = (logicalWidth - readout.width - estimate.width - gap) / 2;
                Label(readout, x, 106 - readout.baseline, p.accent);
                Label(estimate, x + readout.width + gap, 106 - estimate.baseline, p.accent, .78f);
                const auto name = snapshot.paused ? std::wstring() : WideName(snapshot.name);
                Center(renderer.Text(name.empty() ? view.nameFallback : std::wstring_view(name),
                    view.active ? Font::name : Font::emptyName, 240), 136, 128, view.active ? p.accent : p.soft);
                Pills({Pill{view.primaryLimit}, Pill{view.secondaryLimit}, Pill{view.atLimit, true}}, 153.5f, p, brushes, false);
                if (!view.writeStatus.empty()) {
                    Pills({Pill{view.writeStatus, true}, {}, {}}, 176.5f, p, brushes, false);
                }
            }

            void Figure(ID2D1Geometry& shape, float center, float ground, float height, ID2D1Brush& fill,
                unsigned glowColor = 0, float glow = 0) const
            {
                if (height < .01f) return;
                const auto scale = height / 200;
                const auto figure = Matrix3x2F::Scale(scale, scale) *
                    Matrix3x2F::Translation(center - 55 * scale, ground - height);
                if (glow > 0) {
                    target.SetTransform(figure * Matrix3x2F::Translation(0, 3) * surface.transform);
                    target.DrawGeometry(&shape, Ink(glowColor, glow * .07f), 11 / scale, renderer.roundStroke.Get());
                    target.DrawGeometry(&shape, Ink(glowColor, glow * .16f), 6 / scale, renderer.roundStroke.Get());
                    target.FillGeometry(&shape, Ink(glowColor, glow * .38f));
                }
                target.SetTransform(figure * surface.transform);
                target.FillGeometry(&shape, &fill);
                target.SetTransform(surface.transform);
            }

            void Stage(const HudSnapshot& sample, const ScreenPresentation& view, const Palette& p, ThemeBrushes& b) const
            {
                constexpr float left = 26, right = 246, width = right - left, gap = 10, ground = 396;
                const float top = view.writeStatus.empty() ? 172.0f : 195.0f;
                const auto rect = RectF(16, top, 256, 420);
                Round(rect, 16, Ink(lightInk, .45f));
                b.stage->SetCenter(Point2F(16 + 240 * .34f, top + (420 - top) * .72f));
                b.stage->SetRadiusX(240 * .70f);
                b.stage->SetRadiusY((420 - top) * .55f);
                Round(rect, 16, b.stage.Get());
                Outline(rect, 16, Ink(lightInk, .75f), 1);
                if (!view.active) {
                    const auto middle = (top + 420) / 2;
                    Figure(*renderer.straight.Get(), 136, middle + 46, 116, *Ink(p.soft, .32f));
                    Center(renderer.Text(view.emptyHint, Font::hint, 220), 136, middle + 63, p.soft);
                    return;
                }

                const auto height = ground - top - 10;
                for (int i = 1; i <= 4; ++i) {
                    const auto y = ground - height * static_cast<float>(i) / 4;
                    Line(left, y, right, y, Ink(shadowInk, i == 4 ? .06f : .10f), 1, renderer.rulerStroke.Get());
                    Line(left, y, left + 6, y, Ink(shadowInk, .22f), 1.5f);
                }

                const auto layout = LayoutFigures(view.comparisonRatio, width, height, gap);
                constexpr float targetCenter = (width - gap) / 4;
                constexpr float refCenter = width - targetCenter;
                const auto targetX = left + static_cast<float>(targetCenter + layout.targetShift);
                const auto refX = left + static_cast<float>(refCenter + layout.comparisonShift);
                auto& reference = view.playerComparison ? surface.playerReference : surface.reference;
                auto& refShape = view.playerComparison && sample.playerSex == Sex::female ? renderer.feminine : renderer.straight;
                reference->SetStartPoint(Point2F());
                reference->SetEndPoint(Point2F(0, 200));
                Figure(*refShape.Get(), refX, ground, static_cast<float>(layout.comparison), *reference.Get(),
                    playerAccent, view.playerComparison ? .32f : 0.0f);
                auto& shape = sample.sex == Sex::female ? renderer.feminine : renderer.straight;
                b.figure->SetStartPoint(Point2F());
                b.figure->SetEndPoint(Point2F(0, 200));
                Figure(*shape.Get(), targetX, ground, static_cast<float>(layout.target), *b.figure.Get(), p.accent, p.glow);
                Line(left, ground, right, ground, Ink(shadowInk, .22f), 1.5f);

                const auto caption = [&](std::wstring_view value, float center, double shift, unsigned color) {
                    const auto text = renderer.Text(value, Font::pill, 105);
                    const auto x = left + static_cast<float>(CaptionCenter(width, text.width, center, shift));
                    Center(text, x, ground + 12, color);
                };
                caption(view.targetCaption, targetCenter, layout.targetShift, p.accent);
                caption(view.comparisonCaption, refCenter, layout.comparisonShift, view.playerComparison ? playerLow : p.soft);
            }

            void Button(D2D1_RECT_F box, std::wstring_view label, bool grow, bool enabled, bool pressed, const Palette& p, ThemeBrushes& b) const
            {
                const float x = (box.left + box.right) / 2;
                const float y = (box.top + box.bottom) / 2 + (pressed ? 1.0f : 0.0f);
                if (pressed) {
                    const auto inset = (box.right - box.left) * .02f;
                    box = RectF(box.left + inset, box.top + 1.8f, box.right - inset, box.bottom + .2f);
                    Outline(box, 20, Ink(p.high, p.ring), 6);
                    Outline(RectF(box.left - 2, box.top + 2, box.right + 2, box.bottom + 5), 21, Ink(p.low, p.glow * .5f), 4);
                } else if (enabled) {
                    Round(RectF(box.left, box.top + 2, box.right, box.bottom + 3), 20, Ink(
                        grow ? p.low : shadowInk, grow ? p.glow * .45f : .05f));
                }
                if (!enabled) {
                    Round(box, 20, Ink(shadowInk, .07f));
                } else if (grow || pressed) {
                    Gradient(box, 20, *(grow ? b.grow.Get() : b.accent.Get()));
                    Outline(RectF(box.left + .5f, box.top + .5f, box.right - .5f, box.bottom - .5f), 20,
                        Ink(lightInk, .24f), 1);
                    if (pressed) Round(box, 20, Ink(lightInk, .07f));
                } else {
                    Round(box, 20, Ink(lightInk, .72f));
                    Outline(box, 20, Ink(p.accent, p.strong), 1.5f);
                }

                const auto color = !enabled ? shadowInk : grow || pressed ? lightInk : p.accent;
                const auto opacity = enabled ? 1.0f : .32f;
                const auto text = renderer.Text(label, Font::action, box.right - box.left - 28);
                const auto left = x - (text.width + 18) / 2;
                const auto ax = left + 6.5f;
                const auto direction = grow ? 1.0f : -1.0f;
                auto* ink = Ink(color, opacity);
                auto* stroke = renderer.roundStroke.Get();
                Line(ax, y + 3.9f * direction, ax, y - 3.9f * direction, ink, 1.8f, stroke);
                Line(ax - 3.4f, y - .5f * direction, ax, y - 3.9f * direction, ink, 1.8f, stroke);
                Line(ax + 3.4f, y - .5f * direction, ax, y - 3.9f * direction, ink, 1.8f, stroke);
                Label(text, left + 18, y - text.height / 2, color, opacity);
            }

            void Navigation() const
            {
                auto* ink = Ink(lightInk, .55f);
                auto* stroke = renderer.roundStroke.Get();
                for (const auto offset : {-3.06f, 0.0f, 3.06f}) {
                    const auto x = 68 + offset;
                    Line(x, 527.5f, x, 534.5f, ink, 1.3f, stroke);
                }
                Outline(RectF(131.625f, 526.625f, 140.375f, 535.375f), 3.15f, ink, 1.3f);
                Line(205.75f, 527, 201.8f, 531, ink, 1.4f, stroke);
                Line(201.8f, 531, 205.75f, 535, ink, 1.4f, stroke);
            }

            void PaintPreview(const Language& language) const
            {
                // Keep the shipped layout and background art, including the
                // silhouettes and buttons. The points follow the original DDS.
                target.SetTransform(Matrix3x2F::Scale(surface.size.width / 512.0f, surface.size.height / 1024.0f));
                target.DrawBitmap(renderer.PreviewArt(surface), RectF(0, 0, 512, 1024));
                target.SetTransform(Matrix3x2F::Scale(surface.size.width / 256.0f, surface.size.height / 512.0f));
                const auto text = [&](TextKey key, Font font, float x, float y, float width, unsigned color) {
                    Center(renderer.Text(Utf8ToWide(language.Text(key)), font, width), x / 2, y / 2, color);
                };
                Label(renderer.Text(L"9:00 AM", Font::clock), 16, 8, 0xc8c9cc);
                text(TextKey::preview_ready, Font::pill, 438, 85, 37, lightInk);
                text(TextKey::preview_title, Font::emptyName, 256, 219, 175, 0xbf1d59);
                Round(RectF(93, 123, 163, 140.5f), 8.75f, Ink(0xeedce5));
                text(TextKey::preview_wait, Font::pill, 256, 263, 63, 0x9c1348);
                text(TextKey::preview_current, Font::pill, 158, 746, 68, 0xbf1d59);
                text(TextKey::preview_baseline, Font::pill, 354, 746, 68, 0x9a5f76);
                text(TextKey::preview_mode, Font::pill, 181, 812, 68, 0x9a5f76);
                text(TextKey::preview_standby, Font::pill, 329, 812, 68, 0x9a5f76);
                text(TextKey::hud_grow, Font::action, 174, 890, 67, lightInk);
                text(TextKey::hud_shrink, Font::action, 409, 890, 68, 0xbf1d59);
            }

            void Paint(const HudSnapshot& sample, const ScreenPresentation& view) const
            {
                const auto index = static_cast<std::size_t>(view.theme);
                const auto& p = palettes[index];
                auto& brushes = surface.themes[index];
                target.SetTransform(surface.transform);
                target.Clear(ColorF(0x000000));
                Bar(view, p, brushes);

                const auto card = RectF(4, 65, 268, 514);
                Gradient(card, 22, *brushes.card.Get());
                surface.cardLight->SetCenter(Point2F(136, 65));
                surface.cardLight->SetRadiusX(264 * .85f);
                surface.cardLight->SetRadiusY(449 * .38f);
                Round(card, 22, surface.cardLight.Get());
                Outline(RectF(4.5f, 65.5f, 267.5f, 513.5f), 22, Ink(lightInk, .67f), 1);

                Hero(sample, view, p, brushes);
                Stage(sample, view, p, brushes);
                Round(RectF(16, 428, 256, 453), 13, Ink(shadowInk, .055f));
                Pills({Pill{view.mode, view.modeEmphasis}, Pill{view.step, view.stepEmphasis}, Pill{view.goal}},
                    440.5f, p, brushes, true);
                constexpr float growRight = 16 + (240 - 8) * (1.25f / 2.25f);
                Button(RectF(16, 462, growRight, 502), view.growLabel, true, !view.growDisabled, view.growActive, p, brushes);
                Button(RectF(growRight + 8, 462, 256, 502), view.shrinkLabel, false, !view.shrinkDisabled, view.shrinkActive, p, brushes);
                Navigation();
            }
        };

        Pixels Draw(const HudSnapshot& sample, SurfaceSize size)
        {
            const auto count = PixelCount(size);
            const auto presentation = PresentScreen(sample);
            for (int attempt = 0; attempt < 2; ++attempt) {
                auto& surface = SurfaceFor(size);
                auto& target = *surface.target.Get();
                target.BeginDraw();
                try {
                    const Canvas canvas{*this, surface, target};
                    if (sample.screenPreview) canvas.PaintPreview(sample.english.Get());
                    else canvas.Paint(sample, presentation);
                } catch (...) {
                    if (target.EndDraw() == D2DERR_RECREATE_TARGET) surface = {};
                    throw;
                }
                const auto result = target.EndDraw();
                if (result == D2DERR_RECREATE_TARGET && attempt == 0) {
                    surface = {};
                    continue;
                }
                Check(result, "draw screen");
                Pixels pixels(count);
                Check(surface.bitmap->CopyPixels(nullptr, size.width * bytesPerPixel, count * bytesPerPixel,
                    reinterpret_cast<BYTE*>(pixels.data())), "read WIC bitmap");
                for (auto& pixel : pixels) pixel |= 0xFF000000u;
                return pixels;
            }
            throw std::runtime_error("could not recreate WIC render target");
        }
    };

    ScreenRenderer::ScreenRenderer(std::filesystem::path previewArt) : impl_(std::make_unique<Impl>(std::move(previewArt))) {}
    ScreenRenderer::~ScreenRenderer() = default;

    Pixels ScreenRenderer::Draw(const HudSnapshot& sample, SurfaceSize size) { return impl_->Draw(sample, size); }

    Pixels DrawScreen(const HudSnapshot& sample, SurfaceSize size)
    {
        thread_local ScreenRenderer renderer;
        return renderer.Draw(sample, size);
    }

    Pixels DrawGrid(SurfaceSize size)
    {
        Pixels pixels(PixelCount(size));
        constexpr std::uint32_t corners[]{0xFFFF0000u, 0xFF00FF00u, 0xFF0000FFu, 0xFFFFFF00u};
        for (unsigned y = 0; y < size.height; ++y) {
            const auto row = y * 16 / size.height;
            for (unsigned x = 0; x < size.width; ++x) {
                const auto col = x * 8 / size.width;
                auto color = (row + col) % 2 != 0 ? 0xFF141414u : 0xFFF0F0F0u;
                if ((row == 0 || row == 15) && (col == 0 || col == 7)) {
                    color = corners[(row == 15 ? 2 : 0) + (col == 7 ? 1 : 0)];
                }
                pixels[y * size.width + x] = color;
            }
        }
        return pixels;
    }

    void SwapBgraToRgba(Pixels& pixels) noexcept
    {
        for (auto& p : pixels) p = (p & 0xFF00FF00u) | ((p & 0xFFu) << 16) | ((p >> 16) & 0xFFu);
    }

    std::vector<Pixels> BuildMipChain(const Pixels& pixels, SurfaceSize size)
    {
        return BuildMipChain(Pixels(pixels), size);
    }

    std::vector<Pixels> BuildMipChain(Pixels&& pixels, SurfaceSize size)
    {
        VerifyPixels(pixels, size);
        std::vector<Pixels> levels;
        levels.push_back(std::move(pixels));
        auto [w, h] = size;
        while (w > 1 || h > 1) {
            const auto nextW = std::max(1u, w / 2);
            const auto nextH = std::max(1u, h / 2);
            Pixels level(nextW * nextH);
            const auto& source = levels.back();
            for (unsigned y = 0; y < nextH; ++y) {
                const auto row = y * 2 * w;
                const auto row2 = std::min(y * 2 + 1, h - 1) * w;
                for (unsigned x = 0; x < nextW; ++x) {
                    const auto x2 = std::min(x * 2 + 1, w - 1);
                    const auto a = source[row + x * 2], b = source[row + x2];
                    const auto c = source[row2 + x * 2], d = source[row2 + x2];
                    // Two 16-bit lanes sum red and blue independently and avoid channel carries.
                    constexpr std::uint32_t redBlue = 0x00FF00FFu;
                    const auto rb = ((a & redBlue) + (b & redBlue) + (c & redBlue) + (d & redBlue) + 0x00020002u) >> 2;
                    const auto g = ((a & 0xFF00u) + (b & 0xFF00u) + (c & 0xFF00u) + (d & 0xFF00u) + 0x200u) >> 2;
                    level[y * nextW + x] = 0xFF000000u | (rb & redBlue) | (g & 0xFF00u);
                }
            }
            levels.push_back(std::move(level));
            w = nextW;
            h = nextH;
        }
        return levels;
    }

    void SaveBitmap(const std::filesystem::path& path, const Pixels& pixels, SurfaceSize size)
    {
        const auto bytes = VerifyPixels(pixels, size);
        BITMAPINFOHEADER info{};
        info.biSize = sizeof(info);
        info.biWidth = static_cast<LONG>(size.width);
        info.biHeight = -static_cast<LONG>(size.height);
        info.biPlanes = 1;
        info.biBitCount = 32;
        BITMAPFILEHEADER file{};
        file.bfType = 0x4D42;
        file.bfOffBits = sizeof(file) + sizeof(info);
        file.bfSize = file.bfOffBits + bytes;
        std::ofstream stream(path, std::ios::binary | std::ios::trunc);
        stream.write(reinterpret_cast<const char*>(&file), sizeof(file));
        stream.write(reinterpret_cast<const char*>(&info), sizeof(info));
        stream.write(reinterpret_cast<const char*>(pixels.data()), bytes);
        if (!stream) throw std::runtime_error("could not write screen bitmap");
    }

    void SavePng(const std::filesystem::path& path, const Pixels& pixels, SurfaceSize size)
    {
        const auto bytes = VerifyPixels(pixels, size);
        const Apartment apartment;
        const auto wic = WicFactory();
        ComPtr<IWICStream> stream;
        Check(wic->CreateStream(stream.GetAddressOf()), "create PNG stream");
        Check(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE), "open PNG");
        ComPtr<IWICBitmapEncoder> encoder;
        Check(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.GetAddressOf()), "create PNG encoder");
        Check(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache), "initialize PNG encoder");
        ComPtr<IWICBitmapFrameEncode> frame;
        Check(encoder->CreateNewFrame(frame.GetAddressOf(), nullptr), "create PNG frame");
        Check(frame->Initialize(nullptr), "initialize PNG frame");
        Check(frame->SetSize(size.width, size.height), "size PNG frame");
        auto format = GUID_WICPixelFormat32bppBGRA;
        Check(frame->SetPixelFormat(&format), "set PNG pixel format");
        if (format != GUID_WICPixelFormat32bppBGRA) throw std::runtime_error("PNG encoder did not accept BGRA");
        Check(frame->WritePixels(size.height, size.width * bytesPerPixel, bytes,
            reinterpret_cast<BYTE*>(const_cast<std::uint32_t*>(pixels.data()))), "write PNG pixels");
        Check(frame->Commit(), "commit PNG frame");
        Check(encoder->Commit(), "commit PNG");
    }
}
