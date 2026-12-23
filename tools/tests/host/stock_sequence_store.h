// Linux test fixture for one serialized owner. Its records exist only inside
// a disposable test directory and contain synthetic, host-local values.
#ifndef STOCK_SEQUENCE_STORE_H
#define STOCK_SEQUENCE_STORE_H

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace proof {

class Store {
    struct File {
        int fd;
        explicit File(int value) : fd(value) {}
        File(const File&) = delete;
        File& operator=(const File&) = delete;
        ~File() { if (fd >= 0) ::close(fd); }
    } root;

    static bool valid(const std::string& key) {
        return !key.empty() && key.size() <= 64 &&
            key.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789") ==
            std::string::npos;
    }

    // Bind a record to its target, so exchanging two equally sized files is
    // detected as well as truncation and accidental damage.
    static std::uint32_t checksum(const std::string& key, const void* data, size_t bytes) {
        std::uint32_t sum = 2166136261u;
        for (unsigned char c : key) sum = (sum ^ c) * 16777619u;
        sum *= 16777619u;
        auto p = static_cast<const unsigned char*>(data);
        for (size_t i = 0; i < bytes; ++i) sum = (sum ^ p[i]) * 16777619u;
        return sum;
    }

    static bool put(int fd, const void* data, size_t bytes) {
        auto p = static_cast<const unsigned char*>(data);
        while (bytes) {
            ssize_t n = ::write(fd, p, bytes);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return false;
            p += n;
            bytes -= n;
        }
        return true;
    }

public:
    enum Outcome { ok, absent, failed, corrupt, uncertain };
    enum Point { written, synced, published, durable };
    std::function<void(Point)> hook;

    explicit Store(const std::string& directory)
        : root(::open(directory.c_str(), O_DIRECTORY | O_RDONLY | O_CLOEXEC | O_NOFOLLOW)) {}

    Outcome read(const std::string& key, void* dst, size_t bytes) {
        if (!valid(key) || !dst || !bytes || bytes > UINT32_MAX) return failed;
        File f(::openat(root.fd, key.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
        if (f.fd < 0) return errno == ENOENT ? absent : failed;
        struct stat info = {};
        if (::fstat(f.fd, &info)) return failed;
        std::uint32_t header[2];
        if (!S_ISREG(info.st_mode) || info.st_size != static_cast<off_t>(sizeof header + bytes))
            return corrupt;
        std::vector<unsigned char> record(sizeof header + bytes);
        for (size_t offset = 0; offset < record.size();) {
            ssize_t n = ::read(f.fd, record.data() + offset, record.size() - offset);
            if (n < 0 && errno == EINTR) continue;
            if (n < 0) return failed;
            if (!n) return corrupt;
            offset += n;
        }
        std::memcpy(header, record.data(), sizeof header);
        const auto* data = record.data() + sizeof header;
        if (header[0] != bytes || header[1] != checksum(key, data, bytes)) return corrupt;
        // A prior process may have exited between publication and directory sync.
        if (::fsync(root.fd)) return uncertain;
        std::memcpy(dst, data, bytes);
        return ok;
    }

    Outcome create(const std::string& key, const void* data, size_t bytes) {
        return save(key, data, bytes, true);
    }
    Outcome replace(const std::string& key, const void* data, size_t bytes) {
        return save(key, data, bytes, false);
    }
    Outcome erase(const std::string& key) {
        if (!valid(key)) return failed;
        if (::unlinkat(root.fd, key.c_str(), 0)) return errno == ENOENT ? absent : failed;
        return acknowledge();
    }

private:
    Outcome acknowledge() {
        if (hook) hook(published);
        if (::fsync(root.fd)) return uncertain;
        if (hook) hook(durable);
        return ok;
    }

    Outcome save(const std::string& key, const void* data, size_t bytes, bool first) {
        if (!valid(key) || !data || !bytes || bytes > UINT32_MAX) return failed;
        static std::atomic<unsigned> serial{0};
        std::string tmp;
        int fd;
        do {
            tmp = ".stage." + std::to_string(::getpid()) + "." + std::to_string(++serial);
            fd = ::openat(root.fd, tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        } while (fd < 0 && errno == EEXIST);
        if (fd < 0) return failed;
        File f(fd);
        const std::uint32_t header[] = {static_cast<std::uint32_t>(bytes), checksum(key, data, bytes)};
        bool ready = put(fd, header, sizeof header) && put(fd, data, bytes);
        if (ready && hook) hook(written);
        if (ready) ready = ::fsync(fd) == 0;
        if (ready && hook) hook(synced);
        // A hard link cannot replace an already protected first original.
        bool visible = ready && (first
            ? ::linkat(root.fd, tmp.c_str(), root.fd, key.c_str(), 0)
            : ::renameat(root.fd, tmp.c_str(), root.fd, key.c_str())) == 0;
        if (first || !visible) ::unlinkat(root.fd, tmp.c_str(), 0);
        return visible ? acknowledge() : failed;
    }
};

} // namespace proof
#endif
