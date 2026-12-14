#include "ui/renderer.hpp"

#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <objidl.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace lyricbar::ui {

namespace {

template <typename T>
void safeRelease(T*& ptr) {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

float easeOutCubic(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    float inv = 1.0f - t;
    return 1.0f - inv * inv * inv;
}

D2D1_COLOR_F rgba(float r, float g, float b, float a = 1.0f) {
    return D2D1::ColorF(r, g, b, a);
}

IStream* createMemoryStream(const std::vector<uint8_t>& bytes) {
    if (bytes.empty()) return nullptr;
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes.size());
    if (!hMem) return nullptr;
    void* dst = GlobalLock(hMem);
    if (!dst) {
        GlobalFree(hMem);
        return nullptr;
    }
    std::memcpy(dst, bytes.data(), bytes.size());
    GlobalUnlock(hMem);

    IStream* stream = nullptr;
    if (FAILED(CreateStreamOnHGlobal(hMem, TRUE, &stream))) {
        GlobalFree(hMem);
        return nullptr;
    }
    return stream;
}

} // namespace

struct TaskbarRenderer::Impl {
    ID2D1Factory* d2dFactory = nullptr;
    IDWriteFactory* dwriteFactory = nullptr;
    IWICImagingFactory* wicFactory = nullptr;

    IDWriteTextFormat* primaryFormat = nullptr;
    IDWriteTextFormat* secondaryFormat = nullptr;
    IDWriteTextFormat* toastFormat = nullptr;

    IWICBitmap* wicTarget = nullptr;
    ID2D1RenderTarget* rt = nullptr;
    ID2D1SolidColorBrush* sharedBrush = nullptr; // Reused across all solid fills/strokes

    // Compact 96x96 max album art (36 KB RAM instead of multi-MB full-res)
    IWICBitmap* albumWicSmall = nullptr;
    ID2D1Bitmap* albumBitmap = nullptr;
    D2D1_COLOR_F accentColor = D2D1::ColorF(0.95f, 0.72f, 0.22f, 1.0f);
    bool hasCustomCover = false;

    // Cached text layouts to avoid re-shaping fonts 60 times/sec
    std::wstring cachedPrimaryText;
    IDWriteTextLayout* cachedPrimaryLayout = nullptr;
    DWRITE_TEXT_METRICS cachedPrimaryMetrics{};

    std::wstring cachedSecondaryText;
    IDWriteTextLayout* cachedSecondaryLayout = nullptr;
    DWRITE_TEXT_METRICS cachedSecondaryMetrics{};

    std::wstring cachedPrevPrimaryText;
    IDWriteTextLayout* cachedPrevPrimaryLayout = nullptr;
    DWRITE_TEXT_METRICS cachedPrevPrimaryMetrics{};

    std::wstring cachedPrevSecondaryText;
    IDWriteTextLayout* cachedPrevSecondaryLayout = nullptr;
    DWRITE_TEXT_METRICS cachedPrevSecondaryMetrics{};

    // Cached cover clip geometry (rebuilt only on resize)
    ID2D1RoundedRectangleGeometry* coverClipGeo = nullptr;
    float cachedClipX = -1.0f;
    float cachedClipY = -1.0f;
    float cachedClipSize = -1.0f;

    int widthPx = 0;
    int heightPx = 0;
    float dpi = 96.0f;
    std::vector<uint8_t> previewPixelBuffer; // Only allocated when render() / saveToPng() is called

    float coverX = 7.0f;
    float coverY = 7.0f;
    float coverSize = 32.0f;

    void releaseRenderTarget() {
        safeRelease(sharedBrush);
        safeRelease(albumBitmap);
        safeRelease(rt);
        safeRelease(wicTarget);
    }

    void releaseLayoutCache() {
        safeRelease(cachedPrimaryLayout);
        safeRelease(cachedSecondaryLayout);
        safeRelease(cachedPrevPrimaryLayout);
        safeRelease(cachedPrevSecondaryLayout);
        cachedPrimaryText.clear();
        cachedSecondaryText.clear();
        cachedPrevPrimaryText.clear();
        cachedPrevSecondaryText.clear();
    }

    ID2D1SolidColorBrush* brush(D2D1_COLOR_F color) {
        if (!sharedBrush && rt) {
            rt->CreateSolidColorBrush(color, &sharedBrush);
        }
        if (sharedBrush) {
            sharedBrush->SetColor(color);
        }
        return sharedBrush;
    }

    ID2D1RoundedRectangleGeometry* getCoverClipGeometry(float x, float y, float size, float radius) {
        if (coverClipGeo &&
            std::abs(cachedClipX - x) < 0.05f &&
            std::abs(cachedClipY - y) < 0.05f &&
            std::abs(cachedClipSize - size) < 0.05f) {
            return coverClipGeo;
        }
        safeRelease(coverClipGeo);
        D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(D2D1::RectF(x, y, x + size, y + size), radius, radius);
        if (SUCCEEDED(d2dFactory->CreateRoundedRectangleGeometry(rr, &coverClipGeo))) {
            cachedClipX = x;
            cachedClipY = y;
            cachedClipSize = size;
        }
        return coverClipGeo;
    }

