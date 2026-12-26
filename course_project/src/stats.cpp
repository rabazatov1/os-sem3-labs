#include "stats.h"
#include "ipc.h"

#include <cerrno>
#include <charconv>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>

namespace {

constexpr const char *path = "stats.tsv";

std::uint64_t number(const std::string &s)
{
    std::uint64_t value = 0;
    const auto *end = s.data() + s.size();
    auto result = std::from_chars(s.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end)
        throw std::runtime_error("Некорректный счёт в stats.tsv");
    return value;
}

std::uint64_t increment(std::uint64_t value)
{
    if (value == std::numeric_limits<std::uint64_t>::max())
        throw std::overflow_error("Счётчик партий переполнен");
    return value + 1;
}

void save(std::string_view data)
{
    char temp[] = "stats.XXXXXX";
    Fd file(mkstemp(temp));
    if (file.get() < 0)
        fail("mkstemp");
    try {
        while (!data.empty()) {
            auto n = write(file.get(), data.data(), data.size());
            if (n < 0 && errno == EINTR)
                continue;
            if (n < 0)
                fail("write stats");
            if (n == 0 || static_cast<std::size_t>(n) > data.size())
                throw std::runtime_error("Не удалось сохранить результат");
            data.remove_prefix(static_cast<std::size_t>(n));
        }
        if (fsync(file.get()) < 0)
            fail("fsync");
        if (!file.close())
            fail("close stats");
        if (rename(temp, path) < 0)
            fail("rename");
    } catch (...) {
        cleanup_file(temp);
        throw;
    }
}

}

Stats::Stats()
{
    struct stat info{};
    if (lstat(path, &info) < 0) {
        if (errno == ENOENT)
            return;
        fail("lstat stats");
    }
    if (!S_ISREG(info.st_mode))
        throw std::runtime_error("stats.tsv должен быть обычным файлом");
    std::ifstream input(path);
    std::string line;
    while (std::getline(input, line)) {
        auto parts = words(line);
        if (parts.size() != 3 || !valid_name(parts[0]) || scores_.count(parts[0]))
            throw std::runtime_error("Повреждён stats.tsv");
        scores_.emplace(parts[0], Score{number(parts[1]), number(parts[2])});
    }
    if (!input.eof() || input.bad())
        throw std::runtime_error("Не удалось прочитать stats.tsv");
}

Score Stats::get(const std::string &name) const
{
    auto it = scores_.find(name);
    return it == scores_.end() ? Score{} : it->second;
}

void Stats::finish(const std::string &winner, const std::string &loser)
{
    auto updated = scores_;
    auto &wins = updated[winner].wins;
    auto &losses = updated[loser].losses;
    wins = increment(wins);
    losses = increment(losses);
    std::string data;
    for (const auto &[name, score] : updated)
        data += name + "\t" + std::to_string(score.wins) + "\t" +
                std::to_string(score.losses) + "\n";
    save(data);
    scores_.swap(updated);
}
