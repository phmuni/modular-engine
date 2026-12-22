// The editor's MCP server: the JSON-RPC it speaks (initialize, tools/list, tools/call, notifications, batches), the
// local HTTP server under it (only local origins, POST only, bodies by length), and the tools run against the live
// engine over a real connection: create, read, change and delete entities, run Lua and read back what it printed, take
// a screenshot, read the log, and undo an edit made while the editor edits.

#include "foundation/core/engine.h"
#include "foundation/core/logger.h"
#include "systems/mcp/localHttpServer.h"
#include "systems/mcp/mcpProtocol.h"
#include "systems/mcp/mcpService.h"
#include "testing.h"
#include <cstdio>
#include <fstream>
#include <future>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

using json = nlohmann::json;

namespace {
json rpc(int port, const json &message, int *status = nullptr,
         const std::map<std::string, std::string> &headers = {{"Content-Type", "application/json"}}) {
  auto answer = localHttpRequest(port, "POST", "/mcp", message.dump(), headers);
  if (status)
    *status = answer ? answer->first : -1;
  if (!answer || answer->second.empty())
    return json();
  return json::parse(answer->second, nullptr, false);
}

// A tools/call over HTTP; the tool's result
json callTool(int port, const std::string &name, const json &arguments) {
  static int next = 1;
  json answer = rpc(port, {{"jsonrpc", "2.0"},
                           {"id", next++},
                           {"method", "tools/call"},
                           {"params", {{"name", name}, {"arguments", arguments}}}});
  return answer.is_object() && answer.contains("result") ? answer["result"] : answer;
}

// The JSON a tool returned as text (null when it was not JSON)
json payload(const json &result) {
  if (!result.is_object() || !result.contains("content") || result["content"].empty())
    return json();
  return json::parse(result["content"][0].value("text", std::string()), nullptr, false);
}
bool isError(const json &result) { return result.is_object() && result.value("isError", false); }

McpProtocol testProtocol() {
  return McpProtocol("test", "1", "hello", {{"echo", "Echoes", {{"type", "object"}}}},
                     [](const std::string &, const json &arguments) {
                       return McpProtocol::textResult(arguments.dump());
                     });
}
} // namespace