    IDWriteTextLayout* getOrCreateLayout(
        const std::wstring& text,
        IDWriteTextFormat* fmt,
        float maxH,
        std::wstring& cacheStr,
        IDWriteTextLayout*& cacheLayout,
        DWRITE_TEXT_METRICS& cacheMetrics) {
        if (text.empty()) return nullptr;
        if (cacheLayout && cacheStr == text) {
            return cacheLayout;
        }
        safeRelease(cacheLayout);
        cacheStr = text;
        if (SUCCEEDED(dwriteFactory->CreateTextLayout(
                text.c_str(),
                static_cast<UINT32>(text.size()),
                fmt,
                4096.0f,
                maxH,
                &cacheLayout)) && cacheLayout) {
            cacheLayout->GetMetrics(&cacheMetrics);
        }
        return cacheLayout;
    }

    bool rebuildAlbumBitmap() {
        safeRelease(albumBitmap);
        if (!rt || !albumWicSmall) return false;
        HRESULT hr = rt->CreateBitmapFromWicBitmap(albumWicSmall, nullptr, &albumBitmap);
        return SUCCEEDED(hr);
    }

    void extractAccentColor(IWICBitmap* bmp) {
        if (!bmp) return;
        UINT w = 0, h = 0;
        if (FAILED(bmp->GetSize(&w, &h)) || w == 0 || h == 0) return;

        WICRect rc{0, 0, static_cast<INT>(w), static_cast<INT>(h)};
        IWICBitmapLock* lock = nullptr;
        if (FAILED(bmp->Lock(&rc, WICBitmapLockRead, &lock)) || !lock) return;

        UINT stride = 0, bufSize = 0;
        BYTE* data = nullptr;
        if (SUCCEEDED(lock->GetStride(&stride)) && SUCCEEDED(lock->GetDataPointer(&bufSize, &data)) && data) {
            double rSum = 0, gSum = 0, bSum = 0, wSum = 0;
            UINT stepX = std::max<UINT>(1, w / 12);
            UINT stepY = std::max<UINT>(1, h / 12);
            for (UINT y = 0; y < h; y += stepY) {
                const BYTE* row = data + y * stride;
                for (UINT x = 0; x < w; x += stepX) {
                    const BYTE* px = row + x * 4;
                    float b = px[0] / 255.0f;
                    float g = px[1] / 255.0f;
                    float r = px[2] / 255.0f;
                    float mx = std::max({r, g, b});
                    float mn = std::min({r, g, b});
                    float sat = (mx > 0.01f) ? (mx - mn) / mx : 0.0f;
                    float weight = 0.25f + sat * 2.5f;
                    rSum += r * weight;
                    gSum += g * weight;
                    bSum += b * weight;
                    wSum += weight;
                }
            }
            if (wSum > 0.0) {
                accentColor = rgba(
                    static_cast<float>(rSum / wSum),
                    static_cast<float>(gSum / wSum),
                    static_cast<float>(bSum / wSum),
                    1.0f);
            }
        }
        lock->Release();
    }

