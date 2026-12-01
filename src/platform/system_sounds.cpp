/*
 * SPDX-License-Identifier: MIT
 */

#include "system_sounds.h"

#include "gh0st_config.h"

#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>

namespace platform {

namespace {

const char* name_of(Sound sound) {
    switch (sound) {
        case Sound::Move: return "move";
        case Sound::Select: return "select";
        case Sound::Back: return "back";
        case Sound::Notice: return "notice";
        case Sound::Error: return "error";
    }
    return "move";
}

// The shell link: Gh0st's end of a socketpair, or -1.
int shell_fd() {
    static const int fd = [] {
        const char* value = std::getenv("GH0ST_SHELL_FD");
        if (!value || !*value) {
            return -1;
        }
        char* end = nullptr;
        const long n = std::strtol(value, &end, 10);
        struct stat st{};
        if (*end != '\0' || n < 0 || n > 65535 || fstat(static_cast<int>(n), &st) != 0 || !S_ISSOCK(st.st_mode)) {
            return -1;
        }
        // Children (none today) mustn't inherit it.
        fcntl(static_cast<int>(n), F_SETFD, fcntl(static_cast<int>(n), F_GETFD) | FD_CLOEXEC);
        return static_cast<int>(n);
    }();
    return fd;
}

// The System sounds switch, read again whenever the config file changes, so a
// change in Gh0st's Settings counts at once.
bool sounds_on() {
    static const std::string path = model::device_config_path();
    static bool on = true;
    static struct timespec seen{-1, 0};
    static off_t seen_size = -1;

    struct stat st{};
    if (stat(path.c_str(), &st) != 0) {
        seen = {-1, 0};
        on = true;  // no file: Gh0st's default
        return on;
    }
    if (st.st_mtim.tv_sec != seen.tv_sec || st.st_mtim.tv_nsec != seen.tv_nsec || st.st_size != seen_size) {
        seen = st.st_mtim;
        seen_size = st.st_size;
        std::ifstream in(path, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        on = model::gh0st_sounds_on(text);
    }
    return on;
}

bool link_closed = false;

} // namespace

void play_sound(Sound sound) {
    const int fd = shell_fd();
    if (fd < 0 || link_closed || !sounds_on()) {
        return;
    }
    const std::string message = std::string("sound\t") + name_of(sound);
    if (send(fd, message.data(), message.size(), MSG_DONTWAIT | MSG_NOSIGNAL) < 0 &&
        (errno == EPIPE || errno == ECONNRESET || errno == ENOTCONN || errno == EBADF)) {
        link_closed = true;  // the shell is gone: stop trying
    }
}

} // namespace platform
