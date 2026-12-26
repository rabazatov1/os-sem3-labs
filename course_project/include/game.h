#pragma once

#include "board.h"
#include "stats.h"

#include <array>
#include <functional>
#include <map>
#include <string>
#include <vector>

struct Seat {
    std::string name;
    Board board;
    bool ready = false;
};

struct Room {
    std::array<Seat, 2> seats;
    int turn = -1;
};

class Game {
public:
    using Sender = std::function<void(const std::string &, const std::string &)>;

    explicit Game(Sender sender);
    void command(const std::string &name, const std::vector<std::string> &args);
    void leave(const std::string &name);

private:
    void show(const Room &room, int index);
    void start(Room &room);
    void finish(const std::string &winner, const std::string &loser, const std::string &reason);
    void close_room(const std::string &id);
    void shoot(Room &room, int index, int cell);

    Sender send_;
    Stats stats_;
    Board::Generator random_;
    std::map<std::string, Room> rooms_;
    std::map<std::string, std::string> membership_;
};
