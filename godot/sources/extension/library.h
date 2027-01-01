#pragma once

#include <godot_cpp/variant/callable.hpp>
#include <godot_cpp/variant/string.hpp>

// What libpitaya has one time for the whole app: its start, the client info of the handshake, and its log.
namespace library {

// Each function that calls libpitaya calls this one first.
void start();
void update_client_info(const godot::String &p_platform, const godot::String &p_build_number, const godot::String &p_version);
void set_log_level(int p_level);
void set_log_function(const godot::Callable &p_function);
// Gives the lines of the log to the game, on the thread of the caller.
void deliver_log();
void stop();

} // namespace library