    void drawProceduralCover(float x, float y, float size, float radius) {
        D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(D2D1::RectF(x, y, x + size, y + size), radius, radius);

        D2D1_GRADIENT_STOP stops[2] = {
            {0.0f, rgba(0.99f, 0.80f, 0.24f, 1.0f)},
            {1.0f, rgba(0.95f, 0.63f, 0.16f, 1.0f)}
        };
        ID2D1GradientStopCollection* stopCol = nullptr;
        ID2D1LinearGradientBrush* bgBrush = nullptr;
        if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 2, &stopCol))) {
            rt->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(x, y), D2D1::Point2F(x + size, y + size)),
                stopCol,
                &bgBrush);
        }
        if (bgBrush) {
            rt->FillRoundedRectangle(rr, bgBrush);
            bgBrush->Release();
        }
        safeRelease(stopCol);

        auto* clipGeo = getCoverClipGeometry(x, y, size, radius);
        if (clipGeo) {
            rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), clipGeo), nullptr);

            if (auto* b = brush(rgba(1.0f, 0.96f, 0.84f, 0.92f))) {
                D2D1_ELLIPSE e1 = D2D1::Ellipse(D2D1::Point2F(x + size * 0.42f, y + size * 0.78f), size * 0.48f, size * 0.36f);
                rt->FillEllipse(e1, b);
            }

            if (auto* b = brush(rgba(0.11f, 0.64f, 0.31f, 0.95f))) {
                float bw = size * 0.10f;
                float gap = size * 0.05f;
                float bx = x + size * 0.46f;
                float by = y + size * 0.88f;
                float heights[3] = {size * 0.24f, size * 0.38f, size * 0.29f};
                for (int i = 0; i < 3; ++i) {
                    float rx = bx + i * (bw + gap);
                    rt->FillRoundedRectangle(
                        D2D1::RoundedRect(D2D1::RectF(rx, by - heights[i], rx + bw, by), bw * 0.4f, bw * 0.4f),
                        b);
                }
            }

            rt->PopLayer();
        }
    }

    void drawCover(const RenderState& state, float x, float y, float size) {
        const float radius = std::clamp(size * 0.21f, 4.0f, 7.5f);
        D2D1_RECT_F rect = D2D1::RectF(x, y, x + size, y + size);
        D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(rect, radius, radius);

        // Soft ambient color halo behind album art
        D2D1_GRADIENT_STOP glowStops[2] = {
            {0.0f, rgba(accentColor.r, accentColor.g, accentColor.b, state.darkTheme ? 0.30f : 0.18f)},
            {1.0f, rgba(accentColor.r, accentColor.g, accentColor.b, 0.0f)}
        };
        ID2D1GradientStopCollection* glowCol = nullptr;
        ID2D1RadialGradientBrush* glowBrush = nullptr;
        if (SUCCEEDED(rt->CreateGradientStopCollection(glowStops, 2, &glowCol))) {
            D2D1_POINT_2F center = D2D1::Point2F(x + size * 0.5f, y + size * 0.5f);
            rt->CreateRadialGradientBrush(
                D2D1::RadialGradientBrushProperties(center, D2D1::Point2F(0, 0), size * 0.72f, size * 0.72f),
                glowCol,
                &glowBrush);
        }
        if (glowBrush) {
            rt->FillEllipse(
                D2D1::Ellipse(D2D1::Point2F(x + size * 0.5f, y + size * 0.5f), size * 0.72f, size * 0.72f),
                glowBrush);
            glowBrush->Release();
        }
        safeRelease(glowCol);

        if (hasCustomCover && albumBitmap) {
            if (auto* clipGeo = getCoverClipGeometry(x, y, size, radius)) {
                rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), clipGeo), nullptr);
                rt->DrawBitmap(albumBitmap, rect, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                rt->PopLayer();
            }
        } else {
            drawProceduralCover(x, y, size, radius);
        }

        // Hover playback control overlay
        if (state.hoverAlpha > 0.02f) {
            float overlayAlpha = state.hoverAlpha * (state.coverHovered ? 0.58f : 0.36f);
            if (auto* b = brush(rgba(0.0f, 0.0f, 0.0f, overlayAlpha))) {
                rt->FillRoundedRectangle(rr, b);
            }
            if (auto* glyph = brush(rgba(1.0f, 1.0f, 1.0f, state.hoverAlpha * 0.95f))) {
                float cx = x + size * 0.5f;
                float cy = y + size * 0.5f;
                if (state.isPlaying) {
                    float bw = size * 0.11f;
                    float bh = size * 0.36f;
                    float gap = size * 0.09f;
                    rt->FillRoundedRectangle(
                        D2D1::RoundedRect(D2D1::RectF(cx - gap * 0.5f - bw, cy - bh * 0.5f, cx - gap * 0.5f, cy + bh * 0.5f), 1.2f, 1.2f),
                        glyph);
                    rt->FillRoundedRectangle(
                        D2D1::RoundedRect(D2D1::RectF(cx + gap * 0.5f, cy - bh * 0.5f, cx + gap * 0.5f + bw, cy + bh * 0.5f), 1.2f, 1.2f),
                        glyph);
                } else {
                    ID2D1PathGeometry* tri = nullptr;
                    if (SUCCEEDED(d2dFactory->CreatePathGeometry(&tri))) {
                        ID2D1GeometrySink* sink = nullptr;
                        if (SUCCEEDED(tri->Open(&sink))) {
                            float s = size * 0.19f;
                            sink->BeginFigure(D2D1::Point2F(cx - s * 0.65f, cy - s), D2D1_FIGURE_BEGIN_FILLED);
                            sink->AddLine(D2D1::Point2F(cx + s * 1.15f, cy));
                            sink->AddLine(D2D1::Point2F(cx - s * 0.65f, cy + s));
                            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                            sink->Close();
                            sink->Release();
                        }
                        rt->FillGeometry(tri, glyph);
                        tri->Release();
                    }
                }
            }
        }

        // Crisp subtle rim highlight
        if (auto* rim = brush(state.darkTheme ? rgba(1.0f, 1.0f, 1.0f, 0.16f) : rgba(0.0f, 0.0f, 0.0f, 0.10f))) {
            D2D1_ROUNDED_RECT insetRr = D2D1::RoundedRect(
                D2D1::RectF(x + 0.5f, y + 0.5f, x + size - 0.5f, y + size - 0.5f),
                std::max(1.0f, radius - 0.5f),
                std::max(1.0f, radius - 0.5f));
            rt->DrawRoundedRectangle(insetRr, rim, 1.0f);
        }
    }

    float computeKaraokeSweepX(
        IDWriteTextLayout* layout,
        const lyrics::ActiveLyricState& lyric,
        float textWidth) {
        if (!layout || lyric.text.empty()) return 0.0f;
        if (!lyric.isWordTimed) {
            return std::clamp(lyric.overallProgress, 0.0f, 1.0f) * textWidth;
        }

        uint32_t maxIdx = static_cast<uint32_t>(lyric.text.size());
        uint32_t startIdx = std::min(lyric.activeUnitIndex, maxIdx);
        uint32_t endIdx = std::min(startIdx + lyric.activeUnitLength, maxIdx);

        if (startIdx >= maxIdx) return textWidth;

        float x0 = 0.0f, y0 = 0.0f;
        DWRITE_HIT_TEST_METRICS m0{};
        layout->HitTestTextPosition(startIdx, FALSE, &x0, &y0, &m0);

        if (endIdx <= startIdx) return x0;

        float x1 = x0, y1 = y0;
        DWRITE_HIT_TEST_METRICS m1{};
        if (endIdx >= maxIdx) {
            x1 = textWidth;
        } else {
            layout->HitTestTextPosition(endIdx, FALSE, &x1, &y1, &m1);
        }

        return x0 + (x1 - x0) * std::clamp(lyric.unitFraction, 0.0f, 1.0f);
    }

    void drawLyricBlock(
        IDWriteTextLayout* primaryLayout,
        const DWRITE_TEXT_METRICS& pm,
        IDWriteTextLayout* secondaryLayout,
        const DWRITE_TEXT_METRICS& sm,
        const lyrics::ActiveLyricState* karaokeState,
        const RenderState& state,
        float textLeft,
        float textAvailWidth,
        float heightDip,
        float yShift,
        float opacity) {
        if (!primaryLayout || opacity <= 0.01f) return;

        bool showSub = state.showTranslation && (secondaryLayout != nullptr);
        bool useKaraoke = (karaokeState != nullptr) && state.wordByWordKaraoke && state.isPlaying;

        float sweepLocalX = pm.width;
        if (useKaraoke) {
            sweepLocalX = computeKaraokeSweepX(primaryLayout, *karaokeState, pm.width);
        }

        float scrollX = 0.0f;
        if (pm.width > textAvailWidth) {
            float maxScroll = pm.width - textAvailWidth + 8.0f;
            if (useKaraoke) {
                scrollX = std::clamp(sweepLocalX - textAvailWidth * 0.42f, 0.0f, maxScroll);
            } else {
                double cycle = std::fmod(state.timeSec * 22.0, static_cast<double>(maxScroll * 2.0f + 40.0f));
                if (cycle < 20.0) scrollX = 0.0f;
                else if (cycle < 20.0 + maxScroll) scrollX = static_cast<float>(cycle - 20.0);
                else if (cycle < 40.0 + maxScroll) scrollX = maxScroll;
                else scrollX = std::max(0.0f, maxScroll - static_cast<float>(cycle - (40.0 + maxScroll)));
            }
        }

        float primaryY = 0.0f;
        float secondaryY = 0.0f;
        if (showSub) {
            float lineGap = 1.0f;
            float totalH = pm.height + lineGap + sm.height;
            primaryY = (heightDip - totalH) * 0.5f - 0.5f + yShift;
            secondaryY = primaryY + pm.height + lineGap;
        } else {
            primaryY = (heightDip - pm.height) * 0.5f + yShift;
        }

        D2D1_RECT_F clipRect = D2D1::RectF(textLeft, 0.0f, textLeft + textAvailWidth, heightDip);
        bool needLeftFade = scrollX > 1.0f;
        bool needRightFade = (pm.width - scrollX) > textAvailWidth + 1.0f || (showSub && sm.width > textAvailWidth + 1.0f);
        bool needLayer = (opacity < 0.99f) || needLeftFade || needRightFade;

        ID2D1LinearGradientBrush* maskBrush = nullptr;
        ID2D1GradientStopCollection* maskStops = nullptr;
        if (needLeftFade || needRightFade) {
            float fadeFrac = std::min(0.12f, 18.0f / std::max(1.0f, textAvailWidth));
            D2D1_GRADIENT_STOP stops[4] = {
                {0.0f, rgba(1, 1, 1, needLeftFade ? 0.0f : 1.0f)},
                {fadeFrac, rgba(1, 1, 1, 1.0f)},
                {1.0f - fadeFrac, rgba(1, 1, 1, 1.0f)},
                {1.0f, rgba(1, 1, 1, needRightFade ? 0.0f : 1.0f)}
            };
            if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 4, &maskStops))) {
                rt->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(
                        D2D1::Point2F(textLeft, 0.0f),
                        D2D1::Point2F(textLeft + textAvailWidth, 0.0f)),
                    maskStops,
                    &maskBrush);
            }
        }

        if (needLayer) {
            D2D1_LAYER_PARAMETERS layerParams = D2D1::LayerParameters(
                clipRect,
                nullptr,
                D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                D2D1::IdentityMatrix(),
                opacity,
                maskBrush,
                D2D1_LAYER_OPTIONS_NONE);
            rt->PushLayer(layerParams, nullptr);
        } else {
            rt->PushAxisAlignedClip(clipRect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        }

        float drawX = textLeft - scrollX;

        if (state.darkTheme) {
            if (auto* shadow = brush(rgba(0.0f, 0.0f, 0.0f, 0.34f))) {
                rt->DrawTextLayout(D2D1::Point2F(drawX, primaryY + 1.0f), primaryLayout, shadow);
            }
        }

        D2D1_COLOR_F activeColor = state.darkTheme
            ? rgba(0.98f, 0.99f, 1.0f, state.isPlaying ? 0.98f : 0.78f)
            : rgba(0.07f, 0.08f, 0.11f, state.isPlaying ? 0.96f : 0.74f);
        D2D1_COLOR_F upcomingColor = state.darkTheme
            ? rgba(0.92f, 0.94f, 0.98f, 0.44f)
            : rgba(0.10f, 0.11f, 0.15f, 0.38f);

        if (useKaraoke) {
            float feather = 7.5f;
            float gx0 = drawX + sweepLocalX - feather;
            float gx1 = drawX + sweepLocalX + feather;
            D2D1_GRADIENT_STOP kStops[2] = {
                {0.0f, activeColor},
                {1.0f, upcomingColor}
            };
            ID2D1GradientStopCollection* kCol = nullptr;
            ID2D1LinearGradientBrush* kBrush = nullptr;
            if (SUCCEEDED(rt->CreateGradientStopCollection(kStops, 2, &kCol))) {
                rt->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(D2D1::Point2F(gx0, 0.0f), D2D1::Point2F(gx1, 0.0f)),
                    kCol,
                    &kBrush);
            }
            if (kBrush) {
                rt->DrawTextLayout(D2D1::Point2F(drawX, primaryY), primaryLayout, kBrush);
                kBrush->Release();
            }
            safeRelease(kCol);
        } else if (auto* solid = brush(activeColor)) {
            rt->DrawTextLayout(D2D1::Point2F(drawX, primaryY), primaryLayout, solid);
        }

        if (showSub) {
            D2D1_COLOR_F subColor = state.darkTheme
                ? rgba(0.88f, 0.90f, 0.94f, state.isPlaying ? 0.66f : 0.50f)
                : rgba(0.12f, 0.13f, 0.18f, state.isPlaying ? 0.62f : 0.46f);
            if (auto* subBrush = brush(subColor)) {
                rt->DrawTextLayout(D2D1::Point2F(textLeft, secondaryY), secondaryLayout, subBrush);
            }
        }

        if (needLayer) {
            rt->PopLayer();
        } else {
            rt->PopAxisAlignedClip();
        }
        safeRelease(maskBrush);
        safeRelease(maskStops);
    }

    bool drawScene(const RenderState& state) {
        if (!rt || !wicTarget) return false;

        const float scale = dpi / 96.0f;
        const float widthDip = static_cast<float>(widthPx) / scale;
        const float heightDip = static_cast<float>(heightPx) / scale;

        rt->BeginDraw();
        rt->Clear(D2D1::ColorF(0, 0, 0, 0));

        float pillAlpha = std::max(state.hoverAlpha, state.dragUnlocked ? 0.65f : 0.0f);
        if (pillAlpha > 0.01f) {
            D2D1_ROUNDED_RECT pill = D2D1::RoundedRect(
                D2D1::RectF(1.0f, 3.0f, widthDip - 1.0f, heightDip - 3.0f), 8.0f, 8.0f);
            if (auto* fill = brush(state.darkTheme ? rgba(1.0f, 1.0f, 1.0f, 0.075f * pillAlpha)
                                                   : rgba(0.0f, 0.0f, 0.0f, 0.055f * pillAlpha))) {
                rt->FillRoundedRectangle(pill, fill);
            }
            if (auto* stroke = brush(state.dragUnlocked
                    ? rgba(0.38f, 0.72f, 1.0f, 0.55f)
                    : (state.darkTheme ? rgba(1.0f, 1.0f, 1.0f, 0.11f * pillAlpha)
                                       : rgba(0.0f, 0.0f, 0.0f, 0.09f * pillAlpha)))) {
                rt->DrawRoundedRectangle(pill, stroke, 1.0f);
            }
        }

        float textLeft = 10.0f;
        if (state.showAlbumCover) {
            coverSize = std::clamp(heightDip - 14.0f, 24.0f, 34.0f);
            coverX = 7.0f;
            coverY = (heightDip - coverSize) * 0.5f;
            drawCover(state, coverX, coverY, coverSize);
            textLeft = coverX + coverSize + 10.0f;
        }

        float textAvailWidth = std::max(40.0f, widthDip - textLeft - 10.0f);

        std::wstring primary = state.lyric.text;
        std::wstring secondary = state.lyric.translation;
        const lyrics::ActiveLyricState* karaokePtr = &state.lyric;

        if (primary.empty()) {
            karaokePtr = nullptr;
            if (state.hasMedia && !state.trackTitle.empty()) {
                primary = state.trackTitle;
                secondary = state.trackArtist;
            } else {
                primary = L"LyricBar";
                secondary = L"等待 Spotify 或媒体播放 · 右键设置";
            }
        }

        float t = easeOutCubic(state.lineTransition);
        if (t < 0.99f && !state.prevText.empty() && state.prevText != primary) {
            auto* prevPL = getOrCreateLayout(state.prevText, primaryFormat, 32.0f, cachedPrevPrimaryText, cachedPrevPrimaryLayout, cachedPrevPrimaryMetrics);
            auto* prevSL = getOrCreateLayout(state.prevTranslation, secondaryFormat, 24.0f, cachedPrevSecondaryText, cachedPrevSecondaryLayout, cachedPrevSecondaryMetrics);
            drawLyricBlock(prevPL, cachedPrevPrimaryMetrics, prevSL, cachedPrevSecondaryMetrics, nullptr, state, textLeft, textAvailWidth, heightDip, -5.5f * t, 1.0f - t);
        }

        auto* curPL = getOrCreateLayout(primary, primaryFormat, 32.0f, cachedPrimaryText, cachedPrimaryLayout, cachedPrimaryMetrics);
        auto* curSL = getOrCreateLayout(secondary, secondaryFormat, 24.0f, cachedSecondaryText, cachedSecondaryLayout, cachedSecondaryMetrics);
        drawLyricBlock(curPL, cachedPrimaryMetrics, curSL, cachedSecondaryMetrics, karaokePtr, state, textLeft, textAvailWidth, heightDip, 5.5f * (1.0f - t), t);

        // Delicate breathing dots during instrumental interlude while playing
        if (state.lyric.inInstrumentalGap && state.isPlaying && state.hasMedia) {
            float baseX = widthDip - 26.0f;
            float baseY = heightDip * 0.5f;
            for (int i = 0; i < 3; ++i) {
                float phase = static_cast<float>(std::sin(state.timeSec * 3.4 - i * 0.75)) * 0.5f + 0.5f;
                float a = 0.25f + 0.55f * phase;
                D2D1_COLOR_F dotColor = state.isSpotify
                    ? rgba(0.11f, 0.78f, 0.38f, a)
                    : (state.darkTheme ? rgba(1.0f, 1.0f, 1.0f, a) : rgba(0.12f, 0.14f, 0.18f, a));
                if (auto* b = brush(dotColor)) {
                    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(baseX + i * 6.5f, baseY), 1.8f, 1.8f), b);
                }
            }
        }

        // Transient offset toast pill (top-right)
        if (state.toastAlpha > 0.02f && !state.toastText.empty() && toastFormat) {
            float bw = 58.0f;
            float bh = 16.0f;
            float bx = widthDip - bw - 6.0f;
            float by = 4.0f;
            D2D1_ROUNDED_RECT toastRect = D2D1::RoundedRect(D2D1::RectF(bx, by, bx + bw, by + bh), 5.0f, 5.0f);

            if (auto* bg = brush(state.darkTheme ? rgba(0.10f, 0.11f, 0.15f, 0.86f * state.toastAlpha)
                                                 : rgba(0.96f, 0.97f, 0.99f, 0.90f * state.toastAlpha))) {
                rt->FillRoundedRectangle(toastRect, bg);
            }
            if (auto* fg = brush(state.darkTheme ? rgba(1.0f, 1.0f, 1.0f, 0.92f * state.toastAlpha)
                                                 : rgba(0.10f, 0.11f, 0.15f, 0.92f * state.toastAlpha))) {
                rt->DrawText(
                    state.toastText.c_str(),
                    static_cast<UINT32>(state.toastText.size()),
                    toastFormat,
                    D2D1::RectF(bx, by, bx + bw, by + bh),
                    fg);
            }
        }

        return SUCCEEDED(rt->EndDraw());
    }
};

