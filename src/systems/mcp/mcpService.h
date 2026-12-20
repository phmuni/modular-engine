#pragma once
// The editor's MCP server: lets an AI assistant look at and change the running engine (entities, components, Lua,
// screenshots, Play/Stop, scenes, the log) at http://127.0.0.1:<port>/mcp. Started by the engine in development builds
// (Engine::startMcp; never in a game exported for players, nor in --deterministic runs, nor with --no-mcp).
// Requests arrive on the server's thread and wait there; their tools run on the engine's thread, in pump() at the start
// of a frame (a screenshot finishes in afterDraw(), once the frame is drawn).

#include "systems/mcp/localHttpServer.h"
#include "systems/mcp/mcpProtocol.h"
#include <atomic>
#include <deque>
#include <future>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <string>

class Engine;

class McpService {
public:
  static constexpr int kDefaultPort = 47621;
  static constexpr int kPortsTried = 10; // the default port and the next ones, when taken (another engine open)
  static constexpr int kWaitSeconds = 60;

  // The project's own port: the one its .mcp.json (beside bin/, what Claude Code reads; the launcher picks it per
  // project so two editors open at once never answer for each other's project) gives the "modular-engine" server. 0:
  // no such file or entry (the engine's own repository, older projects): kDefaultPort, or the next free one.
  static int projectPort(const std::string &mcpJsonPath);

  explicit McpService(Engine &engine);
  ~McpService();

  // `port` 0: any free port. Otherwise that one, or, with `tryNext`, one of the next kPortsTried - 1 when it is taken.
  bool start(int port, bool tryNext = true);
  void stop();
  bool running() const { return m_server.running(); }
  int port() const { return m_server.port(); }

  void pump();      // runs the tools asked for since the last frame
  void afterDraw(); // finishes screenshots (the frame is drawn, not yet shown)

  // A tool call as the HTTP thread makes it: waits for the engine to run it (tests call it from another thread too)
  nlohmann::json call(const std::string &tool, const nlohmann::json &arguments);

private:
  struct Job {
    std::string tool;
    nlohmann::json arguments;
    std::promise<nlohmann::json> result;
    std::atomic<bool> abandoned{false}; // the caller stopped waiting: never run it late
  };

  nlohmann::json run(const std::string &tool, const nlohmann::json &arguments, std::shared_ptr<Job> job);

  nlohmann::json getState();
  nlohmann::json listEntities(const nlohmann::json &arguments);
  nlohmann::json getEntity(const nlohmann::json &arguments);
  nlohmann::json setComponents(const nlohmann::json &arguments);
  nlohmann::json createEntity(const nlohmann::json &arguments);
  nlohmann::json deleteEntity(const nlohmann::json &arguments);
  nlohmann::json select(const nlohmann::json &arguments);
  nlohmann::json runLua(const nlohmann::json &arguments);
  nlohmann::json playControl(const nlohmann::json &arguments);
  nlohmann::json scene(const nlohmann::json &arguments);
  nlohmann::json getLog(const nlohmann::json &arguments);
  nlohmann::json screenshot(const nlohmann::json &arguments);

  Engine &m_engine;
  LocalHttpServer m_server;
  std::unique_ptr<McpProtocol> m_protocol;
  std::mutex m_mutex;
  std::deque<std::shared_ptr<Job>> m_jobs;
  std::deque<std::shared_ptr<Job>> m_screenshots; // waiting for the frame to be drawn
  bool m_stopping = false;
};
