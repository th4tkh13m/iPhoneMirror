// SPDX-License-Identifier: GPL-3.0-only

#include "WirelessMedia.h"

#include <QDir>
#include <QFile>
#include <QtEndian>

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <vector>

namespace {

constexpr std::size_t HeaderBytes = 28;
constexpr std::uint32_t VideoKind = 1;
constexpr std::uint32_t FullRange = 0x100;
constexpr std::uint32_t AudioKind = 2;
constexpr std::uint32_t MaximumVideoBytes = 64U * 1024U * 1024U;
constexpr std::uint32_t MaximumAudioBytes = 192000;

[[nodiscard]] bool read_exactly(int descriptor, std::uint8_t* data,
    std::size_t size) {
    while (size > 0) {
        const auto count = ::recv(descriptor, data, size, 0);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return false;
        data += count;
        size -= static_cast<std::size_t>(count);
    }
    return true;
}

} // namespace

WirelessMedia::WirelessMedia(const QString& parent, Sink sink)
    : folder_(QDir(parent).filePath("iphonemirror-media-XXXXXX")),
      sink_(std::move(sink)) {
    listening_ = folder_.isValid() && listen(channels_[0], "video.sock") &&
        listen(channels_[1], "audio.sock");
    if (!listening_) return;
    channels_[0].thread = std::thread([this] { serve(channels_[0], false); });
    channels_[1].thread = std::thread([this] { serve(channels_[1], true); });
}

WirelessMedia::~WirelessMedia() {
    stopping_ = true;
    for (auto& channel : channels_) {
        // Shutting a socket down releases the thread blocked on it.
        if (channel.listener >= 0) ::shutdown(channel.listener, SHUT_RDWR);
        if (const int connection = channel.connection; connection >= 0)
            ::shutdown(connection, SHUT_RDWR);
        if (channel.thread.joinable()) channel.thread.join();
        if (channel.listener >= 0) ::close(channel.listener);
    }
}

void WirelessMedia::setOpen(bool open) noexcept { open_ = open; }

bool WirelessMedia::listen(Channel& channel, const char* name) {
    const auto path = QFile::encodeName(QDir(folder_.path()).filePath(name));
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (static_cast<std::size_t>(path.size()) >= sizeof address.sun_path)
        return false;
    std::memcpy(address.sun_path, path.constData(),
        static_cast<std::size_t>(path.size()));
    channel.listener = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    return channel.listener >= 0 &&
        ::bind(channel.listener, reinterpret_cast<const sockaddr*>(&address),
            sizeof address) == 0 &&
        ::listen(channel.listener, 4) == 0;
}

// One sender at a time: a replacement connects after its predecessor ended.
void WirelessMedia::serve(Channel& channel, bool audio) {
    while (!stopping_) {
        const int connection =
            ::accept4(channel.listener, nullptr, nullptr, SOCK_CLOEXEC);
        if (connection < 0) {
            if (errno == EINTR || errno == ECONNABORTED) continue;
            return;
        }
        channel.connection = connection;
        if (!stopping_) receive(connection, audio);
        channel.connection = -1;
        ::close(connection);
    }
}

void WirelessMedia::receive(int connection, bool audio) {
    std::uint8_t header[HeaderBytes];
    std::vector<std::uint8_t> data;
    while (read_exactly(connection, header, sizeof header)) {
        if (std::memcmp(header, "IMCD", 4) != 0) return;
        const auto kind = qFromLittleEndian<quint32>(header + 4);
        const auto width = qFromLittleEndian<quint32>(header + 8);
        const auto height = qFromLittleEndian<quint32>(header + 12);
        const auto size = qFromLittleEndian<quint32>(header + 16);
        const bool valid = audio
            ? kind == AudioKind && size > 0 && size <= MaximumAudioBytes
            : (kind & ~FullRange) == VideoKind && size > 0 &&
                size <= MaximumVideoBytes &&
                size == std::uint64_t{width} * height * 3 / 2;
        if (!valid) return;
        data.resize(size);
        if (!read_exactly(connection, data.data(), size)) return;
        if (!open_) continue;
        if (audio) {
            sink_.audio(data.data(), size);
        } else {
            sink_.video(data.data(), size, width, height,
                (kind & FullRange) != 0);
            ++video_;
        }
    }
}
