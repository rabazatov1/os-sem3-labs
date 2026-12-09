#include "protocol.h"

#include <zmq.h>

#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <sys/poll.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
volatile sig_atomic_t stop_requested = 0;

void request_stop(int)
{
    stop_requested = 1;
}

struct Node {
    pid_t pid;
    int parent;
    int child;
    std::string endpoint;
    bool alive;
};

struct Result {
    bool ok;
    std::string value;
};

struct Pending {
    int target;
    bool asynchronous;
    Clock::time_point deadline;
};

class Controller {
public:
    Controller() : context_(zmq_ctx_new()), owner_(getpid()) {}

    ~Controller()
    {
        for (auto &[id, node] : nodes_) {
            if (node.alive) kill(node.pid, SIGTERM);
        }
        for (auto &[id, node] : nodes_) {
            if (node.alive) {
                int status;
                while (waitpid(node.pid, &status, 0) == -1 && errno == EINTR) {}
            }
            unlink(node.endpoint.substr(6).c_str());
        }
        for (auto &[id, socket] : roots_) zmq_close(socket);
        if (context_) zmq_ctx_term(context_);
    }

    bool valid() const { return context_ != nullptr; }

    void run()
    {
        while (!stop_requested && (!input_closed_ || !pending_.empty()))
            pump(true, 100);
    }

private:
    void *context_;
    pid_t owner_;
    std::map<int, Node> nodes_;
    std::map<int, void *> roots_;
    std::map<std::string, Pending> pending_;
    std::map<std::string, Result> completed_;
    unsigned long long serial_ = 0;
    bool input_closed_ = false;
    std::string input_buffer_;

