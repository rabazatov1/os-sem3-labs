#pragma once

#include <cstdint>
#include <map>
#include <string>

struct Score {
    std::uint64_t wins = 0;
    std::uint64_t losses = 0;
};

class Stats {
public:
    Stats();
    Score get(const std::string &name) const;
    void finish(const std::string &winner, const std::string &loser);
private:
    std::map<std::string, Score> scores_;
};
