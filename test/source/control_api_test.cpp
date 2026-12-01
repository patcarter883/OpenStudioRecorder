// The control API's only job is to turn a request into exactly one backend call and an honest
// answer, so these tests drive the pure handler: a stub backend that records what it was asked. A
// change that stops the API from reaching the recorder - a route that no longer matches, an action
// that swallows the index, a refusal reported as success - fails here without a socket in sight.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstddef>
#include <string>
#include <vector>

#include "control_api.h"

namespace
{

using osr::control::Backend;
using osr::control::CameraSnapshot;
using osr::control::Response;
using osr::control::RecorderStatus;

class StubBackend final : public Backend
{
 public:
  RecorderStatus snapshot;
  bool refuse = false;
  std::string refusal = "camera 0 is stopping";
  std::vector<std::string> calls;

  RecorderStatus status() override { return snapshot; }

  bool camera_start(std::size_t index, std::string& reason) override
  {
    return note("camera.start:" + std::to_string(index), reason);
  }
  bool camera_stop(std::size_t index, std::string& reason) override
  {
    return note("camera.stop:" + std::to_string(index), reason);
  }
  bool camera_restart(std::size_t index, std::string& reason) override
  {
    return note("camera.restart:" + std::to_string(index), reason);
  }
  bool session_start(bool record, std::string& reason) override
  {
    return note(std::string("session.start:") + (record ? "record" : "preview"), reason);
  }
  bool session_stop(std::string& reason) override { return note("session.stop", reason); }
  bool config_reload(std::string& reason) override { return note("config.reload", reason); }

 private:
  bool note(const std::string& call, std::string& reason)
  {
    calls.push_back(call);
    if (!refuse)
      return true;
    reason = refusal;
    return false;
  }
};

CameraSnapshot camera(std::size_t index, const std::string& label, const std::string& state)
{
  CameraSnapshot cam;
  cam.index = index;
  cam.label = label;
  cam.state = state;
  return cam;
}

StubBackend stub_with_two_cameras()
{
  StubBackend stub;
  stub.snapshot.session = "recording";
  stub.snapshot.root = "/takes/2026-11-29_tennis";
  CameraSnapshot a = camera(0, "Nikon \"A\"", "running");
  a.fps = 29.97;
  a.frames = 120;
  a.drops = 3;
  a.file = "/takes/2026-11-29_tennis-nikon-a-002.mxf";
  CameraSnapshot b = camera(1, "Sony", "failed");
  b.error = "restart budget exhausted";
  stub.snapshot.cameras = {a, b};
  return stub;
}

}  // namespace

TEST_CASE("status reports the backend's session and every camera", "[control][api]")
{
  StubBackend stub = stub_with_two_cameras();

  const Response response = osr::control::handle(stub, "GET", "/api/status", "");

  REQUIRE(response.status == 200);
  using Catch::Matchers::ContainsSubstring;
  REQUIRE_THAT(response.body, ContainsSubstring("\"session\":\"recording\""));
  REQUIRE_THAT(response.body, ContainsSubstring("\"root\":\"/takes/2026-11-29_tennis\""));
  // A label and a file name are operator text: both reach JSON escaped, not raw.
  REQUIRE_THAT(response.body, ContainsSubstring("\"label\":\"Nikon \\\"A\\\"\""));
  REQUIRE_THAT(response.body, ContainsSubstring("\"state\":\"running\""));
  REQUIRE_THAT(response.body, ContainsSubstring("\"fps\":29.97"));
  REQUIRE_THAT(response.body, ContainsSubstring("\"drops\":3"));
  REQUIRE_THAT(response.body, ContainsSubstring("\"frames\":120"));
  REQUIRE_THAT(response.body, ContainsSubstring("-nikon-a-002.mxf"));
  REQUIRE_THAT(response.body, ContainsSubstring("\"state\":\"failed\""));
  REQUIRE_THAT(response.body, ContainsSubstring("restart budget exhausted"));
  REQUIRE(stub.calls.empty());
}

