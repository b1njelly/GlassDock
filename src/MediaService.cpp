#include "MediaService.h"

#include <unknwn.h>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>

#include <shcore.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <thread>

using Microsoft::WRL::ComPtr;
using winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSession;
using winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionManager;
using winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionPlaybackStatus;
namespace Streams = winrt::Windows::Storage::Streams;

namespace gd {

namespace {

// Cover aus dem WinRT-Stream dekodieren: mittig quadratisch zuschneiden, auf px skalieren
bool DecodeCover(const Streams::IRandomAccessStreamWithContentType& stream, UINT px, std::vector<std::uint32_t>& out)
{
    ComPtr<IStream> istream;
    if (FAILED(CreateStreamOverRandomAccessStream(winrt::get_unknown(stream), IID_PPV_ARGS(&istream))))
        return false;

    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) ||
        FAILED(wic->CreateDecoderFromStream(istream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)))
        return false;

    UINT width = 0;
    UINT height = 0;
    if (FAILED(frame->GetSize(&width, &height)) || width == 0 || height == 0)
        return false;
    const UINT side = std::min(width, height);
    const WICRect crop{static_cast<INT>((width - side) / 2), static_cast<INT>((height - side) / 2),
                       static_cast<INT>(side), static_cast<INT>(side)};

    ComPtr<IWICBitmapClipper> clipper;
    ComPtr<IWICBitmapScaler> scaler;
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(wic->CreateBitmapClipper(&clipper)) || FAILED(clipper->Initialize(frame.Get(), &crop)) ||
        FAILED(wic->CreateBitmapScaler(&scaler)) ||
        FAILED(scaler->Initialize(clipper.Get(), px, px, WICBitmapInterpolationModeFant)) ||
        FAILED(wic->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(scaler.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr,
                                     0.0, WICBitmapPaletteTypeCustom)))
        return false;

    out.assign(static_cast<std::size_t>(px) * px, 0);
    return SUCCEEDED(converter->CopyPixels(nullptr, px * 4, px * px * 4, reinterpret_cast<BYTE*>(out.data())));
}

} // namespace

struct MediaService::Impl
{
    HWND owner = nullptr;
    UINT coverPx = 72;
    std::thread thread;
    HANDLE stopEvent = nullptr;
    std::atomic<bool> stopping{false};

    mutable std::mutex infoMutex; // schützt info
    MediaInfo info;

    std::mutex sessionMutex; // schützt session + Tokens
    GlobalSystemMediaTransportControlsSessionManager manager{nullptr};
    GlobalSystemMediaTransportControlsSession session{nullptr};
    winrt::event_token managerToken{};
    winrt::event_token propertiesToken{};
    winrt::event_token playbackToken{};

    std::mutex refreshMutex; // Refresh nie parallel
    std::wstring coverKey;
    std::uint64_t coverCounter = 0;

    void Run()
    {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        try
        {
            manager = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
            managerToken = manager.CurrentSessionChanged([this](auto&&, auto&&) {
                AttachSession();
                Refresh();
            });
            AttachSession();
            Refresh();
        }
        catch (...)
        {
            // Keine Mediensteuerung verfügbar -> Anzeige bleibt einfach leer
        }

        WaitForSingleObject(stopEvent, INFINITE);

        try
        {
            std::lock_guard lock(sessionMutex);
            DetachSessionLocked();
            if (manager)
                manager.CurrentSessionChanged(managerToken);
        }
        catch (...)
        {
        }
        {
            std::lock_guard refresh(refreshMutex); // laufende Aktualisierung abwarten
            std::lock_guard lock(sessionMutex);
            session = nullptr;
            manager = nullptr;
        }
        winrt::uninit_apartment();
    }

    void DetachSessionLocked()
    {
        if (session)
        {
            session.MediaPropertiesChanged(propertiesToken);
            session.PlaybackInfoChanged(playbackToken);
        }
        session = nullptr;
    }

