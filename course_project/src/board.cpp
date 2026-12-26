#include "board.h"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <utility>
#include <vector>

int coordinate(const std::string &text)
{
    if (text.size() != 2 && text.size() != 3)
        return -1;
    char column = text.front();
    if (column >= 'a' && column <= 'j')
        column = static_cast<char>(column - 'a' + 'A');
    if (column < 'A' || column > 'J')
        return -1;
    if (text[1] < '1' || text[1] > '9')
        return -1;
    int row = text[1] - '1';
    if (text.size() == 3) {
        if (text.substr(1) != "10")
            return -1;
        row = 9;
    }
    return row * side + column - 'A';
}

std::string label(int cell)
{
    if (cell < 0 || cell >= cells)
        throw std::out_of_range("cell");
    return std::string(1, static_cast<char>('A' + cell % side)) + std::to_string(cell / side + 1);
}

bool Board::place(int first, int last)
{
    if (first < 0 || last < 0 || first >= cells || last >= cells || ships_ >= max_ships)
        return false;
    if (last < first)
        std::swap(first, last);
    int top = first / side, bottom = last / side;
    int left = first % side, right = last % side;
    if (top != bottom && left != right)
        return false;
    const int step = top == bottom ? 1 : side;
    const int length = (last - first) / step + 1;
    if (length > 4 || stock_[length] <= 0 || decks_ > max_decks - length)
        return false;

    if (top > 0)
        --top;
    if (left > 0)
        --left;
    if (bottom < side - 1)
        ++bottom;
    if (right < side - 1)
        ++right;
    for (int y = top; y <= bottom; ++y)
        for (int x = left; x <= right; ++x)
            if (ship_[y * side + x] != 0)
                return false;

    ++ships_;
    --stock_[length];
    health_[ships_] = length;
    decks_ += length;
    for (int i = first; i <= last; i += step)
        ship_[i] = ships_;
    return true;
}

namespace {

bool fill(Board &board, Board::Generator &random, std::size_t depth)
{
    constexpr std::array<int, 10> fleet{{4, 3, 3, 2, 2, 2, 1, 1, 1, 1}};
    if (depth == fleet.size())
        return true;
    const int length = fleet[depth];
    const int distance = length - 1;
    const int last_start = side - length;
    std::vector<std::pair<int, int>> candidates;
    for (int i = 0; i < cells; ++i) {
        if (i % side <= last_start)
            candidates.emplace_back(i, i + distance);
        if (length > 1 && i / side <= last_start)
            candidates.emplace_back(i, i + side * distance);
    }
    std::shuffle(candidates.begin(), candidates.end(), random);
    for (const auto &ends : candidates) {
        Board next = board;
        if (next.place(ends.first, ends.second) && fill(next, random, depth + 1)) {
            board = next;
            return true;
        }
    }
    return false;
}

}

void Board::automatic(Generator &random)
{
    Board fresh;
    if (!fill(fresh, random, 0))
        throw std::runtime_error("Не удалось расставить корабли");
    *this = fresh;
}

Shot Board::shoot(int cell)
{
    if (cell < 0 || cell >= cells || fired_[cell])
        return Shot::repeat;
    const int id = ship_[cell];
    if (id != 0 && (health_[id] <= 0 || decks_ <= 0))
        return Shot::repeat;
    fired_[cell] = true;
    if (id == 0)
        return Shot::miss;
    --health_[id];
    --decks_;
    if (decks_ == 0)
        return Shot::win;
    return health_[id] == 0 ? Shot::sunk : Shot::hit;
}

char Board::view(int cell, bool own) const
{
    if (cell < 0 || cell >= cells)
        throw std::out_of_range("cell");
    int id = ship_[cell];
    if (fired_[cell])
        return id == 0 ? 'o' : (health_[id] == 0 ? 'X' : 'x');
    return own && id != 0 ? '#' : '.';
}

std::string Board::remaining() const
{
    std::string result;
    for (int length = 4; length >= 1; --length)
        result += " " + std::to_string(length) + "x" + std::to_string(stock_[length]);
    return result;
}
