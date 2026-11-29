#pragma once

#include <string>

#include "control_backend.h"

namespace osr::control
{

struct Response
{
  int status = 200;
  std::string body;  // JSON, always - the client should never have to parse HTML
};

// The whole API as a pure function: (method, request target, body) in, (status, JSON) out. The
// target's query string is ignored. Never throws and never blocks; every action it accepts is only
// queued by the backend, which is why an accepted action answers 202 rather than a finished state.
Response handle(Backend& backend, const std::string& method, const std::string& target,
                const std::string& body);

}  // namespace osr::control
