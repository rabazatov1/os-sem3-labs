#include "ipc.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

volatile sig_atomic_t stopping = 0;

namespace {
void stop(int) noexcept
{
    stopping = 1;
}
}

void fail(const std::string &what)
{
    throw std::system_error(errno, std::generic_category(), what);
}

bool Fd::close() noexcept
{
    const int fd = std::exchange(fd_, -1);
    return fd < 0 || ::close(fd) == 0;
}

Fd::~Fd() noexcept
{
    const int saved = errno;
    const int fd = fd_;
    if (!close())
        std::fprintf(stderr, "ERROR close(%d): %s\n", fd, std::strerror(errno));
    errno = saved;
}

void cleanup_file(const char *path) noexcept
{
    const int saved = errno;
    if (unlink(path) < 0 && errno != ENOENT)
        std::fprintf(stderr, "ERROR unlink(%s): %s\n", path, std::strerror(errno));
    errno = saved;
}

Pipe::Pipe(const std::string &name) : name_(name)
{
    if (mkfifo(name_.c_str(), 0600) == -1)
        fail("mkfifo " + name_);
}

Pipe::~Pipe() noexcept
{
    cleanup_file(name_.c_str());
}

void setup(const std::string &directory, bool create)
{
    umask(0077);
    if (create && mkdir(directory.c_str(), 0700) == -1 && errno != EEXIST)
        fail("mkdir");
    Fd dir(open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    if (dir.get() < 0)
        fail("open " + directory);
    struct stat info{};
    if (fstat(dir.get(), &info) == -1)
        fail("fstat");
    if (info.st_uid != geteuid() || (info.st_mode & 0077) != 0)
        throw std::runtime_error("Нужен личный каталог с правами 0700");
    if (fchdir(dir.get()) == -1)
        fail("fchdir");

    struct sigaction action{};
    if (sigemptyset(&action.sa_mask) == -1)
        fail("sigemptyset");
    action.sa_handler = stop;
    for (int signal : {SIGINT, SIGTERM, SIGHUP})
        if (sigaction(signal, &action, nullptr) == -1)
            fail("sigaction");
    action.sa_handler = SIG_IGN;
    if (sigaction(SIGPIPE, &action, nullptr) == -1)
        fail("SIGPIPE");
}

Fd open_pipe(const std::string &name, int mode)
{
    Fd fd(open(name.c_str(), mode | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW));
    if (fd.get() < 0)
        fail("open " + name);
    struct stat info{};
    if (fstat(fd.get(), &info) == -1)
        fail("fstat");
    if (!S_ISFIFO(info.st_mode) || info.st_uid != geteuid())
        throw std::runtime_error("Ожидался FIFO текущего пользователя");
    return fd;
}

void send_line(int fd, const std::string &line)
{
    if (line.size() > max_line || line.find_first_of("\r\n") != std::string::npos)
        throw std::runtime_error("Некорректная длина или формат команды");
    const auto message = line + "\n";
    ssize_t written;
    do {
        written = write(fd, message.data(), message.size());
    } while (written < 0 && errno == EINTR);
    if (written < 0)
        fail("write");
    if (static_cast<std::size_t>(written) != message.size())
        throw std::runtime_error("Неполная запись в FIFO");
}

std::vector<std::string> words(const std::string &line)
{
    std::istringstream input(line);
    std::vector<std::string> result;
    std::string word;
    while (input >> word)
        result.push_back(word);
    return result;
}

bool valid_name(const std::string &name)
{
    if (name.empty() || name.size() > 32)
        return false;
    for (std::size_t i = 0; i < name.size(); ++i) {
        unsigned char c = name[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-')
            continue;
        if (++i >= name.size())
            return false;
        unsigned char d = name[i];
        if ((c == 0xd0 && (d == 0x81 || (d >= 0x90 && d <= 0xbf))) ||
            (c == 0xd1 && (d == 0x91 || (d >= 0x80 && d <= 0x8f))))
            continue;
        return false;
    }
    return true;
}
