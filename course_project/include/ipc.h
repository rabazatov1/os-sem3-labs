#pragma once

#include <csignal>
#include <string>
#include <vector>

constexpr const char *entry = "login.fifo";
constexpr std::size_t max_line = 256;
extern volatile sig_atomic_t stopping;

class Fd {
public:
    explicit Fd(int fd = -1) : fd_(fd) {}
    Fd(const Fd &) = delete;
    Fd &operator=(const Fd &) = delete;
    Fd(Fd &&other) noexcept : fd_(other.fd_) { other.fd_ = -1; }
    ~Fd() noexcept;
    int get() const { return fd_; }
    [[nodiscard]] bool close() noexcept;
private:
    int fd_;
};

class Pipe {
public:
    explicit Pipe(const std::string &name);
    Pipe(const Pipe &) = delete;
    Pipe &operator=(const Pipe &) = delete;
    ~Pipe() noexcept;
private:
    std::string name_;
};

[[noreturn]] void fail(const std::string &what);
void cleanup_file(const char *path) noexcept;
void setup(const std::string &directory, bool create);
Fd open_pipe(const std::string &name, int mode);
void send_line(int fd, const std::string &line);
std::vector<std::string> words(const std::string &line);
bool valid_name(const std::string &name);