TEST_CASE(mcp_protocol_answers_initialize_tools_and_notifications) {
  McpProtocol protocol = testProtocol();
  auto init = protocol.handleMessage(
      {{"jsonrpc", "2.0"}, {"id", 1}, {"method", "initialize"}, {"params", {{"protocolVersion", "2025-03-26"}}}});
  CHECK(init.has_value());
  CHECK_EQ((*init)["result"]["protocolVersion"].get<std::string>(), std::string("2025-03-26"));
  CHECK_EQ((*init)["result"]["instructions"].get<std::string>(), std::string("hello"));
  CHECK((*init)["result"]["capabilities"].contains("tools"));
  // A version it does not know: its newest
  auto other = protocol.handleMessage(
      {{"jsonrpc", "2.0"}, {"id", 2}, {"method", "initialize"}, {"params", {{"protocolVersion", "1999-01-01"}}}});
  CHECK_EQ((*other)["result"]["protocolVersion"].get<std::string>(), std::string("2025-06-18"));

  CHECK(!protocol.handleMessage({{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}}).has_value());
  auto list = protocol.handleMessage({{"jsonrpc", "2.0"}, {"id", "a"}, {"method", "tools/list"}});
  CHECK_EQ((*list)["id"].get<std::string>(), std::string("a"));
  CHECK_EQ((*list)["result"]["tools"][0]["name"].get<std::string>(), std::string("echo"));

  auto called = protocol.handleMessage({{"jsonrpc", "2.0"},
                                        {"id", 3},
                                        {"method", "tools/call"},
                                        {"params", {{"name", "echo"}, {"arguments", {{"x", 1}}}}}});
  CHECK_EQ((*called)["result"]["content"][0]["text"].get<std::string>(), std::string("{\"x\":1}"));
  auto unknown = protocol.handleMessage(
      {{"jsonrpc", "2.0"}, {"id", 4}, {"method", "tools/call"}, {"params", {{"name", "nope"}}}});
  CHECK_EQ((*unknown)["error"]["code"].get<int>(), -32602);
  auto missing = protocol.handleMessage({{"jsonrpc", "2.0"}, {"id", 5}, {"method", "resources/list"}});
  CHECK_EQ((*missing)["error"]["code"].get<int>(), -32601);

  // A batch answers its requests, not its notifications
  auto batch = protocol.handleMessage(json::array({{{"jsonrpc", "2.0"}, {"id", 6}, {"method", "ping"}},
                                                   {{"jsonrpc", "2.0"}, {"method", "notifications/cancelled"}}}));
  CHECK(batch->is_array());
  CHECK_EQ(batch->size(), size_t(1));

  CHECK(McpProtocol::originAllowed(""));
  CHECK(McpProtocol::originAllowed("http://localhost:3000"));
  CHECK(McpProtocol::originAllowed("http://127.0.0.1"));
  CHECK(McpProtocol::originAllowed("http://[::1]:8080"));
  CHECK(!McpProtocol::originAllowed("null"));
  CHECK(!McpProtocol::originAllowed("https://evil.example"));
  CHECK(!McpProtocol::originAllowed("http://localhost.evil.example"));
  CHECK(!McpProtocol::originAllowed("http://127.0.0.1.evil.example"));

  CHECK(McpProtocol::hostAllowed("127.0.0.1:47621"));
  CHECK(McpProtocol::hostAllowed("localhost"));
  CHECK(McpProtocol::hostAllowed("[::1]:47621"));
  CHECK(!McpProtocol::hostAllowed("evil.example:47621"));

  // The log read in pages from a sequence number misses no line; without one, the newest come
  const uint64_t start = Logger::lastSequence();
  for (int i = 0; i < 5; ++i)
    LOG_I("mcp page line %d", i);
  auto page = Logger::recent(start, Logger::Level::Debug, 2);
  CHECK_EQ(page.size(), size_t(2));
  CHECK(page.size() == 2 && page[0].text == "mcp page line 0" && page[1].text == "mcp page line 1");
  auto newest = Logger::recent(0, Logger::Level::Debug, 2);
  CHECK(newest.size() == 2 && newest[1].text == "mcp page line 4");

  // The project's port comes from its .mcp.json, the file Claude Code reads; anything else means none
  const std::string folder = testing::tempDir("mcp_port");
  auto write = [&](const std::string &text) {
    std::ofstream(folder + "/.mcp.json") << text;
    return McpService::projectPort(folder + "/.mcp.json");
  };
  CHECK_EQ(write(R"({"mcpServers": {"keep": {"type": "http", "url": "http://127.0.0.1:23456/mcp"}}})"), 23456);
  CHECK_EQ(write(R"({"mcpServers": {"other": {"url": "http://127.0.0.1:23456/mcp"}}})"), 0);
  CHECK_EQ(write(R"({"mcpServers": {"keep": {"url": "http://127.0.0.1:99999/mcp"}}})"), 0);
  CHECK_EQ(write(R"({"mcpServers": {"keep": {"url": 5}}})"), 0);
  CHECK_EQ(write("not json"), 0);
  CHECK_EQ(write(R"({"mcpServers": {"modular-engine": {"url": "http://127.0.0.1:1/mcp"},
                                    "keep": {"url": "http://127.0.0.1:23456/mcp"}}})"), 23456);
  // A project made before the engine was called Keep
  CHECK_EQ(write(R"({"mcpServers": {"modular-engine": {"url": "http://127.0.0.1:23457/mcp"}}})"), 23457);
  CHECK_EQ(McpService::projectPort(folder + "/missing.json"), 0);

  CHECK_EQ(base64Encode("Man"), std::string("TWFu"));
  CHECK_EQ(base64Encode("Ma"), std::string("TWE="));
  CHECK_EQ(base64Encode("M"), std::string("TQ=="));
  CHECK_EQ(base64Encode(""), std::string(""));
}

TEST_CASE(mcp_http_takes_only_local_posts) {
  auto protocol = std::make_shared<McpProtocol>(testProtocol());
  LocalHttpServer server;
  CHECK(server.start(0, [protocol](const LocalHttpServer::Request &request) { return protocol->handleHttp(request); }));
  const int port = server.port();
  CHECK(port > 0);

  int status = 0;
  json answer = rpc(port, {{"jsonrpc", "2.0"}, {"id", 1}, {"method", "ping"}}, &status);
  CHECK_EQ(status, 200);
  CHECK(answer.is_object() && answer.contains("result"));

  rpc(port, {{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}}, &status);
  CHECK_EQ(status, 202);

  // A web page's request (any site could send one to this machine) is refused
  rpc(port, {{"jsonrpc", "2.0"}, {"id", 2}, {"method", "ping"}}, &status, {{"Origin", "https://evil.example"}});
  CHECK_EQ(status, 403);
  rpc(port, {{"jsonrpc", "2.0"}, {"id", 3}, {"method", "ping"}}, &status, {{"Origin", "http://localhost:5173"}});
  CHECK_EQ(status, 200);

  auto get = localHttpRequest(port, "GET", "/mcp", "");
  CHECK(get && get->first == 405);
  auto elsewhere = localHttpRequest(port, "POST", "/other", "{}");
  CHECK(elsewhere && elsewhere->first == 404);
  auto junk = localHttpRequest(port, "POST", "/mcp", "{not json");
  CHECK(junk && junk->first == 400);

  // A big body arrives whole
  const std::string big(300000, 'x');
  auto echoed = rpc(port, {{"jsonrpc", "2.0"},
                           {"id", 4},
                           {"method", "tools/call"},
                           {"params", {{"name", "echo"}, {"arguments", {{"text", big}}}}}});
  CHECK(echoed.is_object() &&
        echoed["result"]["content"][0]["text"].get<std::string>().size() == big.size() + std::string("{\"text\":\"\"}").size());

  // A name that resolves here only by DNS rebinding
  auto rebound = localHttpRaw(port, "POST /mcp HTTP/1.1\r\nHost: evil.example:" + std::to_string(port) +
                                        "\r\nContent-Length: 2\r\n\r\n{}");
  CHECK(rebound && rebound->first == 403);
  // A chunked body, and chunk sizes that would wrap or are not numbers
  const std::string ping = R"({"jsonrpc":"2.0","id":7,"method":"ping"})";
  char size[16];
  std::snprintf(size, sizeof(size), "%zx", ping.size());
  auto chunked = localHttpRaw(port, "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\nTransfer-Encoding: chunked\r\n\r\n" +
                                        std::string(size) + "\r\n" + ping + "\r\n0\r\n\r\n");
  CHECK(chunked && chunked->first == 200);
  auto huge = localHttpRaw(port, "POST /mcp HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n1\r\nx\r\n"
                                 "ffffffffffffffff\r\nx\r\n0\r\n\r\n");
  CHECK(huge && huge->first == 413);
  auto noDigits = localHttpRaw(port, "POST /mcp HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n");
  CHECK(noDigits && noDigits->first == 400);
  auto tooLong = localHttpRaw(port, "POST /mcp HTTP/1.1\r\nContent-Length: 99999999999\r\n\r\n");
  CHECK(tooLong && tooLong->first == 413);
  // A client that connects and says nothing does not hold up the others
  auto idle = localHttpOpen(port, "POST /mcp HTTP/1.1\r\n");
  rpc(port, {{"jsonrpc", "2.0"}, {"id", 8}, {"method", "ping"}}, &status);
  CHECK_EQ(status, 200);
  idle();
  // A parameter of the wrong type is a JSON-RPC error, not a failed request
  answer = rpc(port, {{"jsonrpc", "2.0"}, {"id", 9}, {"method", "initialize"}, {"params", {{"protocolVersion", 5}}}},
               &status);
  CHECK_EQ(status, 200);
  CHECK(answer.is_object() && answer.contains("error"));

  // Another server on a taken port fails, so McpService can try the next one
  LocalHttpServer second;
  CHECK(!second.start(port, [](const LocalHttpServer::Request &) { return LocalHttpServer::Response{}; }));

  server.stop();
  CHECK(!localHttpRequest(port, "POST", "/mcp", "{}").has_value());
}

TEST_CASE(mcp_tools_edit_the_live_engine) {
  CHECK(engine.startMcp(0));
  const int port = engine.mcpPort();
  CHECK(port > 0);

  // The calls block until the engine runs them on a frame: made one after another on another thread, checked here at
  // the end
  auto results = std::make_shared<std::vector<json>>();
  auto calls = std::make_shared<std::future<void>>(std::async(std::launch::async, [port, results] {
    auto push = [&](const std::string &tool, const json &arguments) {
      results->push_back(callTool(port, tool, arguments));
      return results->back();
    };
    json init = rpc(port, {{"jsonrpc", "2.0"}, {"id", 0}, {"method", "tools/list"}});
    results->push_back(init);                                                               // 0
    json created = push("create_entity", {{"name", "McpBox"}, {"position", {1, 2, 3}}});   // 1
    const json id = payload(created).value("id", json(-1));
    push("get_entity", {{"id", id}});                                                       // 2
    push("set_components", {{"id", id}, {"components", {{"Transform", {{"position", {4, 5, 6}}}}}}}); // 3
    push("set_components", {{"id", id}, {"components", {{"NoSuchThing", json::object()}}}});         // 4
    push("run_lua", {{"code", "engine.find('McpBox').position.x"}});                       // 5
    push("run_lua", {{"code", "print('hello from mcp') return 1 + 1, {a = 'b'}"}});       // 6
    push("run_lua", {{"code", "error('boom')"}});                                           // 7
    push("list_entities", {{"name", "mcpbox"}});                                            // 8
    push("screenshot", {{"max_size", 200}});                                                // 9
    push("get_state", json::object());                                                      // 10
    push("delete_entity", {{"id", id}});                                                    // 11
    push("get_entity", {{"id", id}});                                                       // 12
    push("get_log", {{"level", "error"}, {"limit", 5}});                                    // 13
    // Frozen for editing (pause with no test): an edit is an undo step
    push("play_control", {{"action", "pause"}});                                            // 14
    json made = push("create_entity", {{"name", "Undoable"}});                              // 15
    push("get_state", json::object());                                                      // 16
    push("scene", {{"action", "undo"}});                                                    // 17
    // Arguments of the wrong shape are refused and leave no edit half open (later edits are still undo steps)
    push("set_components", {{"id", 0}});                                                    // 18
    push("create_entity", {{"name", 5}});                                                   // 19
    json lit = push("create_entity", {{"name", "Lit"}, {"components", {{"Light", json::object()}}}}); // 20
    const json litId = payload(lit).value("id", json(-1));
    push("set_components", {{"id", litId}, {"components", {{"Light", nullptr}}}});           // 21: removes it
    push("get_entity", {{"id", litId}});                                                    // 22
    // Values JSON cannot hold, and a __tostring that fails, come back as text
    push("run_lua", {{"code", "local t = {} t.self = t "
                              "local bad = setmetatable({}, {__tostring = function() error('no') end}) "
                              "return t, 0/0, math.huge, {[bad] = 1}"}});                   // 23
    push("play_control", {{"action", "resume"}}); // the test's steps only advance while the game runs (24)
    (void)made;
  }));

  steps.until([calls] { return calls->wait_for(std::chrono::seconds(0)) == std::future_status::ready; },
              "the MCP calls to be answered", 600, [=, &engine] {
                auto r = *results; // a copy: [] on a missing key gives null instead of undefined behavior
                CHECK_EQ(r.size(), size_t(25));
                if (r.size() != 25)
                  return;
                CHECK(r[0]["result"]["tools"].size() >= 12);

                json created = payload(r[1]);
                CHECK(!isError(r[1]));
                const Entity id = created.value("id", -1);
                CHECK(id != -1);

                json entity = payload(r[2]);
                CHECK_EQ(entity.value("name", std::string()), std::string("McpBox"));
                CHECK(entity["components"]["Transform"]["position"] == json({1, 2, 3}));

                CHECK(!isError(r[3]));
                json changed = payload(r[3])["components"]["Transform"];
                CHECK(changed["position"] == json({4, 5, 6}));
                CHECK(changed["scale"] == json({1, 1, 1})); // fields left out keep their value

                CHECK(isError(r[4]));

                CHECK(!isError(r[5]));
                CHECK(payload(r[5])["returned"] == json(4));
                json printed = payload(r[6]);
                CHECK(printed["returned"] == json::array({2, {{"a", "b"}}}));
                CHECK(printed.contains("log") &&
                      printed["log"][0]["text"].get<std::string>().find("hello from mcp") != std::string::npos);
                CHECK(isError(r[7]));
                CHECK(payload(r[7]).value("error", std::string()).find("boom") != std::string::npos);

                json listed = payload(r[8]);
                CHECK_EQ(listed.value("matched", 0), 1);
                CHECK(listed["entities"][0]["id"] == json(id));

                CHECK(!isError(r[9]));
                json image = r[9]["content"][0];
                CHECK_EQ(image.value("type", std::string()), std::string("image"));
                CHECK(image.value("data", std::string()).rfind("iVBORw0KGgo", 0) == 0); // the PNG signature

                CHECK_EQ(payload(r[10]).value("playMode", std::string()), std::string("Running"));
                CHECK(payload(r[10]).value("mcpPort", 0) == port);

                CHECK(!isError(r[11]));
                CHECK(!engine.isAlive(id));
                CHECK(isError(r[12]));
                CHECK(payload(r[13]).contains("lines"));

                CHECK(!isError(r[14]));
                CHECK(!isError(r[15]));
                const json state = payload(r[16]);
                CHECK_EQ(state.value("playMode", std::string()), std::string("Editing"));
                CHECK(state.value("canUndo", false));
                CHECK(!isError(r[17]));
                CHECK(isError(r[18]));
                CHECK(isError(r[19]));
                CHECK(!isError(r[20]));
                CHECK(!engine.hasOpenCheckpoint());
                CHECK(!isError(r[21]));
                json lit = payload(r[22]);
                CHECK(lit["components"].is_object() && !lit["components"].contains("Light"));
                json odd = payload(r[23]);
                CHECK(!isError(r[23]));
                CHECK(odd["returned"][0]["self"].is_object()); // the cycle stops at the depth limit
                CHECK(odd["returned"][1] == json("nan"));
                CHECK(odd["returned"][2] == json("inf"));
                CHECK(odd["returned"][3].contains("<unprintable>"));
                CHECK(!isError(r[24]));
              });
  // The undo asked for over MCP took the entity made while editing away
  steps.step(3, [&engine] {
    CHECK_EQ(engine.findEntity("Undoable"), Entity(-1));
    engine.stopMcp();
    CHECK_EQ(engine.mcpPort(), 0);
  });
}
