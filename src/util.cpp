#include "util.hpp"

#include <cerrno>
#include <cmath>
#include <ctime>
#include <fcntl.h>
#include <random>
#include <unistd.h>

namespace mtp {

std::string write_file_atomic(const std::string& path, const std::string& text) {
    // Unique per write: two processes on one volume (an old and a new pod) never share it.
    const auto tmp = path + ".tmp-" + std::to_string(std::random_device{}());
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    if (fd < 0) return "cannot create " + tmp + ": " + std::strerror(errno);
    std::size_t done = 0;
    bool ok = true;
    while (ok && done < text.size()) {
        const ssize_t n = ::write(fd, text.data() + done, text.size() - done);
        if (n > 0) done += static_cast<std::size_t>(n);
        else ok = n < 0 && errno == EINTR;
    }
    ok = ok && ::fsync(fd) == 0;
    int error = errno;
    ::close(fd);
    if (ok) {
        if (std::rename(tmp.c_str(), path.c_str()) == 0) return {};
        error = errno;
    }
    ::unlink(tmp.c_str());
    return "cannot write " + path + ": " + std::strerror(error);
}

int host_tai_offset() {
    timespec tai{};
    timespec utc{};
    ::clock_gettime(CLOCK_TAI, &tai);
    ::clock_gettime(CLOCK_REALTIME, &utc);
    return static_cast<int>(std::lround(static_cast<double>(tai.tv_sec - utc.tv_sec) + static_cast<double>(tai.tv_nsec - utc.tv_nsec) / 1e9));
}

}  // namespace mtp
