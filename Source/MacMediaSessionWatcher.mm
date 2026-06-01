#include "MacMediaSessionWatcher.h"

#import <CoreFoundation/CoreFoundation.h>
#import <dispatch/dispatch.h>

#include <atomic>
#include <chrono>
#include <dlfcn.h>
#include <memory>
#include <string>
#include <thread>
#include <utility>

namespace
{
    constexpr auto kMediaRemotePath = "/System/Library/PrivateFrameworks/MediaRemote.framework/MediaRemote";
    constexpr uint32_t kMediaRemoteCommandPlay = 0;
    constexpr uint32_t kMediaRemoteCommandPause = 1;

    using GetNowPlayingInfo = void (*)(dispatch_queue_t, void (^)(CFDictionaryRef));
    using SendCommand = Boolean (*)(uint32_t, CFDictionaryRef);

    std::string getDictionaryString(CFDictionaryRef dictionary, CFStringRef key)
    {
        if (dictionary == nullptr)
            return {};

        const auto* value = CFDictionaryGetValue(dictionary, key);
        if (value == nullptr || CFGetTypeID(value) != CFStringGetTypeID())
            return {};

        const auto string = static_cast<CFStringRef>(value);
        const auto length = CFStringGetLength(string);
        const auto maxSize = CFStringGetMaximumSizeForEncoding(length, kCFStringEncodingUTF8) + 1;
        std::string result(static_cast<size_t>(maxSize), '\0');

        if (!CFStringGetCString(string, result.data(), maxSize, kCFStringEncodingUTF8))
            return {};

        result.resize(std::char_traits<char>::length(result.c_str()));
        return result;
    }

    struct NowPlayingQuery
    {
        NowPlayingQuery()
            : completed(dispatch_semaphore_create(0))
        {
        }

        dispatch_semaphore_t completed;
        std::string trackId;
    };
}

struct MacMediaSessionWatcher::Impl
{
    explicit Impl(TrackCallback callback)
        : onTrackChanged(std::move(callback))
    {
        frameworkHandle = dlopen(kMediaRemotePath, RTLD_LAZY);
        if (frameworkHandle != nullptr)
        {
            getNowPlayingInfo = reinterpret_cast<GetNowPlayingInfo>(
                dlsym(frameworkHandle, "MRMediaRemoteGetNowPlayingInfo"));
            sendCommand = reinterpret_cast<SendCommand>(
                dlsym(frameworkHandle, "MRMediaRemoteSendCommand"));
        }

        running.store(true, std::memory_order_release);
        worker = std::thread([this] { run(); });
    }

    ~Impl()
    {
        stop();
        if (frameworkHandle != nullptr)
            dlclose(frameworkHandle);
    }

    void setEnabled(bool enabled)
    {
        enabledFlag.store(enabled, std::memory_order_release);
    }

    void requestPause()
    {
        pendingPause.store(true, std::memory_order_release);
    }

    void requestPlay()
    {
        pendingPlay.store(true, std::memory_order_release);
    }

    void stop()
    {
        running.store(false, std::memory_order_release);
        if (worker.joinable())
            worker.join();
    }

private:
    std::string queryTrackId() const
    {
        if (getNowPlayingInfo == nullptr)
            return {};

        const auto query = std::make_shared<NowPlayingQuery>();
        getNowPlayingInfo(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^(CFDictionaryRef info)
        {
            query->trackId = getDictionaryString(
                info, CFSTR("kMRMediaRemoteNowPlayingInfoContentItemIdentifier"));

            if (query->trackId.empty())
            {
                const auto title = getDictionaryString(info, CFSTR("kMRMediaRemoteNowPlayingInfoTitle"));
                const auto artist = getDictionaryString(info, CFSTR("kMRMediaRemoteNowPlayingInfoArtist"));
                const auto album = getDictionaryString(info, CFSTR("kMRMediaRemoteNowPlayingInfoAlbum"));

                if (!title.empty() || !artist.empty() || !album.empty())
                    query->trackId = title + "|" + artist + "|" + album;
            }

            dispatch_semaphore_signal(query->completed);
        });

        const auto timeout = dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC);
        if (dispatch_semaphore_wait(query->completed, timeout) != 0)
            return {};

        return query->trackId;
    }

    void run()
    {
        std::string lastTrackId;
        bool hasTrackId = false;

        while (running.load(std::memory_order_acquire))
        {
            if (pendingPause.exchange(false, std::memory_order_acq_rel) && sendCommand != nullptr)
                sendCommand(kMediaRemoteCommandPause, nullptr);

            if (pendingPlay.exchange(false, std::memory_order_acq_rel) && sendCommand != nullptr)
                sendCommand(kMediaRemoteCommandPlay, nullptr);

            if (enabledFlag.load(std::memory_order_acquire))
            {
                const auto trackId = queryTrackId();
                if (!trackId.empty())
                {
                    if (!hasTrackId)
                    {
                        hasTrackId = true;
                        lastTrackId = trackId;
                    }
                    else if (trackId != lastTrackId)
                    {
                        lastTrackId = trackId;
                        if (onTrackChanged)
                            onTrackChanged();
                    }
                }
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
    }

    std::atomic<bool> running{ false };
    std::atomic<bool> enabledFlag{ false };
    std::atomic<bool> pendingPause{ false };
    std::atomic<bool> pendingPlay{ false };
    std::thread worker;
    TrackCallback onTrackChanged;
    void* frameworkHandle = nullptr;
    GetNowPlayingInfo getNowPlayingInfo = nullptr;
    SendCommand sendCommand = nullptr;
};

MacMediaSessionWatcher::MacMediaSessionWatcher(TrackCallback callback)
    : impl(std::make_unique<Impl>(std::move(callback)))
{
}

MacMediaSessionWatcher::~MacMediaSessionWatcher() = default;

void MacMediaSessionWatcher::setEnabled(bool enabled)
{
    impl->setEnabled(enabled);
}

void MacMediaSessionWatcher::requestPause()
{
    impl->requestPause();
}

void MacMediaSessionWatcher::requestPlay()
{
    impl->requestPlay();
}

void MacMediaSessionWatcher::stop()
{
    impl->stop();
}
