#pragma once

#include <array>
#include <random>
#include <string>

constexpr int side = 10;
constexpr int cells = side * side;

int coordinate(const std::string &text);
std::string label(int cell);

enum class Shot { repeat, miss, hit, sunk, win };

class Board {
public:
    using Generator = std::mt19937;

    bool place(int first, int last);
    void automatic(Generator &random);
    bool complete() const { return ships_ == max_ships; }
    Shot shoot(int cell);
    char view(int cell, bool own) const;
    std::string remaining() const;

private:
    static constexpr int max_ships = 10;
    static constexpr int max_decks = 20;

    std::array<int, cells> ship_{};
    std::array<bool, cells> fired_{};
    std::array<int, max_ships + 1> health_{};
    std::array<int, 5> stock_{{0, 4, 3, 2, 1}};
    int ships_ = 0;
    int decks_ = 0;
};
