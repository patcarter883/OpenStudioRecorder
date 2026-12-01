#include "control_server.h"

#include <cstdlib>
#include <exception>
#include <thread>

#include <httplib.h>

#include "control_api.h"

namespace osr::control
{

int control_port()
{
  const char* text = std::getenv("OSR_CONTROL_PORT");
  if (text == nullptr || *text == '\0')
    return kDefaultPort;
  char* end = nullptr;
  const long port = std::strtol(text, &end, 10);
  if (end == text || *end != '\0' || port <= 0 || port > 65535)
    return kDefaultPort;
  return static_cast<int>(port);
}

bool start_server(Backend& backend, int port)
{
  // One server for the life of the process: an API that stops when a local variable goes out of
  // scope is worse than no API at all.
  static auto* server = new httplib::Server;
  server->set_payload_max_length(64 * 1024);
  server->set_read_timeout(5, 0);
  server->set_write_timeout(5, 0);
  server->set_keep_alive_max_count(1);

  // Every method goes through the same pure handler; the routing lives there, where the gate can
  // drive it. A request that reaches here never waits for a muxer: the backend queues the work.
  const auto route = [&backend](const httplib::Request& request, httplib::Response& response) {
    const Response answer = handle(backend, request.method, request.path, request.body);
    response.status = answer.status;
    response.set_content(answer.body, "application/json");
    response.set_header("Cache-Control", "no-store");
  };
  server->Get(".*", route);
  server->Post(".*", route);
  server->set_exception_handler([](const httplib::Request&, httplib::Response& response,
                                   std::exception_ptr) {
    response.status = 500;
    response.set_content("{\"ok\":false,\"error\":\"handler failed\"}", "application/json");
  });

  if (!server->bind_to_port("127.0.0.1", port))
    return false;
  std::thread([] { server->listen_after_bind(); }).detach();
  return true;
}

}  // namespace osr::control