TaskbarRenderer::TaskbarRenderer() : impl_(new Impl()) {}

TaskbarRenderer::~TaskbarRenderer() {
    shutdown();
    delete impl_;
}

bool TaskbarRenderer::initialize() {
    if (impl_->d2dFactory) return true;

    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &impl_->d2dFactory))) return false;
    if (FAILED(DWriteCreateFactory(
            DWRITE_FACTORY_TYPE_SHARED,
            __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(&impl_->dwriteFactory)))) {
        return false;
    }
    if (FAILED(CoCreateInstance(
            CLSID_WICImagingFactory,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&impl_->wicFactory)))) {
        return false;
    }

    impl_->dwriteFactory->CreateTextFormat(
        L"Segoe UI Variable Text",
        nullptr,
        DWRITE_FONT_WEIGHT_SEMI_BOLD,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        13.5f,
        L"zh-CN",
        &impl_->primaryFormat);
    if (impl_->primaryFormat) {
        impl_->primaryFormat->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        impl_->primaryFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    }

    impl_->dwriteFactory->CreateTextFormat(
        L"Segoe UI Variable Text",
        nullptr,
        DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        10.8f,
        L"zh-CN",
        &impl_->secondaryFormat);
    if (impl_->secondaryFormat) {
        impl_->secondaryFormat->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        impl_->secondaryFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    }

    impl_->dwriteFactory->CreateTextFormat(
        L"Segoe UI Variable Text",
        nullptr,
        DWRITE_FONT_WEIGHT_MEDIUM,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        9.5f,
        L"en-US",
        &impl_->toastFormat);
    if (impl_->toastFormat) {
        impl_->toastFormat->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        impl_->toastFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        impl_->toastFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    return impl_->primaryFormat && impl_->secondaryFormat;
}