    void AttachSession()
    {
        if (stopping)
            return;
        try
        {
            std::lock_guard lock(sessionMutex);
            DetachSessionLocked();
            session = manager.GetCurrentSession();
            if (session)
            {
                propertiesToken = session.MediaPropertiesChanged([this](auto&&, auto&&) { Refresh(); });
                playbackToken = session.PlaybackInfoChanged([this](auto&&, auto&&) { Refresh(); });
            }
        }
        catch (...)
        {
        }
    }

    GlobalSystemMediaTransportControlsSession CurrentSession()
    {
        std::lock_guard lock(sessionMutex);
        return session;
    }

    // Läuft auf Thread-Pool-Threads (MTA) -> .get() ist hier erlaubt
    void Refresh()
    {
        if (stopping)
            return;
        std::lock_guard refresh(refreshMutex);

        MediaInfo next;
        try
        {
            if (const auto s = CurrentSession())
            {
                next.active = true;
                next.sourceApp = s.SourceAppUserModelId().c_str();

                const auto playback = s.GetPlaybackInfo();
                next.playing = playback.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing;
                const auto controls = playback.Controls();
                next.canNext = controls.IsNextEnabled();
                next.canPrevious = controls.IsPreviousEnabled();

                const auto props = s.TryGetMediaPropertiesAsync().get();
                next.title = props.Title().c_str();
                next.artist = props.Artist().c_str();

                // Cover nur neu laden, wenn sich der Titel geändert hat (oder noch keins da ist)
                const std::wstring key = next.sourceApp + L"|" + next.title + L"|" + next.artist;
                if (key == coverKey)
                {
                    std::lock_guard lock(infoMutex);
                    next.cover = info.cover;
                    next.coverSize = info.coverSize;
                    next.coverId = info.coverId;
                }
                else if (const auto thumb = props.Thumbnail())
                {
                    const auto stream = thumb.OpenReadAsync().get();
                    if (DecodeCover(stream, coverPx, next.cover))
                    {
                        next.coverSize = coverPx;
                        next.coverId = ++coverCounter;
                        coverKey = key; // erst bei Erfolg merken: das Cover kommt manchmal später
                    }
                }
            }
        }
        catch (...)
        {
            // Sitzung während der Abfrage verschwunden o. Ä. -> mit dem stehen, was wir haben
        }

        {
            std::lock_guard lock(infoMutex);
            info = std::move(next);
        }
        if (!stopping)
            PostMessageW(owner, MediaService::kChangedMessage, 0, 0);
    }
};

MediaService::MediaService() : impl_(std::make_unique<Impl>()) {}

MediaService::~MediaService()
{
    Stop();
}

void MediaService::Start(HWND owner, UINT coverPx)
{
    if (impl_->thread.joinable())
        return;
    impl_->owner = owner;
    impl_->coverPx = coverPx;
    impl_->stopping = false;
    impl_->stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!impl_->stopEvent)
        return;
    impl_->thread = std::thread([impl = impl_.get()] { impl->Run(); });
}

void MediaService::Stop()
{
    if (!impl_ || !impl_->thread.joinable())
        return;
    impl_->stopping = true;
    SetEvent(impl_->stopEvent);
    impl_->thread.join();
    CloseHandle(impl_->stopEvent);
    impl_->stopEvent = nullptr;
}

MediaInfo MediaService::Snapshot() const
{
    std::lock_guard lock(impl_->infoMutex);
    return impl_->info;
}

void MediaService::TogglePlayPause()
{
    try
    {
        if (const auto s = impl_->CurrentSession())
            s.TryTogglePlayPauseAsync(); // nicht warten (UI-Thread)
    }
    catch (...)
    {
    }
}

void MediaService::Next()
{
    try
    {
        if (const auto s = impl_->CurrentSession())
            s.TrySkipNextAsync();
    }
    catch (...)
    {
    }
}

void MediaService::Previous()
{
    try
    {
        if (const auto s = impl_->CurrentSession())
            s.TrySkipPreviousAsync();
    }
    catch (...)
    {
    }
}

} // namespace gd
