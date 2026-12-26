#include "board.h"

#include <iostream>
#include <stdexcept>

namespace {

void check(bool condition, const char *reason)
{
    if (!condition)
        throw std::runtime_error(reason);
}

void placement()
{
    for (int i = 0; i < cells; ++i)
        check(coordinate(label(i)) == i, "coordinate round trip");
    for (const auto *invalid : {"", "AA", "A0", "A01", "B11", "K1", "J-1", "10", "a:"})
        check(coordinate(invalid) == -1, "invalid coordinate");
    check(coordinate("j10") == 99, "last cell");

    Board board;
    check(!board.place(-1, 0) && !board.place(100, 100), "bounds");
    check(!board.place(0, 4) && !board.place(9, 10), "length or diagonal");
    check(board.place(3, 0), "reversed endpoints");
    check(!board.place(0, 0) && !board.place(14, 14), "overlap or touching");
    check(!board.place(20, 23), "one four-deck ship");
    check(board.place(99, 79), "vertical ship at the edge");
    check(board.place(50, 50), "single deck");
    check(board.shoot(10) == Shot::miss, "miss");
    check(board.shoot(10) == Shot::repeat, "repeat miss");
    check(board.shoot(99) == Shot::hit, "hit");
    check(board.shoot(99) == Shot::repeat, "repeat hit");
    check(board.shoot(89) == Shot::hit && board.shoot(79) == Shot::sunk, "sunk");
    check(board.view(99, false) == 'X', "sunk ship visibility");
}

void random_boards()
{
    Board::Generator rng(42);
    Board board;
    for (int trial = 0; trial < 1000; ++trial) {
        board.automatic(rng);
        check(board.complete(), "incomplete fleet");
        int hits = 0, sunk = 0, wins = 0;
        for (int i = 0; i < cells; ++i) {
            check(board.view(i, false) == '.', "exposed deck");
            if (board.view(i, true) != '#')
                continue;
            if (i / side < side - 1) {
                if (i % side)
                    check(board.view(i + 9, true) != '#', "left diagonal");
                if (i % side < side - 1)
                    check(board.view(i + 11, true) != '#', "right diagonal");
            }
            Shot shot = board.shoot(i);
            check(shot == Shot::hit || shot == Shot::sunk || shot == Shot::win, "hit type");
            check(hits < 20, "too many hits");
            ++hits;
            if (shot == Shot::sunk) {
                check(sunk < 9, "too many sunk ships");
                ++sunk;
            }
            if (shot == Shot::win) {
                check(wins == 0, "duplicate victory");
                ++wins;
            }
            check((shot == Shot::win) == (hits == 20), "victory timing");
        }
        check(hits == 20 && sunk == 9 && wins == 1, "fleet totals");
    }
}

}

int main()
{
    try {
        placement();
        random_boards();
        std::cout << "PASS board: coordinates, placement, shots, 1000 random fleets\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    } catch (...) {
        std::cerr << "ERROR Неизвестная ошибка теста поля\n";
        return 1;
    }
}