void TaskbarRenderer::shutdown() {
    impl_->releaseLayoutCache();
    safeRelease(impl_->coverClipGeo);
    impl_->releaseRenderTarget();
    safeRelease(impl_->albumWicSmall);
    safeRelease(impl_->toastFormat);
    safeRelease(impl_->secondaryFormat);
    safeRelease(impl_->primaryFormat);
    safeRelease(impl_->wicFactory);
    safeRelease(impl_->dwriteFactory);
    safeRelease(impl_->d2dFactory);
}

bool TaskbarRenderer::resize(int pixelWidth, int pixelHeight, float dpi) {
    if (pixelWidth <= 0 || pixelHeight <= 0) return false;
    if (impl_->widthPx == pixelWidth && impl_->heightPx == pixelHeight && std::abs(impl_->dpi - dpi) < 0.1f && impl_->rt) {
        return true;
    }

    impl_->releaseRenderTarget();
    impl_->widthPx = pixelWidth;
    impl_->heightPx = pixelHeight;
    impl_->dpi = dpi;

    HRESULT hr = impl_->wicFactory->CreateBitmap(
        static_cast<UINT>(pixelWidth),
        static_cast<UINT>(pixelHeight),
        GUID_WICPixelFormat32bppPBGRA,
        WICBitmapCacheOnLoad,
        &impl_->wicTarget);
    if (FAILED(hr) || !impl_->wicTarget) return false;

    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        dpi,
        dpi);

    hr = impl_->d2dFactory->CreateWicBitmapRenderTarget(impl_->wicTarget, props, &impl_->rt);
    if (FAILED(hr) || !impl_->rt) return false;

    impl_->rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    impl_->rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

    if (impl_->hasCustomCover && impl_->albumWicSmall) {
        impl_->rebuildAlbumBitmap();
    }
    return true;
}

