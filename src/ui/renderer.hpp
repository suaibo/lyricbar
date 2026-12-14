#pragma once

#include "lyrics/models.hpp"

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace lyricbar::ui {

struct RenderState {
    // Current lyric content
    lyrics::ActiveLyricState lyric;
    // Outgoing line for smooth crossfade
    std::wstring prevText;
    std::wstring prevTranslation;
    float lineTransition = 1.0f; // 0.0 -> 1.0 cubic ease-out

    // Track metadata fallback (shown when paused / no lyrics / instrumental gap)
    std::wstring trackTitle;
    std::wstring trackArtist;
    bool isPlaying = false;
    bool hasMedia = false;
    bool isSpotify = false;

    // Visual toggles & theme
    bool darkTheme = true;
    bool showAlbumCover = true;
    bool showTranslation = true;
    bool wordByWordKaraoke = true;
    bool isHovered = false;
    bool coverHovered = false;
    float hoverAlpha = 0.0f; // 0..1 smooth hover fade
    bool dragUnlocked = false;

    // Transient offset toast (e.g. "+200ms")
    std::wstring toastText;
    float toastAlpha = 0.0f;

    // Animation clock in seconds
    double timeSec = 0.0;
};

class TaskbarRenderer {
public:
    TaskbarRenderer();
    ~TaskbarRenderer();

    TaskbarRenderer(const TaskbarRenderer&) = delete;
    TaskbarRenderer& operator=(const TaskbarRenderer&) = delete;

    bool initialize();
    void shutdown();

    // Resizes the offscreen 32-bit premultiplied BGRA surface
    bool resize(int pixelWidth, int pixelHeight, float dpi);

    // Downscales (Fant filter) and uploads album cover into a compact 96x96 bitmap
    void setAlbumArtBytes(const std::vector<uint8_t>& imageBytes);
    void clearAlbumArt();

    // Zero-copy render directly into caller's 32-bit premultiplied BGRA DIB buffer
    bool renderToBuffer(const RenderState& state, uint8_t* dstPixels, size_t dstBufferBytes);

    // Convenience render into internal buffer (used for --render-preview PNG export)
    bool render(const RenderState& state);

    const uint8_t* pixels() const;
    int pixelWidth() const;
    int pixelHeight() const;
    float dpi() const;

    bool hitTestCover(float xDip, float yDip, bool showAlbumCover) const;
    bool saveToPng(const std::wstring& path, bool compositePreviewBackdrop = false, bool darkTheme = true) const;

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

} // namespace lyricbar::ui
