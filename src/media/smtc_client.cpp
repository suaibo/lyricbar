#include "media/smtc_client.hpp"

#include "util/text.hpp"

#include <windows.h>
#include <inspectable.h>
#include <roapi.h>
#include <winstring.h>

#include <algorithm>
#include <cstring>

namespace lyricbar::media {

namespace {

// Official Windows SDK WinRT ABI IIDs
constexpr GUID IID_IAsyncInfo = {0x00000036, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
constexpr GUID IID_ISmtcManagerStatics = {0x2050c4ee, 0x11a0, 0x57de, {0xae, 0xd7, 0xc9, 0x7c, 0x70, 0x33, 0x82, 0x45}};
constexpr GUID IID_IRandomAccessStream = {0x905a0fe1, 0xbc53, 0x11df, {0x8c, 0x49, 0x00, 0x1e, 0x4f, 0xc6, 0x86, 0xda}};
constexpr GUID IID_IInputStream = {0x905a0fe2, 0xbc53, 0x11df, {0x8c, 0x49, 0x00, 0x1e, 0x4f, 0xc6, 0x86, 0xda}};
constexpr GUID IID_IBufferFactory = {0x71af914d, 0xc10f, 0x484b, {0xbc, 0x50, 0x14, 0xbc, 0x62, 0x3b, 0x3a, 0x27}};
constexpr GUID IID_IBufferByteAccess = {0x905a0fef, 0xbc53, 0x11df, {0x8c, 0x49, 0x00, 0x1e, 0x4f, 0xc6, 0x86, 0xda}};

enum class AsyncStatus : int32_t {
    Started = 0,
    Completed = 1,
    Canceled = 2,
    Error = 3
};

struct IAsyncInfoAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Id(uint32_t* id) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Status(AsyncStatus* status) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ErrorCode(HRESULT* errorCode) = 0;
    virtual HRESULT STDMETHODCALLTYPE Cancel() = 0;
    virtual HRESULT STDMETHODCALLTYPE Close() = 0;
};

template <typename TResult>
struct IAsyncOperationAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE put_Completed(IUnknown* handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Completed(IUnknown** handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetResults(TResult* results) = 0;
};

template <typename TResult, typename TProgress>
struct IAsyncOperationWithProgressAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE put_Progress(IUnknown* handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Progress(IUnknown** handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Completed(IUnknown* handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Completed(IUnknown** handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetResults(TResult* results) = 0;
};

struct IBufferAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Capacity(uint32_t* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Length(uint32_t* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Length(uint32_t value) = 0;
};

struct IBufferFactoryAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Create(uint32_t capacity, IBufferAbi** value) = 0;
};

struct IBufferByteAccessAbi : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Buffer(uint8_t** value) = 0;
};

struct IInputStreamAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE ReadAsync(
        IBufferAbi* buffer,
        uint32_t count,
        int32_t options,
        IAsyncOperationWithProgressAbi<IBufferAbi*, uint32_t>** operation) = 0;
};

struct IRandomAccessStreamAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Size(uint64_t* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Size(uint64_t value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetInputStreamAt(uint64_t position, IInputStreamAbi** stream) = 0;
};

struct IRandomAccessStreamReferenceAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE OpenReadAsync(IAsyncOperationAbi<IInspectable*>** operation) = 0;
};

struct ISmtcMediaPropertiesAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Title(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Subtitle(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AlbumArtist(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Artist(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AlbumTitle(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_TrackNumber(int32_t* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Genres(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AlbumTrackCount(int32_t* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_PlaybackType(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Thumbnail(IRandomAccessStreamReferenceAbi** value) = 0;
};

struct ISmtcTimelinePropertiesAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_StartTime(int64_t* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_EndTime(int64_t* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_MinSeekTime(int64_t* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_MaxSeekTime(int64_t* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Position(int64_t* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_LastUpdatedTime(int64_t* value) = 0;
};

struct ISmtcPlaybackInfoAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Controls(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_PlaybackStatus(int32_t* value) = 0;
};

struct ISmtcSessionAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_SourceAppUserModelId(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryGetMediaPropertiesAsync(IAsyncOperationAbi<ISmtcMediaPropertiesAbi*>** operation) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetTimelineProperties(ISmtcTimelinePropertiesAbi** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPlaybackInfo(ISmtcPlaybackInfoAbi** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryPlayAsync(IAsyncOperationAbi<boolean>** operation) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryPauseAsync(IAsyncOperationAbi<boolean>** operation) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryStopAsync(IAsyncOperationAbi<boolean>** operation) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryRecordAsync(IAsyncOperationAbi<boolean>** operation) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryFastForwardAsync(IAsyncOperationAbi<boolean>** operation) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryRewindAsync(IAsyncOperationAbi<boolean>** operation) = 0;
    virtual HRESULT STDMETHODCALLTYPE TrySkipNextAsync(IAsyncOperationAbi<boolean>** operation) = 0;
    virtual HRESULT STDMETHODCALLTYPE TrySkipPreviousAsync(IAsyncOperationAbi<boolean>** operation) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryChangeChannelUpAsync(IAsyncOperationAbi<boolean>** operation) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryChangeChannelDownAsync(IAsyncOperationAbi<boolean>** operation) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryTogglePlayPauseAsync(IAsyncOperationAbi<boolean>** operation) = 0;
};

struct ISmtcManagerAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE GetCurrentSession(ISmtcSessionAbi** result) = 0;
};

struct ISmtcManagerStaticsAbi : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE RequestAsync(IAsyncOperationAbi<ISmtcManagerAbi*>** operation) = 0;
};

struct HStringGuard {
    HSTRING h = nullptr;
    explicit HStringGuard(std::wstring_view s) {
        WindowsCreateString(s.data(), static_cast<UINT32>(s.size()), &h);
    }
    ~HStringGuard() {
        if (h) WindowsDeleteString(h);
    }
};

std::string hstringToUtf8(HSTRING h) {
    if (!h) return {};
    UINT32 len = 0;
    const wchar_t* raw = WindowsGetStringRawBuffer(h, &len);
    if (!raw || len == 0) return {};
    return util::wideToUtf8(std::wstring_view(raw, len));
}

bool waitAsync(IInspectable* op, DWORD timeoutMs = 2500) {
    if (!op) return false;
    IAsyncInfoAbi* info = nullptr;
    if (FAILED(op->QueryInterface(IID_IAsyncInfo, reinterpret_cast<void**>(&info))) || !info) {
        return false;
    }
    DWORD start = GetTickCount();
    AsyncStatus status = AsyncStatus::Started;
    while (true) {
        if (FAILED(info->get_Status(&status))) {
            info->Release();
            return false;
        }
        if (status != AsyncStatus::Started) break;
        if (GetTickCount() - start > timeoutMs) {
            info->Cancel();
            info->Release();
            return false;
        }
        Sleep(5);
    }
    info->Release();
    return status == AsyncStatus::Completed;
}

int64_t currentUtcFileTime100ns() {
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER ui{};
    ui.LowPart = ft.dwLowDateTime;
    ui.HighPart = ft.dwHighDateTime;
    return static_cast<int64_t>(ui.QuadPart);
}

std::vector<uint8_t> readThumbnailBytes(IRandomAccessStreamReferenceAbi* thumbRef) {
    std::vector<uint8_t> out;
    if (!thumbRef) return out;

    IAsyncOperationAbi<IInspectable*>* openOp = nullptr;
    if (FAILED(thumbRef->OpenReadAsync(&openOp)) || !openOp) return out;
    if (!waitAsync(openOp, 2000)) {
        openOp->Release();
        return out;
    }

    IInspectable* streamInsp = nullptr;
    HRESULT hr = openOp->GetResults(&streamInsp);
    openOp->Release();
    if (FAILED(hr) || !streamInsp) return out;

    IRandomAccessStreamAbi* ras = nullptr;
    hr = streamInsp->QueryInterface(IID_IRandomAccessStream, reinterpret_cast<void**>(&ras));
    streamInsp->Release();
    if (FAILED(hr) || !ras) return out;

    uint64_t size = 0;
    if (FAILED(ras->get_Size(&size)) || size == 0 || size > 8 * 1024 * 1024) {
        ras->Release();
        return out;
    }

    IInputStreamAbi* inStream = nullptr;
    if (FAILED(ras->GetInputStreamAt(0, &inStream)) || !inStream) {
        ras->Release();
        return out;
    }
    ras->Release();

    HStringGuard bufClass(L"Windows.Storage.Streams.Buffer");
    IBufferFactoryAbi* bufFactory = nullptr;
    if (FAILED(RoGetActivationFactory(bufClass.h, IID_IBufferFactory, reinterpret_cast<void**>(&bufFactory))) || !bufFactory) {
        inStream->Release();
        return out;
    }

    uint32_t capacity = static_cast<uint32_t>(size);
    IBufferAbi* buffer = nullptr;
    if (FAILED(bufFactory->Create(capacity, &buffer)) || !buffer) {
        bufFactory->Release();
        inStream->Release();
        return out;
    }
    bufFactory->Release();

    IAsyncOperationWithProgressAbi<IBufferAbi*, uint32_t>* readOp = nullptr;
    if (SUCCEEDED(inStream->ReadAsync(buffer, capacity, 0, &readOp)) && readOp) {
        if (waitAsync(readOp, 2000)) {
            IBufferAbi* resultBuf = nullptr;
            if (SUCCEEDED(readOp->GetResults(&resultBuf)) && resultBuf) {
                uint32_t readLen = 0;
                if (SUCCEEDED(resultBuf->get_Length(&readLen)) && readLen > 0) {
                    IBufferByteAccessAbi* byteAccess = nullptr;
                    if (SUCCEEDED(resultBuf->QueryInterface(IID_IBufferByteAccess, reinterpret_cast<void**>(&byteAccess))) && byteAccess) {
                        uint8_t* ptr = nullptr;
                        if (SUCCEEDED(byteAccess->Buffer(&ptr)) && ptr) {
                            out.assign(ptr, ptr + readLen);
                        }
                        byteAccess->Release();
                    }
                }
                resultBuf->Release();
            }
        }
        readOp->Release();
    }

    buffer->Release();
    inStream->Release();
    return out;
}

} // namespace

struct SmtcClient::Impl {
    bool roInitialized = false;
    ISmtcManagerAbi* manager = nullptr;
    std::string lastTrackKey;
};

SmtcClient::SmtcClient() : impl_(new Impl()) {}

SmtcClient::~SmtcClient() {
    shutdown();
    delete impl_;
}

bool SmtcClient::initialize() {
    if (impl_->manager) return true;

    HRESULT hr = RoInitialize(RO_INIT_MULTITHREADED);
    if (SUCCEEDED(hr)) {
        impl_->roInitialized = true;
    } else if (hr != RPC_E_CHANGED_MODE) {
        return false;
    }

    HStringGuard className(L"Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager");
    ISmtcManagerStaticsAbi* statics = nullptr;
    hr = RoGetActivationFactory(className.h, IID_ISmtcManagerStatics, reinterpret_cast<void**>(&statics));
    if (FAILED(hr) || !statics) return false;

    IAsyncOperationAbi<ISmtcManagerAbi*>* reqOp = nullptr;
    hr = statics->RequestAsync(&reqOp);
    statics->Release();
    if (FAILED(hr) || !reqOp) return false;

    if (!waitAsync(reqOp, 3000)) {
        reqOp->Release();
        return false;
    }

    hr = reqOp->GetResults(&impl_->manager);
    reqOp->Release();
    return SUCCEEDED(hr) && impl_->manager != nullptr;
}

void SmtcClient::shutdown() {
    if (impl_->manager) {
        impl_->manager->Release();
        impl_->manager = nullptr;
    }
    if (impl_->roInitialized) {
        RoUninitialize();
        impl_->roInitialized = false;
    }
}

MediaSnapshot SmtcClient::poll(bool forceFetchThumbnail) {
    MediaSnapshot snap;
    if (!impl_->manager && !initialize()) {
        return snap;
    }

    ISmtcSessionAbi* session = nullptr;
    if (FAILED(impl_->manager->GetCurrentSession(&session)) || !session) {
        impl_->lastTrackKey.clear();
        return snap;
    }

    snap.hasSession = true;

    HSTRING appIdH = nullptr;
    if (SUCCEEDED(session->get_SourceAppUserModelId(&appIdH)) && appIdH) {
        snap.sourceAppId = hstringToUtf8(appIdH);
        WindowsDeleteString(appIdH);
    }

    // Playback status
    ISmtcPlaybackInfoAbi* pbInfo = nullptr;
    if (SUCCEEDED(session->GetPlaybackInfo(&pbInfo)) && pbInfo) {
        int32_t st = 0;
        if (SUCCEEDED(pbInfo->get_PlaybackStatus(&st))) {
            snap.status = static_cast<PlaybackStatus>(st);
        }
        pbInfo->Release();
    }

    // Timeline properties
    ISmtcTimelinePropertiesAbi* timeline = nullptr;
    if (SUCCEEDED(session->GetTimelineProperties(&timeline)) && timeline) {
        int64_t pos100 = 0;
        int64_t end100 = 0;
        int64_t lastUpd = 0;
        timeline->get_Position(&pos100);
        timeline->get_EndTime(&end100);
        timeline->get_LastUpdatedTime(&lastUpd);
        timeline->Release();

        snap.rawPositionMs = std::max<int64_t>(0, pos100 / 10000);
        snap.durationMs = std::max<int64_t>(0, end100 / 10000);
        snap.lastUpdatedUtc100ns = lastUpd;

        int64_t liveMs = snap.rawPositionMs;
        if (snap.status == PlaybackStatus::Playing && lastUpd > 0) {
            int64_t elapsedMs = (currentUtcFileTime100ns() - lastUpd) / 10000;
            if (elapsedMs > 0 && elapsedMs < 3600000) {
                liveMs += elapsedMs;
            }
        }
        if (snap.durationMs > 0) {
            liveMs = std::min(liveMs, snap.durationMs);
        }
        snap.positionMs = std::max<int64_t>(0, liveMs);
    }

    // Media properties (title, artist, album, thumbnail)
    IAsyncOperationAbi<ISmtcMediaPropertiesAbi*>* propsOp = nullptr;
    if (SUCCEEDED(session->TryGetMediaPropertiesAsync(&propsOp)) && propsOp) {
        if (waitAsync(propsOp, 1500)) {
            ISmtcMediaPropertiesAbi* props = nullptr;
            if (SUCCEEDED(propsOp->GetResults(&props)) && props) {
                HSTRING hTitle = nullptr, hArtist = nullptr, hAlbum = nullptr;
                if (SUCCEEDED(props->get_Title(&hTitle)) && hTitle) {
                    snap.title = hstringToUtf8(hTitle);
                    WindowsDeleteString(hTitle);
                }
                if (SUCCEEDED(props->get_Artist(&hArtist)) && hArtist) {
                    snap.artist = hstringToUtf8(hArtist);
                    WindowsDeleteString(hArtist);
                }
                if (SUCCEEDED(props->get_AlbumTitle(&hAlbum)) && hAlbum) {
                    snap.album = hstringToUtf8(hAlbum);
                    WindowsDeleteString(hAlbum);
                }

                std::string trackKey = snap.title + "|" + snap.artist + "|" + snap.album;
                bool trackChanged = (trackKey != impl_->lastTrackKey);
                if (trackChanged || forceFetchThumbnail) {
                    impl_->lastTrackKey = trackKey;
                    IRandomAccessStreamReferenceAbi* thumbRef = nullptr;
                    if (SUCCEEDED(props->get_Thumbnail(&thumbRef)) && thumbRef) {
                        snap.thumbnailBytes = readThumbnailBytes(thumbRef);
                        thumbRef->Release();
                        snap.thumbnailUpdated = true;
                    }
                }
                props->Release();
            }
        }
        propsOp->Release();
    }

    session->Release();
    return snap;
}

bool SmtcClient::togglePlayPause() {
    if (!impl_->manager) return false;
    ISmtcSessionAbi* session = nullptr;
    if (FAILED(impl_->manager->GetCurrentSession(&session)) || !session) return false;
    IAsyncOperationAbi<boolean>* op = nullptr;
    bool ok = false;
    if (SUCCEEDED(session->TryTogglePlayPauseAsync(&op)) && op) {
        if (waitAsync(op, 1500)) {
            boolean res = 0;
            ok = SUCCEEDED(op->GetResults(&res)) && res != 0;
        }
        op->Release();
    }
    session->Release();
    return ok;
}

bool SmtcClient::skipNext() {
    if (!impl_->manager) return false;
    ISmtcSessionAbi* session = nullptr;
    if (FAILED(impl_->manager->GetCurrentSession(&session)) || !session) return false;
    IAsyncOperationAbi<boolean>* op = nullptr;
    bool ok = false;
    if (SUCCEEDED(session->TrySkipNextAsync(&op)) && op) {
        if (waitAsync(op, 1500)) {
            boolean res = 0;
            ok = SUCCEEDED(op->GetResults(&res)) && res != 0;
        }
        op->Release();
    }
    session->Release();
    return ok;
}

bool SmtcClient::skipPrevious() {
    if (!impl_->manager) return false;
    ISmtcSessionAbi* session = nullptr;
    if (FAILED(impl_->manager->GetCurrentSession(&session)) || !session) return false;
    IAsyncOperationAbi<boolean>* op = nullptr;
    bool ok = false;
    if (SUCCEEDED(session->TrySkipPreviousAsync(&op)) && op) {
        if (waitAsync(op, 1500)) {
            boolean res = 0;
            ok = SUCCEEDED(op->GetResults(&res)) && res != 0;
        }
        op->Release();
    }
    session->Release();
    return ok;
}

} // namespace lyricbar::media