void TaskbarRenderer::setAlbumArtBytes(const std::vector<uint8_t>& imageBytes) {
    clearAlbumArt();
    if (!impl_->wicFactory || imageBytes.empty()) return;

    IStream* stream = createMemoryStream(imageBytes);
    if (!stream) return;

    IWICBitmapDecoder* decoder = nullptr;
    HRESULT hr = impl_->wicFactory->CreateDecoderFromStream(
        stream, nullptr, WICDecodeMetadataCacheOnLoad, &decoder);
    stream->Release();
    if (FAILED(hr) || !decoder) return;

    IWICBitmapFrameDecode* frame = nullptr;
    if (SUCCEEDED(decoder->GetFrame(0, &frame)) && frame) {
        // High-quality Fant downscale to 96x96 max -> crisp on 32px covers, only 36 KB RAM!
        constexpr UINT kTargetSz = 96;
        IWICBitmapScaler* scaler = nullptr;
        IWICBitmapSource* source = frame;
        if (SUCCEEDED(impl_->wicFactory->CreateBitmapScaler(&scaler)) && scaler) {
            if (SUCCEEDED(scaler->Initialize(frame, kTargetSz, kTargetSz, WICBitmapInterpolationModeFant))) {
                source = scaler;
            }
        }

        IWICFormatConverter* conv = nullptr;
        if (SUCCEEDED(impl_->wicFactory->CreateFormatConverter(&conv)) && conv) {
            if (SUCCEEDED(conv->Initialize(
                    source,
                    GUID_WICPixelFormat32bppPBGRA,
                    WICBitmapDitherTypeNone,
                    nullptr,
                    0.0,
                    WICBitmapPaletteTypeCustom))) {
                IWICBitmap* wicBmp = nullptr;
                if (SUCCEEDED(impl_->wicFactory->CreateBitmapFromSource(
                        conv, WICBitmapCacheOnLoad, &wicBmp)) && wicBmp) {
                    impl_->albumWicSmall = wicBmp;
                    impl_->hasCustomCover = true;
                    impl_->extractAccentColor(wicBmp);
                    impl_->rebuildAlbumBitmap();
                }
            }
            conv->Release();
        }
        safeRelease(scaler);
        frame->Release();
    }
    decoder->Release();
}

