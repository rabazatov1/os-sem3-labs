#include "protocol.h"

#include <cerrno>
#include <climits>
#include <cstdlib>

bool send_frames(void *socket, const std::vector<std::string> &frames)
{
    for (size_t i = 0; i < frames.size(); ++i) {
        int flags = i + 1 < frames.size() ? ZMQ_SNDMORE : 0;
        if (zmq_send(socket, frames[i].data(), frames[i].size(), flags) == -1)
            return false;
    }
    return true;
}

bool receive_frames(void *socket, std::vector<std::string> &frames)
{
    frames.clear();
    for (;;) {
        zmq_msg_t message;
        if (zmq_msg_init(&message) == -1)
            return false;
        if (zmq_msg_recv(&message, socket, 0) == -1) {
            zmq_msg_close(&message);
            return false;
        }
        frames.emplace_back(static_cast<const char *>(zmq_msg_data(&message)),
                            zmq_msg_size(&message));
        int more = zmq_msg_more(&message);
        zmq_msg_close(&message);
        if (!more)
            return true;
    }
}

std::string node_endpoint(int controller_pid, int id)
{
    return "ipc:///tmp/os_lab_6_7_8_" + std::to_string(controller_pid) +
           "_" + std::to_string(id) + ".sock";
}

bool parse_int(const std::string &text, int &value)
{
    if (text.empty())
        return false;
    char *end = nullptr;
    errno = 0;
    long result = std::strtol(text.c_str(), &end, 10);
    if (errno != 0 || *end != '\0' || result < INT_MIN || result > INT_MAX)
        return false;
    value = static_cast<int>(result);
    return true;
}
