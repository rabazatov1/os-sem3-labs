#include "game.h"
#include "ipc.h"

#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <iostream>
#include <map>
#include <poll.h>
#include <stdexcept>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

struct Connection {
    Fd input;
    Fd output;
    std::string partial;
    std::string pending;
    bool broken = false;
};

template<class Callback>
bool receive(int fd, std::string &partial, Callback process)
{
    char buffer[1024];
    auto count = read(fd, buffer, sizeof buffer);
    if (count < 0)
        return errno == EINTR || errno == EAGAIN;
    if (count == 0)
        return false;
    for (ssize_t i = 0; i < count; ++i) {
        char c = buffer[i];
        if (c == '\n') {
            if (partial.size() <= max_line && !process(words(partial)))
                return false;
            partial.clear();
        } else if (partial.size() <= max_line) {
            partial += c;
        }
    }
    return true;
}

bool flush(Connection &client)
{
    if (client.broken)
        return false;
    if (client.pending.empty())
        return true;
    auto n = write(client.output.get(), client.pending.data(), client.pending.size());
    if (n < 0)
        return errno == EAGAIN || errno == EINTR;
    client.pending.erase(0, static_cast<std::size_t>(n));
    return n > 0;
}

class Server {
public:
    Server() : game_([this](const std::string &name, const std::string &text) {
        auto it = clients_.find(name);
        if (it == clients_.end())
            return;
        auto &client = it->second;
        constexpr std::size_t capacity = 65536;
        if (client.pending.size() >= capacity || text.size() >= capacity - client.pending.size())
            client.broken = true;
        else {
            client.pending.append(text);
            client.pending.push_back('\n');
        }
    }) {}

    void listen(int fd)
    {
        std::string partial;
        while (!stopping) {
            std::vector<pollfd> fds{{fd, POLLIN, 0}};
            for (const auto &item : clients_) {
                const auto &c = item.second;
                fds.push_back({c.input.get(), POLLIN, 0});
                short events = c.pending.empty() ? 0 : POLLOUT;
                fds.push_back({c.output.get(), events, 0});
            }
            int result = poll(fds.data(), fds.size(), 250);
            if (result < 0 && errno == EINTR)
                continue;
            if (result < 0)
                fail("poll");
            if (stopping)
                break;

            std::size_t pos = 1;
            for (auto it = clients_.begin(); it != clients_.end();) {
                const auto &name = it->first;
                auto &client = it->second;
                short input = fds[pos++].revents;
                short output = fds[pos++].revents;
                bool output_ok = !(output & (POLLERR | POLLHUP | POLLNVAL));
                bool alive = output_ok;
                if (alive && (input != 0 || result == 0)) {
                    alive = receive(client.input.get(), client.partial,
                                    [&](const std::vector<std::string> &args) {
                        if (args.size() == 1 && args[0] == "quit")
                            return false;
                        game_.command(name, args);
                        return !client.broken;
                    });
                }
                if (alive)
                    output_ok = flush(client);
                if (!alive || !output_ok) {
                    game_.leave(name);
                    if (client.broken || !client.pending.empty()) {
                        const bool delivered = output_ok && flush(client) && client.pending.empty();
                        if (!delivered)
                            std::cerr << "OUTPUT ERROR " << name << " pending=" << client.pending.size() << '\n';
                    }
                    std::cerr << "LOGOUT " << name << '\n';
                    it = clients_.erase(it);
                } else {
                    ++it;
                }
            }
            if (fds[0].revents != 0 && !receive(fd, partial, [&](const auto &args) {
                    login(args);
                    return true;
                }))
                throw std::runtime_error("Ошибка чтения общего канала");
        }
    }

private:
    std::map<std::string, Connection> clients_;
    Game game_;

    void login(const std::vector<std::string> &args)
    {
        if (args.size() != 2 || !valid_name(args[0]))
            return;
        const auto &token = args[0];
        const auto &name = args[1];
        try {
            Fd output = open_pipe("out." + token, O_WRONLY);
            Fd input = open_pipe("in." + token, O_RDONLY);
            if (!valid_name(name))
                return send_line(output.get(), "ERR Недопустимый логин");
            if (clients_.count(name))
                return send_line(output.get(), "ERR Логин уже занят");
            if (clients_.size() >= 128)
                return send_line(output.get(), "ERR Сервер заполнен");
            send_line(output.get(), "HELLO " + name);
            clients_.emplace(name, Connection{std::move(input), std::move(output), {}, {}, false});
            std::cerr << "LOGIN " << name << '\n';
        } catch (const std::runtime_error &error) {
            std::cerr << "LOGIN ERROR " << error.what() << '\n';
        }
    }
};

void remove_stale_entry()
{
    struct stat info{};
    if (lstat(entry, &info) == 0) {
        if (!S_ISFIFO(info.st_mode) || info.st_uid != geteuid())
            throw std::runtime_error("Имя login.fifo занято посторонним файлом");
        if (unlink(entry) < 0)
            fail("unlink");
    } else if (errno != ENOENT) {
        fail("lstat");
    }
}

}

int main(int argc, char **argv)
{
    try {
        if (argc > 2)
            throw std::runtime_error("server [каталог]");
        setup(argc == 2 ? argv[1] : "sea-data", true);
        Fd lock(open("server.lock", O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600));
        if (lock.get() < 0)
            fail("open server.lock");
        if (flock(lock.get(), LOCK_EX | LOCK_NB) < 0)
            fail("flock server.lock");
        remove_stale_entry();
        Server server;
        Pipe fifo(entry);
        Fd input = open_pipe(entry, O_RDONLY);
        Fd keep = open_pipe(entry, O_WRONLY);
        std::cerr << "SERVER pid=" << getpid() << " ready\n";
        server.listen(input.get());
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "ERROR %s\n", error.what());
        return 1;
    } catch (...) {
        std::fputs("ERROR Неизвестная ошибка сервера\n", stderr);
        return 1;
    }
}