void TaskbarRenderer::clearAlbumArt() {
    safeRelease(impl_->albumBitmap);
    safeRelease(impl_->albumWicSmall);
    impl_->hasCustomCover = false;
    impl_->accentColor = rgba(0.95f, 0.72f, 0.22f, 1.0f);
}

bool TaskbarRenderer::renderToBuffer(const RenderState& state, uint8_t* dstPixels, size_t dstBufferBytes) {
    if (!dstPixels || !impl_->drawScene(state)) return false;
    WICRect copyRect{0, 0, impl_->widthPx, impl_->heightPx};
    UINT stride = static_cast<UINT>(impl_->widthPx * 4);
    return SUCCEEDED(impl_->wicTarget->CopyPixels(&copyRect, stride, static_cast<UINT>(dstBufferBytes), dstPixels));
}

bool TaskbarRenderer::render(const RenderState& state) {
    size_t needed = static_cast<size_t>(impl_->widthPx) * static_cast<size_t>(impl_->heightPx) * 4;
    if (impl_->previewPixelBuffer.size() != needed) {
        impl_->previewPixelBuffer.resize(needed);
    }
    return renderToBuffer(state, impl_->previewPixelBuffer.data(), impl_->previewPixelBuffer.size());
}

const uint8_t* TaskbarRenderer::pixels() const {
    return impl_->previewPixelBuffer.empty() ? nullptr : impl_->previewPixelBuffer.data();
}

