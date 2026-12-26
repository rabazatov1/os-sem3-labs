#include "ipc.h"

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <fcntl.h>
#include <iostream>
#include <poll.h>
#include <random>
#include <stdexcept>
#include <unistd.h>

namespace {

constexpr const char *help =
    "create ИМЯ   создать игру      join ИМЯ    войти в игру\n"
    "list         свободные игры   stats       мои победы и поражения\n"
    "auto         расставить флот  reset       очистить поле до ready\n"
    "place A1 D1  поставить корабль (для одной клетки достаточно place A1)\n"
    "ready        подтвердить      shoot B6    выстрелить\n"
    "board        показать поля    leave       покинуть игру\n"
    "help         команды          quit        завершить клиент\n"
    "Для быстрой игры после create или join введите auto, затем ready.\n"
    "Счёт в stats: wins — победы, losses — поражения. Выход в бою = сдача.\n"
    "Слева своё поле, справа выстрелы по сопернику. # корабль, . неизвестно,\n"
    "o мимо, x попадание, X потоплен. Первым ходит создатель игры.\n";

struct Session {
    Fd input;
    Fd output;
};

Session connect_server(const std::string &name)
{
    Fd control = open_pipe(entry, O_WRONLY);
    std::string token = std::to_string(getpid()) + "-" + std::to_string(std::random_device{}());
    Pipe request("in." + token);
    Pipe reply("out." + token);

    Fd reader = open_pipe("in." + token, O_RDONLY);
    Fd output = open_pipe("in." + token, O_WRONLY);
    Fd input = open_pipe("out." + token, O_RDONLY);
    Fd writer = open_pipe("out." + token, O_WRONLY);
    send_line(control.get(), token + " " + name);

    const auto started = std::chrono::steady_clock::now();
    std::string response;
    while (!stopping && std::chrono::steady_clock::now() - started < std::chrono::seconds(5)) {
        pollfd p{input.get(), POLLIN, 0};
        int ready = poll(&p, 1, 200);
        if (ready < 0 && errno == EINTR)
            continue;
        if (ready < 0)
            fail("poll");
        if (!ready)
            continue;
        char buffer[512];
        auto size = read(input.get(), buffer, sizeof buffer);
        if (size < 0 && (errno == EAGAIN || errno == EINTR))
            continue;
        if (size <= 0)
            break;
        response.append(buffer, static_cast<std::size_t>(size));
        if (response.find('\n') != std::string::npos) {
            if (response != "HELLO " + name + "\n")
                throw std::runtime_error(response);
            std::cout << response << std::flush;
            return {std::move(input), std::move(output)};
        }
    }
    throw std::runtime_error("Нет подтверждения от сервера");
}

std::string read_name()
{
    std::cout << "Логин: " << std::flush;
    std::string name;
    char c = 0;
    while (name.size() <= 32 && read(STDIN_FILENO, &c, 1) == 1 && c != '\n')
        if (c != '\r')
            name += c;
    return name;
}

int interact(const Session &session)
{
    if (isatty(STDIN_FILENO))
        std::cout << help << std::flush;
    std::string line;
    bool quitting = false;
    auto submit = [&]() {
        auto parts = words(line);
        if (line.size() > max_line || line.find('\0') != std::string::npos)
            std::cerr << "ERR Слишком длинная или некорректная команда\n";
        else if (parts.size() == 1 && parts.front() == "help")
            std::cout << help << std::flush;
        else if (!parts.empty()) {
            send_line(session.output.get(), line);
            quitting = parts.size() == 1 && parts.front() == "quit";
        }
        line.clear();
    };

    while (!stopping) {
        pollfd fds[] = {{session.input.get(), POLLIN, 0},
                        {quitting ? -1 : STDIN_FILENO, POLLIN, 0}};
        int n = poll(fds, 2, 250);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0)
            fail("poll");
        char buffer[2048];
        if (fds[0].revents || n == 0) {
            auto count = read(session.input.get(), buffer, sizeof buffer);
            if (count < 0 && (errno == EINTR || errno == EAGAIN))
                continue;
            if (count < 0)
                fail("read server");
            if (count == 0) {
                if (!quitting)
                    std::cerr << "Сервер отключён\n";
                return quitting ? 0 : 1;
            }
            std::cout.write(buffer, count).flush();
        }
        if (fds[1].revents) {
            auto count = read(STDIN_FILENO, buffer, sizeof buffer);
            if (count < 0 && errno == EINTR)
                continue;
            if (count < 0)
                fail("read stdin");
            if (!count) {
                submit();
                if (!quitting)
                    send_line(session.output.get(), "quit");
                quitting = true;
            }
            for (ssize_t i = 0; i < count && !quitting; ++i) {
                if (buffer[i] == '\n')
                    submit();
                else if (line.size() <= max_line && buffer[i] != '\r')
                    line += buffer[i];
            }
        }
    }
    return 0;
}

}

int main(int argc, char **argv)
{
    try {
        if (argc > 3)
            throw std::runtime_error("client [логин [каталог]]");
        setup(argc == 3 ? argv[2] : "sea-data", false);
        std::string name = argc > 1 ? argv[1] : read_name();
        if (!valid_name(name))
            throw std::runtime_error("Логин до 32 байт. Допустимы буквы, цифры, _ и -");
        return interact(connect_server(name));
    } catch (const std::exception &error) {
        std::fprintf(stderr, "ERROR %s\n", error.what());
        return 1;
    } catch (...) {
        std::fputs("ERROR Неизвестная ошибка клиента\n", stderr);
        return 1;
    }
}