TEST_CASE("a camera action reaches the backend with that camera's index", "[control][api]")
{
  StubBackend stub = stub_with_two_cameras();

  const Response response = osr::control::handle(stub, "POST", "/api/camera/1/restart", "");

  // Accepted, not done: the stop behind a restart waits for a muxer to write its footer.
  REQUIRE(response.status == 202);
  REQUIRE(stub.calls == std::vector<std::string>{"camera.restart:1"});
  using Catch::Matchers::ContainsSubstring;
  REQUIRE_THAT(response.body, ContainsSubstring("\"accepted\":true"));
  REQUIRE_THAT(response.body, ContainsSubstring("\"camera\":1"));
  // A 202 promises the work, not the result: the state reported is the one it queued.
  REQUIRE_THAT(response.body, ContainsSubstring("\"state\":\"starting\""));
}

TEST_CASE("a status target's query string is not part of the route", "[control][api]")
{
  StubBackend stub = stub_with_two_cameras();

  const Response response = osr::control::handle(stub, "GET", "/api/status?wait=1", "");

  REQUIRE(response.status == 200);
}

TEST_CASE("an unknown path is a 404 in JSON", "[control][api]")
{
  StubBackend stub = stub_with_two_cameras();

  const Response response = osr::control::handle(stub, "GET", "/api/nope", "");

  REQUIRE(response.status == 404);
  using Catch::Matchers::ContainsSubstring;
  REQUIRE_THAT(response.body, ContainsSubstring("\"ok\":false"));
  REQUIRE_THAT(response.body, ContainsSubstring("\"error\":"));
  REQUIRE(stub.calls.empty());
}

TEST_CASE("a refused action is a 409 carrying the reason", "[control][api]")
{
  StubBackend stub = stub_with_two_cameras();
  stub.refuse = true;

  const Response response = osr::control::handle(stub, "POST", "/api/camera/0/stop", "");

  REQUIRE(response.status == 409);
  using Catch::Matchers::ContainsSubstring;
  REQUIRE_THAT(response.body, ContainsSubstring("\"ok\":false"));
  REQUIRE_THAT(response.body, ContainsSubstring("camera 0 is stopping"));
  // The refusal still proves the API reached the backend it was aimed at.
  REQUIRE(stub.calls == std::vector<std::string>{"camera.stop:0"});
}

TEST_CASE("a malformed session body is a 400 and starts nothing", "[control][api]")
{
  StubBackend stub = stub_with_two_cameras();

  for (const std::string& body : {std::string("{\"record\":"), std::string("record=true"),
                                  std::string(""), std::string("{\"record\":true,}")}) {
    INFO("body: " << body);
    const Response response = osr::control::handle(stub, "POST", "/api/session/start", body);
    REQUIRE(response.status == 400);
    using Catch::Matchers::ContainsSubstring;
    REQUIRE_THAT(response.body, ContainsSubstring("\"ok\":false"));
  }
  REQUIRE(stub.calls.empty());
}

TEST_CASE("session start carries the record flag through", "[control][api]")
{
  StubBackend stub = stub_with_two_cameras();

  const Response record =
      osr::control::handle(stub, "POST", "/api/session/start", "{\"record\": true}");
  const Response preview =
      osr::control::handle(stub, "POST", "/api/session/start", "{\"record\":false}");

  REQUIRE(record.status == 202);
  REQUIRE(preview.status == 202);
  REQUIRE(stub.calls ==
          std::vector<std::string>{"session.start:record", "session.start:preview"});
}

TEST_CASE("session stop and config reload reach the backend", "[control][api]")
{
  StubBackend stub = stub_with_two_cameras();

  REQUIRE(osr::control::handle(stub, "POST", "/api/session/stop", "").status == 202);
  REQUIRE(osr::control::handle(stub, "POST", "/api/config/reload", "").status == 202);

  REQUIRE(stub.calls == std::vector<std::string>{"session.stop", "config.reload"});
}
