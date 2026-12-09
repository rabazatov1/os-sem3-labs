#include "protocol.h"

#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unistd.h>
#include <vector>

namespace {

void *connect_child(void *context, const std::string &endpoint)
{
    if (endpoint == "-")
        return nullptr;
    void *socket = zmq_socket(context, ZMQ_DEALER);
    if (!socket)
        return nullptr;
    int linger = 0;
    zmq_setsockopt(socket, ZMQ_LINGER, &linger, sizeof linger);
    if (zmq_connect(socket, endpoint.c_str()) == -1) {
        zmq_close(socket);
        return nullptr;
    }
    return socket;
}

std::string sum_numbers(const std::string &payload, bool &ok)
{
    std::istringstream input(payload);
    long long count;
    if (!(input >> count) || count < 1 || count > 100000000)
        return "Invalid arguments";
    long long sum = 0;
    for (long long i = 0; i < count; ++i) {
        long long value;
        if (!(input >> value))
            return "Invalid arguments";
        if (__builtin_add_overflow(sum, value, &sum))
            return "Overflow";
    }
    std::string extra;
    if (input >> extra)
        return "Invalid arguments";
    ok = true;
    return std::to_string(sum);
}

int run(int id, const std::string &endpoint, const std::string &initial_child,
        int ready_fd)
{
    void *context = zmq_ctx_new();
    if (!context)
        return 1;
    void *parent = zmq_socket(context, ZMQ_ROUTER);
    if (!parent) {
        zmq_ctx_term(context);
        return 1;
    }
    int linger = 0;
    zmq_setsockopt(parent, ZMQ_LINGER, &linger, sizeof linger);
    if (zmq_bind(parent, endpoint.c_str()) == -1) {
        std::cerr << "worker " << id << ": " << zmq_strerror(errno) << '\n';
        zmq_close(parent);
        zmq_ctx_term(context);
        return 1;
    }
    void *child = connect_child(context, initial_child);
    if (initial_child != "-" && !child) {
        zmq_close(parent);
        zmq_ctx_term(context);
        return 1;
    }
    char ready = '1';
    if (write(ready_fd, &ready, 1) != 1) {
        if (child) zmq_close(child);
        zmq_close(parent);
        zmq_ctx_term(context);
        return 1;
    }
    close(ready_fd);

    std::unordered_map<std::string, std::string> waiting;
    bool running = true;
    while (running) {
        zmq_pollitem_t items[2] = {{parent, 0, ZMQ_POLLIN, 0},
                                   {child, 0, ZMQ_POLLIN, 0}};
        int count = child ? 2 : 1;
        if (zmq_poll(items, count, -1) == -1) {
            if (errno == EINTR) continue;
            break;
        }
        if (items[1].revents & ZMQ_POLLIN) {
            std::vector<std::string> reply;
            if (!receive_frames(child, reply) || reply.size() != 3)
                break;
            auto it = waiting.find(reply[0]);
            if (it != waiting.end()) {
                if (!send_frames(parent, {it->second, reply[0], reply[1], reply[2]}))
                    break;
                waiting.erase(it);
            }
        }
        if (!(items[0].revents & ZMQ_POLLIN))
            continue;
        std::vector<std::string> request;
        if (!receive_frames(parent, request) || request.size() != 5)
            break;
        int target;
        if (!parse_int(request[2], target))
            continue;
        if (target != id) {
            if (!child || !send_frames(child, {request[1], request[2], request[3], request[4]})) {
                send_frames(parent, {request[0], request[1], "ERR", "Node is unavailable"});
            } else {
                waiting[request[1]] = request[0];
            }
            continue;
        }
        std::string status = "OK";
        std::string result;
        if (request[3] == "PING") {
            result = "1";
        } else if (request[3] == "EXEC") {
            bool ok = false;
            result = sum_numbers(request[4], ok);
            if (!ok) status = "ERR";
        } else if (request[3] == "SET_CHILD") {
            void *next = connect_child(context, request[4]);
            if (request[4] != "-" && !next) {
                status = "ERR";
                result = "Cannot connect to child";
            } else {
                if (child) zmq_close(child);
                child = next;
            }
        } else if (request[3] == "STOP") {
            running = false;
        } else {
            status = "ERR";
            result = "Unknown operation";
        }
        if (!send_frames(parent, {request[0], request[1], status, result}))
            break;
    }
    if (child) zmq_close(child);
    zmq_close(parent);
    zmq_ctx_term(context);
    unlink(endpoint.substr(6).c_str());
    return running ? 1 : 0;
}

}

int main(int argc, char **argv)
{
    int id, ready_fd;
    if (argc != 5 || !parse_int(argv[1], id) || !parse_int(argv[4], ready_fd))
        return 1;
    return run(id, argv[2], argv[3], ready_fd);
}
