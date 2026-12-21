#include "bscs/fs.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <vector>

namespace bscs::fs {

std::string join(std::string_view a, std::string_view b) {
    if (a.empty()) return std::string(b);
    if (b.empty()) return std::string(a);
    std::string r(a);
    if (r.back() != '/') r += '/';
    r.append(b.begin() + (b.front() == '/' ? 1 : 0), b.end());
    return r;
}

bool exists(const std::string& p) {
    struct stat st;
    return ::stat(p.c_str(), &st) == 0;
}

bool isDir(const std::string& p) {
    struct stat st;
    return ::stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

std::vector<std::string> listDir(const std::string& p) {
    std::vector<std::string> out;
    DIR* d = ::opendir(p.c_str());
    if (!d) return out;
    while (dirent* e = ::readdir(d)) {
        std::string n = e->d_name;
        if (n != "." && n != "..") out.push_back(std::move(n));
    }
    ::closedir(d);
    std::sort(out.begin(), out.end());
    return out;
}

std::optional<std::string> readFile(const std::string& p) {
    int fd = ::open(p.c_str(), O_RDONLY);
    if (fd < 0) return std::nullopt;
    std::string data;
    char buf[65536];
    for (;;) {
        ssize_t n = ::read(fd, buf, sizeof buf);
        if (n < 0) {
            if (errno == EINTR) continue;
            ::close(fd);
            return std::nullopt;
        }
        if (n == 0) break;
        data.append(buf, static_cast<size_t>(n));
    }
    ::close(fd);
    return data;
}

bool writeFile(const std::string& p, std::string_view data) {
    const std::string tmp = p + ".part";
    int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return false;
    bool ok = true;
    size_t off = 0;
    while (off < data.size()) {
        ssize_t n = ::write(fd, data.data() + off, data.size() - off);
        if (n < 0) {
            if (errno == EINTR) continue;
            ok = false;
            break;
        }
        off += static_cast<size_t>(n);
    }
    if (ok && ::fsync(fd) != 0) ok = false;
    if (::close(fd) != 0) ok = false;
    if (ok && ::rename(tmp.c_str(), p.c_str()) != 0) ok = false;
    if (!ok) ::unlink(tmp.c_str());
    return ok;
}

bool makeDirs(const std::string& p) {
    if (p.empty()) return false;
    for (size_t i = 1; i <= p.size(); ++i) {
        if (i != p.size() && p[i] != '/') continue;
        std::string part = p.substr(0, i);
        if (::mkdir(part.c_str(), 0755) != 0 && errno != EEXIST) return false;
    }
    return isDir(p);
}

// lstat does not follow a link to a folder. On the PS4 lstat fails for every path, so stat is the
// fallback there (sizes were all 0 and folders were never deleted without it).
static int statNoFollow(const std::string& p, struct stat& st) {
    if (::lstat(p.c_str(), &st) == 0) return 0;
    if (errno == ENOENT) return -1;
    return ::stat(p.c_str(), &st);
}

bool removeAll(const std::string& p) {
    struct stat st;
    if (statNoFollow(p, st) != 0) return errno == ENOENT;
    if (!S_ISDIR(st.st_mode)) return ::unlink(p.c_str()) == 0;
    bool ok = true;
    for (const auto& n : listDir(p)) ok = removeAll(join(p, n)) && ok;
    return ::rmdir(p.c_str()) == 0 && ok;
}

bool rename(const std::string& from, const std::string& to) {
    return ::rename(from.c_str(), to.c_str()) == 0;
}

uint64_t treeSize(const std::string& p) {
    struct stat st;
    if (statNoFollow(p, st) != 0) return 0;
    if (S_ISREG(st.st_mode)) {
        // The size comes from the file itself: on the PS4 the size field of stat holds another value
        // (the SDK's structure does not match the system's).
        int fd = ::open(p.c_str(), O_RDONLY);
        if (fd < 0) return 0;
        const off_t end = ::lseek(fd, 0, SEEK_END);
        ::close(fd);
        return end > 0 ? static_cast<uint64_t>(end) : 0;
    }
    if (!S_ISDIR(st.st_mode)) return 0;
    uint64_t total = 0;
    for (const auto& n : listDir(p)) total += treeSize(join(p, n));
    return total;
}

std::string makeTempDir(const std::string& parent, std::string_view prefix) {
    std::string tpl = join(parent, prefix) + "XXXXXX";
    std::vector<char> buf(tpl.begin(), tpl.end());
    buf.push_back('\0');
    if (!::mkdtemp(buf.data())) return "";
    return buf.data();
}

}  // namespace bscs::fs
