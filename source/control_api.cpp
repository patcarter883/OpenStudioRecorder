#include "control_api.h"

#include <cctype>
#include <cstdio>
#include <exception>

namespace osr::control
{
namespace
{

// A label is operator text and a file name is a path: both go into JSON, so both are escaped here
// rather than trusted to be plain ASCII.
std::string escape(const std::string& text)
{
  std::string out;
  out.reserve(text.size());
  for (const unsigned char c : text) {
    switch (c) {
    case '"': out += "\\\""; break;
    case '\\': out += "\\\\"; break;
    case '\n': out += "\\n"; break;
    case '\r': out += "\\r"; break;
    case '\t': out += "\\t"; break;
    default:
      if (c < 0x20) {
        char buf[8];
        std::snprintf(buf, sizeof buf, "\\u%04x", c);
        out += buf;
      } else {
        out += static_cast<char>(c);
      }
    }
  }
  return out;
}

std::string number(double value)
{
  char buf[32];
  std::snprintf(buf, sizeof buf, "%.2f", value);
  return buf;
}

Response json_error(int status, const std::string& message)
{
  return {status, "{\"ok\":false,\"error\":\"" + escape(message) + "\"}"};
}

Response refused(const std::string& reason)
{
  return json_error(409, reason.empty() ? std::string("the recorder refused that") : reason);
}

Response accepted(const std::string& fields)
{
  return {202, "{\"ok\":true,\"accepted\":true" + fields + "}"};
}

void skip_ws(const std::string& text, std::size_t& i)
{
  while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i])))
    ++i;
}

// The one body this API takes: {"record": true}. Strict on purpose - a body the handler does not
// understand is a 400, never a guess at what the operator meant.
bool parse_record(const std::string& body, bool& record)
{
  std::size_t i = 0;
  skip_ws(body, i);
  if (i >= body.size() || body[i] != '{')
    return false;
  skip_ws(body, ++i);
  if (i >= body.size() || body[i] != '"')
    return false;
  const std::size_t key_end = body.find('"', i + 1);
  if (key_end == std::string::npos)
    return false;
  const std::string key = body.substr(i + 1, key_end - i - 1);
  i = key_end + 1;
  skip_ws(body, i);
  if (i >= body.size() || body[i] != ':')
    return false;
  skip_ws(body, ++i);
  bool value = false;
  if (body.compare(i, 4, "true") == 0) {
    value = true;
    i += 4;
  } else if (body.compare(i, 5, "false") == 0) {
    i += 5;
  } else {
    return false;
  }
  skip_ws(body, i);
  if (i >= body.size() || body[i] != '}')
    return false;
  ++i;
  skip_ws(body, i);
  if (i != body.size() || key != "record")
    return false;
  record = value;
  return true;
}

// /api/camera/<index>/<start|stop|restart> - true only for exactly that shape.
bool parse_camera_path(const std::string& path, std::size_t& index, std::string& action)
{
  static const std::string prefix = "/api/camera/";
  if (path.compare(0, prefix.size(), prefix) != 0)
    return false;
  const std::size_t action_slash = path.find('/', prefix.size());
  if (action_slash == std::string::npos)
    return false;
  const std::string digits = path.substr(prefix.size(), action_slash - prefix.size());
  if (digits.empty() || digits.size() > 3)
    return false;
  for (const char c : digits)
    if (!std::isdigit(static_cast<unsigned char>(c)))
      return false;
  action = path.substr(action_slash + 1);
  if (action != "start" && action != "stop" && action != "restart")
    return false;
  index = static_cast<std::size_t>(std::stoul(digits));
  return true;
}

std::string status_json(const RecorderStatus& status)
{
  std::string out = "{\"session\":\"" + escape(status.session) + "\",\"root\":\""
                    + escape(status.root) + "\",\"cameras\":[";
  for (std::size_t i = 0; i < status.cameras.size(); ++i) {
    const CameraSnapshot& cam = status.cameras[i];
    if (i != 0)
      out += ',';
    out += "{\"index\":" + std::to_string(cam.index)
           + ",\"label\":\"" + escape(cam.label)
           + "\",\"state\":\"" + escape(cam.state)
           + "\",\"fps\":" + number(cam.fps)
           + ",\"drops\":" + std::to_string(cam.drops)
           + ",\"frames\":" + std::to_string(cam.frames)
           + ",\"file\":\"" + escape(cam.file)
           + "\",\"error\":\"" + escape(cam.error) + "\"}";
  }
  out += "]}";
  return out;
}

}  // namespace

Response handle(Backend& backend, const std::string& method, const std::string& target,
                const std::string& body)
{
  try {
    const std::string path = target.substr(0, target.find_first_of("?#"));
    const bool is_get = method == "GET" || method == "HEAD";

    if (path == "/api/status") {
      if (!is_get)
        return json_error(405, method + " is not allowed on /api/status");
      return {200, status_json(backend.status())};
    }

    if (method != "POST")
      return json_error(404, "no such endpoint: " + method + " " + path);

    if (path == "/api/session/start") {
      bool record = false;
      if (!parse_record(body, record))
        return json_error(400, "body must be {\"record\": true|false}");
      std::string reason;
      if (!backend.session_start(record, reason))
        return refused(reason);
      return accepted(std::string(",\"action\":\"session.start\",\"record\":")
                      + (record ? "true" : "false") + ",\"state\":\"starting\"");
    }

    if (path == "/api/session/stop") {
      std::string reason;
      if (!backend.session_stop(reason))
        return refused(reason);
      return accepted(",\"action\":\"session.stop\",\"state\":\"stopping\"");
    }

    if (path == "/api/config/reload") {
      std::string reason;
      if (!backend.config_reload(reason))
        return refused(reason);
      return accepted(",\"action\":\"config.reload\"");
    }

    std::size_t index = 0;
    std::string action;
    if (parse_camera_path(path, index, action)) {
      std::string reason;
      bool ok = true;
      if (action == "start")
        ok = backend.camera_start(index, reason);
      else if (action == "stop")
        ok = backend.camera_stop(index, reason);
      else
        ok = backend.camera_restart(index, reason);
      if (!ok)
        return refused(reason);
      // The state the request has just queued: a 202 is a promise to start or stop, not a claim
      // that a muxer has finished with its file.
      const char* queued = action == "stop" ? "stopping" : "starting";
      return accepted(",\"camera\":" + std::to_string(index) + ",\"action\":\"" + action
                      + "\",\"state\":\"" + queued + "\"");
    }

    return json_error(404, "no such endpoint: " + method + " " + path);
  } catch (const std::exception& e) {
    return json_error(500, std::string("handler failed: ") + e.what());
  } catch (...) {
    return json_error(500, "handler failed");
  }
}

}  // namespace osr::control