int TaskbarRenderer::pixelWidth() const { return impl_->widthPx; }
int TaskbarRenderer::pixelHeight() const { return impl_->heightPx; }
float TaskbarRenderer::dpi() const { return impl_->dpi; }

bool TaskbarRenderer::hitTestCover(float xDip, float yDip, bool showAlbumCover) const {
    if (!showAlbumCover) return false;
    return xDip >= impl_->coverX && xDip <= impl_->coverX + impl_->coverSize &&
           yDip >= impl_->coverY && yDip <= impl_->coverY + impl_->coverSize;
}

bool TaskbarRenderer::saveToPng(const std::wstring& path, bool compositePreviewBackdrop, bool darkTheme) const {
    if (!impl_->wicFactory || impl_->previewPixelBuffer.empty()) return false;

    std::vector<uint8_t> outBuf = impl_->previewPixelBuffer;
    if (compositePreviewBackdrop) {
        const uint8_t bgB = darkTheme ? 38 : 238;
        const uint8_t bgG = darkTheme ? 29 : 241;
        const uint8_t bgR = darkTheme ? 28 : 246;
        for (size_t i = 0; i < outBuf.size(); i += 4) {
            uint8_t b = outBuf[i + 0];
            uint8_t g = outBuf[i + 1];
            uint8_t r = outBuf[i + 2];
            uint8_t a = outBuf[i + 3];
            uint8_t invA = static_cast<uint8_t>(255 - a);
            outBuf[i + 0] = static_cast<uint8_t>(std::min(255, b + (bgB * invA) / 255));
            outBuf[i + 1] = static_cast<uint8_t>(std::min(255, g + (bgG * invA) / 255));
            outBuf[i + 2] = static_cast<uint8_t>(std::min(255, r + (bgR * invA) / 255));
            outBuf[i + 3] = 255;
        }
    }

    IWICStream* stream = nullptr;
    if (FAILED(impl_->wicFactory->CreateStream(&stream)) || !stream) return false;
    if (FAILED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE))) {
        stream->Release();
        return false;
    }

    IWICBitmapEncoder* encoder = nullptr;
    bool ok = false;
    if (SUCCEEDED(impl_->wicFactory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) && encoder) {
        if (SUCCEEDED(encoder->Initialize(stream, WICBitmapEncoderNoCache))) {
            IWICBitmapFrameEncode* frame = nullptr;
            if (SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && frame) {
                if (SUCCEEDED(frame->Initialize(nullptr)) &&
                    SUCCEEDED(frame->SetSize(static_cast<UINT>(impl_->widthPx), static_cast<UINT>(impl_->heightPx)))) {
                    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
                    frame->SetPixelFormat(&fmt);
                    UINT stride = static_cast<UINT>(impl_->widthPx * 4);
                    if (SUCCEEDED(frame->WritePixels(static_cast<UINT>(impl_->heightPx), stride, static_cast<UINT>(outBuf.size()), outBuf.data())) &&
                        SUCCEEDED(frame->Commit()) &&
                        SUCCEEDED(encoder->Commit())) {
                        ok = true;
                    }
                }
                frame->Release();
            }
        }
        encoder->Release();
    }
    stream->Release();
    return ok;
}

} // namespace lyricbar::ui
