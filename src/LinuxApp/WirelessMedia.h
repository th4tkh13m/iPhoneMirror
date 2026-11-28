// SPDX-License-Identifier: GPL-3.0-only
//
// Receives the picture and sound that arrive over Wi-Fi: listens on two private
// Unix sockets that the wireless decoder writes to, and hands each frame on.
//
// Frame format: "IMCD", kind, width, height, size (each 32-bit little-endian),
// a 64-bit timestamp, then `size` bytes. Kind 1 is NV12 video (0x101 with full
// range samples); kind 2 is 48000 Hz stereo signed 16-bit sound.

#pragma once

#include <QString>
#include <QTemporaryDir>

#include <atomic>
#include <cstdint>
#include <functional>
#include <thread>

class WirelessMedia final {
public:
    // Called on the receiving threads.
    struct Sink {
        std::function<void(const std::uint8_t* data, std::uint32_t size,
            std::uint32_t width, std::uint32_t height, bool fullRange)> video;
        std::function<void(const std::uint8_t* data, std::uint32_t size)> audio;
    };

    // Creates the sockets in a new directory below `parent`.
    WirelessMedia(const QString& parent, Sink sink);
    ~WirelessMedia();
    WirelessMedia(const WirelessMedia&) = delete;
    WirelessMedia& operator=(const WirelessMedia&) = delete;

    [[nodiscard]] bool listening() const noexcept { return listening_; }
    // Where the sockets are.
    [[nodiscard]] QString directory() const { return folder_.path(); }
    // Frames are dropped while closed, so a retiring sender cannot publish.
    void setOpen(bool open) noexcept;
    [[nodiscard]] std::uint64_t videoFrames() const noexcept { return video_; }

private:
    struct Channel {
        int listener{-1};
        std::atomic<int> connection{-1};
        std::thread thread;
    };

    [[nodiscard]] bool listen(Channel& channel, const char* name);
    void serve(Channel& channel, bool audio);
    void receive(int connection, bool audio);

    QTemporaryDir folder_;
    Sink sink_;
    Channel channels_[2];
    std::atomic<bool> stopping_{};
    std::atomic<bool> open_{};
    std::atomic<std::uint64_t> video_{};
    bool listening_{};
};
