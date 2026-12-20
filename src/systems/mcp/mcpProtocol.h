#pragma once
// The Model Context Protocol over HTTP (the "Streamable HTTP" transport, answering with plain JSON): what lets an AI
// assistant (Claude Code, Cursor, VS Code...) list the editor's tools and call them. JSON-RPC 2.0: initialize, ping,
// tools/list and tools/call; notifications are accepted and answered with 202. No sessions, no server-sent events.
// Pure: it knows nothing of the engine, the tools are given to it (McpService runs them on the engine's thread).

#include "systems/mcp/localHttpServer.h"
#include <functional>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <vector>

class McpProtocol {
public:
  struct Tool {
    std::string name;
    std::string description;
    nlohmann::json inputSchema; // a JSON Schema object
  };
  // Runs a tool: the "result" of tools/call ({content: [...], isError}). Called on the HTTP thread, may block.
  using CallTool = std::function<nlohmann::json(const std::string &name, const nlohmann::json &arguments)>;

  McpProtocol(std::string name, std::string version, std::string instructions, std::vector<Tool> tools,
              CallTool call);

  // One HTTP request to the endpoint (POST /mcp)
  LocalHttpServer::Response handleHttp(const LocalHttpServer::Request &request) const;
  // One JSON-RPC message or batch; nothing for notifications (and for a batch of only those)
  std::optional<nlohmann::json> handleMessage(const nlohmann::json &message) const;

  // A page on any site could post to a server on this machine: only requests with no Origin (programs) or a local one
  // are taken
  static bool originAllowed(const std::string &origin);
  // The Host header names this machine (localhost, 127.0.0.1, [::1], any port): a request to another name that resolves
  // here (DNS rebinding) is refused
  static bool hostAllowed(const std::string &host);

  // Tool results
  static nlohmann::json textResult(const std::string &text, bool isError = false);
  static nlohmann::json imageResult(const std::string &pngBytes, const std::string &caption);

  static constexpr const char *kPath = "/mcp";

private:
  nlohmann::json handleOne(const nlohmann::json &message, bool &isNotification) const;
  nlohmann::json handleSafely(const nlohmann::json &message, bool &isNotification) const;

  std::string m_name, m_version, m_instructions;
  std::vector<Tool> m_tools;
  CallTool m_call;
};

std::string base64Encode(const std::string &bytes);
