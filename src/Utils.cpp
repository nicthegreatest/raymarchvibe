#include "Utils.h"

#include <atomic>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#include <utility>

namespace {

std::atomic<unsigned long long> g_tempSerial{0};

std::string ErrnoText() {
    return std::strerror(errno);
}

class OwnedTemp {
public:
    std::filesystem::path path;
    int fd = -1;
    bool removeOnDestroy = false;

    OwnedTemp() = default;
    OwnedTemp(const OwnedTemp&) = delete;
    OwnedTemp& operator=(const OwnedTemp&) = delete;

    ~OwnedTemp() {
        if (fd >= 0)
            ::close(fd);
        if (removeOnDestroy) {
            std::error_code ignored;
            std::filesystem::remove(path, ignored);
        }
    }
};

} // namespace

std::string Utils::Trim(const std::string& str) {
    const std::string whitespace = " \t\n\r\f\v"; // Characters to consider as whitespace

    const size_t strBegin = str.find_first_not_of(whitespace);
    if (strBegin == std::string::npos) {
        return ""; // No content left after trimming, or string was all whitespace
    }

    const size_t strEnd = str.find_last_not_of(whitespace);
    const size_t strRange = strEnd - strBegin + 1;

    return str.substr(strBegin, strRange);
}

bool Utils::WriteFileAtomically(const std::filesystem::path& destination,
                                std::string_view contents,
                                std::string& error,
                                AtomicWriteFault fault) {
    error.clear();
    if (destination.empty()) {
        error = "Could not write file: the destination path is empty. The existing file was left unchanged.";
        return false;
    }

    const std::filesystem::path parent = destination.parent_path().empty() ? std::filesystem::path(".") : destination.parent_path();
    std::error_code directoryError;
    if (!std::filesystem::is_directory(parent, directoryError)) {
        error = "Directory does not exist: " + parent.string() + ". The existing file was left unchanged.";
        return false;
    }

    if (fault == AtomicWriteFault::Create) {
        error = "Could not create a temporary file for " + destination.string() + ". The existing file was left unchanged.";
        return false;
    }

    OwnedTemp temp;
    temp.path = destination;
    temp.path += ".rmvtmp-" + std::to_string(static_cast<long long>(::getpid())) + "-" + std::to_string(g_tempSerial.fetch_add(1));

    temp.fd = ::open(temp.path.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0644);
    if (temp.fd < 0) {
        error = "Could not create a temporary file for " + destination.string() + ": " + ErrnoText() + ". The existing file was left unchanged.";
        return false;
    }
    temp.removeOnDestroy = true;

    if (fault == AtomicWriteFault::Write) {
        error = "Could not write " + destination.string() + ". The existing file was left unchanged.";
        return false;
    }

    const char* data = contents.data();
    std::size_t remaining = contents.size();
    while (remaining > 0) {
        const ssize_t written = ::write(temp.fd, data, remaining);
        if (written < 0) {
            if (errno == EINTR)
                continue;
            error = "Could not write " + destination.string() + ": " + ErrnoText() + ". The existing file was left unchanged.";
            return false;
        }
        data += written;
        remaining -= static_cast<std::size_t>(written);
    }

    if (fault == AtomicWriteFault::Flush) {
        error = "Could not flush " + destination.string() + ". The existing file was left unchanged.";
        return false;
    }
    while (::fsync(temp.fd) < 0) {
        if (errno == EINTR)
            continue;
        error = "Could not flush " + destination.string() + ": " + ErrnoText() + ". The existing file was left unchanged.";
        return false;
    }

    const int fd = temp.fd;
    temp.fd = -1;
    if (fault == AtomicWriteFault::Close) {
        ::close(fd);
        error = "Could not close " + destination.string() + ". The existing file was left unchanged.";
        return false;
    }
    if (::close(fd) < 0) {
        error = "Could not close " + destination.string() + ": " + ErrnoText() + ". The existing file was left unchanged.";
        return false;
    }

    if (fault == AtomicWriteFault::Replace) {
        error = "Could not replace " + destination.string() + ". The existing file was left unchanged.";
        return false;
    }
    if (std::rename(temp.path.c_str(), destination.c_str()) != 0) {
        error = "Could not replace " + destination.string() + ": " + ErrnoText() + ". The existing file was left unchanged.";
        return false;
    }
    // rename consumed the temporary name. Do not delete the destination.
    temp.removeOnDestroy = false;
    return true;
}
