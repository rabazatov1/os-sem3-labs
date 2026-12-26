#include "game.h"
#include "ipc.h"

#include <iostream>
#include <stdexcept>
#include <utility>

Game::Game(Sender sender) : send_(std::move(sender)), random_(std::random_device{}()) {}

void Game::show(const Room &room, int index)
{
    const Seat &me = room.seats[index];
    const Seat &other = room.seats[1 - index];
    std::string text = "BOARD " + me.name + " / " +
                       (other.name.empty() ? "ожидание" : other.name);
    text += "\n   ABCDEFGHIJ       ABCDEFGHIJ\n";
    for (int row = 0; row < side; ++row) {
        const std::string number = (row < 9 ? " " : "") + std::to_string(row + 1) + " ";
        text += number;
        for (int col = 0; col < side; ++col)
            text += me.board.view(row * side + col, true);
        text += "    " + number;
        for (int col = 0; col < side; ++col)
            text += other.board.view(row * side + col, false);
        text += '\n';
    }
    if (room.turn >= 0)
        text += "TURN " + room.seats[room.turn].name;
    else if (me.ready)
        text += "WAIT Ожидайте соперника";
    else
        text += "FLEET Осталось (длина x число)" + me.board.remaining();
    send_(me.name, text);
}

void Game::start(Room &room)
{
    room.turn = 0;
    std::cerr << "START room=" << membership_.at(room.seats[0].name)
              << " players=" << room.seats[0].name << ',' << room.seats[1].name << '\n';
    for (int i = 0; i < 2; ++i) {
        send_(room.seats[i].name, "START " + room.seats[0].name + " vs " + room.seats[1].name);
        show(room, i);
    }
}

void Game::close_room(const std::string &id)
{
    auto it = rooms_.find(id);
    if (it == rooms_.end())
        return;
    for (const auto &seat : it->second.seats)
        membership_.erase(seat.name);
    rooms_.erase(it);
}

void Game::finish(const std::string &winner, const std::string &loser, const std::string &reason)
{
    const std::string id = membership_.at(winner);
    try {
        stats_.finish(winner, loser);
    } catch (const std::runtime_error &error) {
        std::cerr << "STATS ERROR room=" << id << " " << error.what() << '\n';
        const std::string message = "ERR stats Партия завершена без изменения счёта";
        send_(winner, message);
        send_(loser, message);
        close_room(id);
        return;
    }
    std::cerr << "RESULT room=" << id << " winner=" << winner
              << " loser=" << loser << " reason=" << reason << '\n';
    send_(winner, "WIN " + reason + " Победа");
    send_(loser, "LOSS " + reason + " Поражение");
    close_room(id);
}

void Game::leave(const std::string &name)
{
    auto it = membership_.find(name);
    if (it == membership_.end())
        return;
    const std::string id = it->second;
    const Room &room = rooms_.at(id);
    if (room.turn >= 0) {
        const auto &opponent = room.seats[room.seats[0].name == name ? 1 : 0].name;
        finish(opponent, name, "forfeit");
    } else {
        for (const auto &seat : room.seats)
            if (!seat.name.empty())
                send_(seat.name, "CLOSED " + id + " Игра отменена до старта");
        close_room(id);
    }
}

void Game::shoot(Room &room, int index, int cell)
{
    const std::string &name = room.seats[index].name;
    if (room.turn != index) {
        send_(name, room.turn < 0 ? "ERR Игра ещё не началась" : "ERR Ход соперника");
        return;
    }
    if (cell < 0) {
        send_(name, "ERR Укажите клетку от A1 до J10");
        return;
    }

    auto &enemy = room.seats[1 - index];
    Shot result = enemy.board.shoot(cell);
    if (result == Shot::repeat) {
        send_(name, "ERR В эту клетку уже стреляли");
        return;
    }

    std::string message = "SHOT " + name + " " + label(cell);
    if (result == Shot::miss) {
        message += " miss Мимо";
        room.turn = 1 - index;
    } else if (result == Shot::hit) {
        message += " hit Ранен";
    } else {
        message += " sunk Убит";
    }
    for (const auto &seat : room.seats)
        send_(seat.name, message);
    if (result == Shot::win) {
        finish(name, enemy.name, "fleet");
        return;
    }
    show(room, 0);
    show(room, 1);
}

void Game::command(const std::string &name, const std::vector<std::string> &args)
{
    if (args.empty())
        return;
    const auto &cmd = args.front();
    auto answer = [&](const std::string &s) { send_(name, s); };
    if (cmd == "stats" && args.size() == 1) {
        auto score = stats_.get(name);
        answer("STATS " + name + " wins=" + std::to_string(score.wins) +
               " losses=" + std::to_string(score.losses));
        return;
    }
    if (cmd == "list" && args.size() == 1) {
        std::string list = "GAMES";
        for (const auto &[id, room] : rooms_)
            if (room.seats[1].name.empty())
                list += " " + id;
        answer(list == "GAMES" ? list + " (нет свободных игр)" : list);
        return;
    }
    if (cmd == "leave" && args.size() == 1) {
        if (!membership_.count(name))
            return answer("ERR Вы не в игре");
        leave(name);
        return;
    }
    auto member = membership_.find(name);
    if ((cmd == "create" || cmd == "join") && args.size() == 2) {
        const auto &id = args[1];
        if (member != membership_.end())
            return answer("ERR Сначала покиньте текущую игру");
        if (!valid_name(id))
            return answer("ERR Недопустимое имя игры");
        if (cmd == "create") {
            if (rooms_.count(id))
                return answer("ERR Имя игры занято");
            rooms_[id].seats[0].name = name;
            answer("CREATED " + id + " Расставьте корабли и введите ready");
        } else {
            auto it = rooms_.find(id);
            if (it == rooms_.end())
                return answer("ERR Игра не найдена");
            if (!it->second.seats[1].name.empty())
                return answer("ERR Игра заполнена");
            it->second.seats[1].name = name;
            send_(it->second.seats[0].name, "JOIN " + name);
            answer("JOINED " + id + " Расставьте корабли и введите ready");
        }
        membership_.emplace(name, id);
        return;
    }
    if (member == membership_.end())
        return answer("ERR Используйте create ИМЯ или join ИМЯ. Справка help");

    auto &room = rooms_.at(member->second);
    const int index = room.seats[0].name == name ? 0 : 1;
    auto &me = room.seats[index];
    if (cmd == "board" && args.size() == 1)
        return show(room, index);
    if (cmd == "shoot" && args.size() == 2)
        return shoot(room, index, coordinate(args[1]));
    if (me.ready)
        return answer("ERR Расстановка завершена. Справка help");
    if (cmd == "auto" && args.size() == 1) {
        me.board.automatic(random_);
    } else if (cmd == "reset" && args.size() == 1) {
        me.board = Board{};
    } else if (cmd == "place" && (args.size() == 2 || args.size() == 3)) {
        if (!me.board.place(coordinate(args[1]), coordinate(args.back())))
            return answer("ERR Проверьте длину, положение и соседние клетки");
    } else if (cmd == "ready" && args.size() == 1) {
        if (!me.board.complete())
            return answer("ERR Расставьте все 10 кораблей");
        me.ready = true;
        if (room.seats[1 - index].ready)
            return start(room);
    } else {
        return answer("ERR Неизвестная команда или число аргументов. Справка help");
    }
    show(room, index);
}
