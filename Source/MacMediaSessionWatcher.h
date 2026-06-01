#pragma once

#include <functional>
#include <memory>

class MacMediaSessionWatcher
{
public:
    using TrackCallback = std::function<void()>;

    explicit MacMediaSessionWatcher(TrackCallback callback);
    ~MacMediaSessionWatcher();

    void setEnabled(bool enabled);
    void requestPause();
    void requestPlay();
    void stop();

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