    void reap()
    {
        int status;
        pid_t pid;
        while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
            for (auto &[id, node] : nodes_)
                if (node.pid == pid) node.alive = false;
        }
    }

    int root_of(int id) const
    {
        auto it = nodes_.find(id);
        if (it == nodes_.end() || !it->second.alive) return -1;
        while (it->second.parent != -1) {
            it = nodes_.find(it->second.parent);
            if (it == nodes_.end() || !it->second.alive) return -1;
        }
        return it->first;
    }

    bool connect_root(int id, const std::string &endpoint)
    {
        void *socket = zmq_socket(context_, ZMQ_DEALER);
        if (!socket) return false;
        int linger = 0;
        zmq_setsockopt(socket, ZMQ_LINGER, &linger, sizeof linger);
        if (zmq_connect(socket, endpoint.c_str()) == -1) {
            zmq_close(socket);
            return false;
        }
        roots_[id] = socket;
        return true;
    }

    std::string submit(int id, const std::string &operation,
                       const std::string &payload, bool asynchronous = false)
    {
        int root = root_of(id);
        auto it = roots_.find(root);
        if (it == roots_.end()) return {};
        std::string sequence = std::to_string(++serial_);
        int seconds = operation == "EXEC" ? 10 : 2;
        pending_[sequence] = {id, asynchronous, Clock::now() + std::chrono::seconds(seconds)};
        if (!send_frames(it->second, {sequence, std::to_string(id), operation, payload})) {
            pending_.erase(sequence);
            return {};
        }
        return sequence;
    }

    Result wait_for(const std::string &sequence)
    {
        if (sequence.empty()) return {false, "Node is unavailable"};
        while (!completed_.count(sequence)) pump(false, 100);
        Result result = completed_.at(sequence);
        completed_.erase(sequence);
        return result;
    }

    void wait_async()
    {
        while (!pending_.empty()) pump(false, 100);
    }

    void handle_reply(void *socket)
    {
        std::vector<std::string> frames;
        if (!receive_frames(socket, frames) || frames.size() != 3) return;
        auto it = pending_.find(frames[0]);
        if (it == pending_.end()) return;
        Result result = {frames[1] == "OK", frames[2]};
        if (it->second.asynchronous) {
            if (result.ok)
                std::cout << "Ok:" << it->second.target << ": " << result.value << '\n';
            else
                std::cout << "Error:" << it->second.target << ": " << result.value << '\n';
            std::cout.flush();
        } else {
            completed_[frames[0]] = result;
        }
        pending_.erase(it);
    }

    void expire()
    {
        auto now = Clock::now();
        for (auto it = pending_.begin(); it != pending_.end();) {
            if (it->second.deadline > now) {
                ++it;
                continue;
            }
            if (it->second.asynchronous) {
                std::cout << "Error:" << it->second.target
                          << ": Node is unavailable\n";
                std::cout.flush();
            } else {
                completed_[it->first] = {false, "Node is unavailable"};
            }
            it = pending_.erase(it);
        }
    }

    void pump(bool read_input, long timeout)
    {
        reap();
        std::vector<zmq_pollitem_t> items;
        std::vector<void *> sockets;
        for (auto &[id, socket] : roots_) {
            items.push_back({socket, 0, ZMQ_POLLIN, 0});
            sockets.push_back(socket);
        }
        bool include_input = read_input && !input_closed_;
        if (include_input) items.push_back({nullptr, STDIN_FILENO, ZMQ_POLLIN, 0});
        int result = zmq_poll(items.data(), items.size(), timeout);
        if (result == -1 && errno != EINTR) {
            std::cerr << "zmq_poll: " << zmq_strerror(errno) << '\n';
            input_closed_ = true;
        }
        for (size_t i = 0; i < sockets.size(); ++i)
            if (items[i].revents & ZMQ_POLLIN) handle_reply(sockets[i]);
        expire();
        if (include_input && items.back().revents) {
            char buffer[4096];
            ssize_t count = read(STDIN_FILENO, buffer, sizeof buffer);
            if (count > 0) {
                input_buffer_.append(buffer, static_cast<size_t>(count));
                size_t pos;
                while ((pos = input_buffer_.find('\n')) != std::string::npos) {
                    std::string line = input_buffer_.substr(0, pos);
                    input_buffer_.erase(0, pos + 1);
                    command(line);
                }
            } else if (count == 0) {
                input_closed_ = true;
                if (!input_buffer_.empty()) command(input_buffer_);
                input_buffer_.clear();
            } else if (errno != EINTR) {
                std::perror("read(stdin)");
                input_closed_ = true;
            }
        }
    }

    bool spawn(int id, const std::string &endpoint,
               const std::string &child_endpoint, pid_t &pid)
    {
        int ready[2];
        if (pipe(ready) == -1) return false;
        pid = fork();
        if (pid == -1) {
            close(ready[0]); close(ready[1]);
            return false;
        }
        if (pid == 0) {
            close(ready[0]);
            std::string id_arg = std::to_string(id);
            std::string fd_arg = std::to_string(ready[1]);
            execl("./build/worker", "worker", id_arg.c_str(), endpoint.c_str(),
                  child_endpoint.c_str(), fd_arg.c_str(), nullptr);
            _exit(127);
        }
        close(ready[1]);
        pollfd item = {ready[0], POLLIN, 0};
        int outcome;
        do { outcome = poll(&item, 1, 2000); } while (outcome == -1 && errno == EINTR);
        char signal;
        bool ok = outcome > 0 && (item.revents & POLLIN) && read(ready[0], &signal, 1) == 1;
        close(ready[0]);
        if (!ok) {
            kill(pid, SIGTERM);
            int status;
            while (waitpid(pid, &status, 0) == -1 && errno == EINTR) {}
        }
        return ok;
    }

    void create(int id, int parent)
    {
        if (id == -1) { std::cout << "Error: Invalid id\n"; return; }
        if (nodes_.count(id)) { std::cout << "Error: Already exists\n"; return; }
        if (parent != -1 && !nodes_.count(parent)) {
            std::cout << "Error: Parent not found\n"; return;
        }
        if (parent != -1 && !wait_for(submit(parent, "PING", "")).ok) {
            std::cout << "Error: Parent is unavailable\n"; return;
        }
        wait_async();
        int child = parent == -1 ? -1 : nodes_.at(parent).child;
        std::string endpoint = node_endpoint(owner_, id);
        std::string next = child == -1 ? "-" : nodes_.at(child).endpoint;
        pid_t pid;
        if (!spawn(id, endpoint, next, pid)) {
            std::cout << "Error: Cannot start node\n"; return;
        }
        if (parent == -1) {
            if (!connect_root(id, endpoint)) {
                kill(pid, SIGTERM);
                int status; waitpid(pid, &status, 0);
                std::cout << "Error: Cannot connect to node\n"; return;
            }
        } else {
            Result result = wait_for(submit(parent, "SET_CHILD", endpoint));
            if (!result.ok) {
                kill(pid, SIGTERM);
                int status; waitpid(pid, &status, 0);
                std::cout << "Error: Parent is unavailable\n"; return;
            }
            nodes_.at(parent).child = id;
            if (child != -1) nodes_.at(child).parent = id;
        }
        nodes_[id] = {pid, parent, child, endpoint, true};
        std::cout << "Ok: " << pid << '\n';
    }

    void remove(int id)
    {
        auto it = nodes_.find(id);
        if (it == nodes_.end()) { std::cout << "Error: Not found\n"; return; }
        if (!wait_for(submit(id, "PING", "")).ok) {
            std::cout << "Error: Node is unavailable\n"; return;
        }
        wait_async();
        int parent = it->second.parent;
        int child = it->second.child;
        if (parent == -1) {
            if (child != -1 && !connect_root(child, nodes_.at(child).endpoint)) {
                std::cout << "Error: Cannot connect to child\n"; return;
            }
        } else {
            std::string endpoint = child == -1 ? "-" : nodes_.at(child).endpoint;
            if (!wait_for(submit(parent, "SET_CHILD", endpoint)).ok) {
                std::cout << "Error: Node is unavailable\n"; return;
            }
        }
        if (parent == -1) {
            zmq_close(roots_.at(id));
            roots_.erase(id);
        } else {
            nodes_.at(parent).child = child;
        }
        if (child != -1) nodes_.at(child).parent = parent;
        if (it->second.alive) {
            kill(it->second.pid, SIGTERM);
            int status;
            while (waitpid(it->second.pid, &status, 0) == -1 && errno == EINTR) {}
        }
        unlink(it->second.endpoint.substr(6).c_str());
        nodes_.erase(it);
        std::cout << "Ok\n";
    }

    void pingall()
    {
        std::map<int, std::string> requests;
        for (auto &[id, node] : nodes_)
            requests[id] = submit(id, "PING", "");
        std::vector<int> unavailable;
        for (auto &[id, sequence] : requests)
            if (!wait_for(sequence).ok) unavailable.push_back(id);
        std::cout << "Ok: ";
        if (unavailable.empty()) {
            std::cout << "-1\n";
        } else {
            for (size_t i = 0; i < unavailable.size(); ++i) {
                if (i) std::cout << ';';
                std::cout << unavailable[i];
            }
            std::cout << '\n';
        }
    }

    void command(const std::string &line)
    {
        std::istringstream input(line);
        std::string verb, id_text, parent_text, extra;
        if (!(input >> verb)) return;
        if (verb == "pingall") {
            if (input >> extra) std::cout << "Error: Invalid command\n";
            else pingall();
            return;
        }
        int id;
        if (!(input >> id_text) || !parse_int(id_text, id)) {
            std::cout << "Error: Invalid id\n"; return;
        }
        if (verb == "create") {
            int parent = -1;
            if (input >> parent_text) {
                if (!parse_int(parent_text, parent)) {
                    std::cout << "Error: Invalid parent\n"; return;
                }
            }
            if (input >> extra) { std::cout << "Error: Invalid command\n"; return; }
            create(id, parent);
        } else if (verb == "remove") {
            if (input >> extra) { std::cout << "Error: Invalid command\n"; return; }
            remove(id);
        } else if (verb == "exec") {
            std::string payload;
            std::getline(input, payload);
            if (!nodes_.count(id)) {
                std::cout << "Error:" << id << ": Not found\n";
            } else if (submit(id, "EXEC", payload, true).empty()) {
                std::cout << "Error:" << id << ": Node is unavailable\n";
            }
        } else {
            std::cout << "Error: Invalid command\n";
        }
        std::cout.flush();
    }
};

}

int main()
{
    std::cout << std::unitbuf;
    struct sigaction action = {};
    action.sa_handler = request_stop;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGINT, &action, nullptr) == -1 ||
        sigaction(SIGTERM, &action, nullptr) == -1) {
        std::perror("sigaction");
        return 1;
    }
    Controller controller;
    if (!controller.valid()) {
        std::cerr << "Cannot create ZeroMQ context\n";
        return 1;
    }
    controller.run();
    return 0;
}
