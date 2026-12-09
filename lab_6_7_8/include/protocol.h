#pragma once

#include <zmq.h>

#include <string>
#include <vector>

bool send_frames(void *socket, const std::vector<std::string> &frames);
bool receive_frames(void *socket, std::vector<std::string> &frames);
std::string node_endpoint(int controller_pid, int id);
bool parse_int(const std::string &text, int &value);
