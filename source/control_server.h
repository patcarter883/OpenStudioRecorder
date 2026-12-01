#pragma once

#include "control_backend.h"

namespace osr::control
{

// Where the API listens: OSR_CONTROL_PORT when it holds a port number, else 8765.
constexpr int kDefaultPort = 8765;
int control_port();

// Serve the API on 127.0.0.1:<port> from a thread of its own, until the process ends. Loopback
// only, deliberately: the rig is on a LAN and this API can stop a camera. False when the port
// cannot be bound - the caller reports that and carries on, because a recorder with no control API
// is still a recorder.
bool start_server(Backend& backend, int port);

}  // namespace osr::control
