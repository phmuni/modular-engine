// The MCP's JSON-RPC (see mcpProtocol.h).

#include "systems/mcp/mcpProtocol.h"

#include <algorithm>
#include <array>
#include <cctype>

using json = nlohmann::json;

namespace {
// The versions of the protocol this speaks, newest first: a client asking for one of them gets it, else the newest
constexpr std::array<const char *, 3> kVersions = {"2025-06-18", "2025-03-26", "2024-11-05"};

json error(const json &id, int code, const std::string &message) {
  return json{{"jsonrpc", "2.0"}, {"id", id}, {"error", {{"code", code}, {"message", message}}}};
}

json reply(const json &id, json result) { return json{{"jsonrpc", "2.0"}, {"id", id}, {"result", std::move(result)}}; }
} // namespace

McpProtocol::McpProtocol(std::string name, std::string version, std::string instructions, std::vector<Tool> tools,
                         CallTool call)
    : m_name(std::move(name)), m_version(std::move(version)), m_instructions(std::move(instructions)),
      m_tools(std::move(tools)), m_call(std::move(call)) {}

namespace {
// The host part of "localhost:47621", "127.0.0.1", "[::1]:80", in lowercase
std::string hostName(std::string host) {
  if (!host.empty() && host[0] == '[') {
    const size_t end = host.find(']');
    return end == std::string::npos ? std::string() : host.substr(1, end - 1);
  }
  host = host.substr(0, host.find(':'));
  host = host.substr(0, host.find('/'));
  std::transform(host.begin(), host.end(), host.begin(), [](unsigned char c) { return std::tolower(c); });
  return host;
}
bool isLocalName(const std::string &host) { return host == "localhost" || host == "127.0.0.1" || host == "::1"; }
} // namespace

bool McpProtocol::hostAllowed(const std::string &host) { return host.empty() || isLocalName(hostName(host)); }

bool McpProtocol::originAllowed(const std::string &origin) {
  if (origin.empty() || origin == "null")
    return origin.empty(); // "null" comes from sandboxed pages and files: not a program
  const size_t scheme = origin.find("://");
  if (scheme == std::string::npos)
    return false;
  return isLocalName(hostName(origin.substr(scheme + 3)));
}

LocalHttpServer::Response McpProtocol::handleHttp(const LocalHttpServer::Request &request) const {
  using Response = LocalHttpServer::Response;
  const auto origin = request.headers.find("origin");
  if (origin != request.headers.end() && !originAllowed(origin->second))
    return Response{403, "text/plain", "origin not allowed"};
  // A name that only resolves here by DNS rebinding is not this machine's
  const auto host = request.headers.find("host");
  if (host != request.headers.end() && !hostAllowed(host->second))
    return Response{403, "text/plain", "host not allowed"};
  if (request.path != kPath)
    return Response{404, "text/plain", "the MCP endpoint is " + std::string(kPath)};
  if (request.method == "DELETE")
    return Response{200, "text/plain", ""}; // ending a session: there are none
  if (request.method != "POST")
    return Response{405, "text/plain", "POST JSON-RPC messages here"}; // no server-sent event stream
  json message = json::parse(request.body, nullptr, false);
  if (message.is_discarded())
    return Response{400, "application/json", error(nullptr, -32700, "parse error").dump()};
  std::optional<json> answer = handleMessage(message);
  if (!answer)
    return Response{202, "application/json", ""};
  return Response{200, "application/json", answer->dump(-1, ' ', false, json::error_handler_t::replace)};
}

std::optional<json> McpProtocol::handleMessage(const json &message) const {
  if (message.is_array()) {
    if (message.empty())
      return error(nullptr, -32600, "empty batch");
    json answers = json::array();
    for (const json &one : message) {
      bool notification = false;
      json answer = handleSafely(one, notification);
      if (!notification)
        answers.push_back(std::move(answer));
    }
    if (answers.empty())
      return std::nullopt;
    return answers;
  }
  bool notification = false;
  json answer = handleSafely(message, notification);
  if (notification)
    return std::nullopt;
  return answer;
}

json McpProtocol::handleSafely(const json &message, bool &isNotification) const {
  try {
    return handleOne(message, isNotification);
  } catch (const std::exception &failure) { // a parameter of the wrong type
    return error(message.is_object() ? message.value("id", json()) : json(), -32602,
                 std::string("invalid params: ") + failure.what());
  }
}

json McpProtocol::handleOne(const json &message, bool &isNotification) const {
  if (!message.is_object() || !message.contains("method") || !message["method"].is_string()) {
    // A response from the client (to a request this never makes) or junk
    isNotification = message.is_object() && !message.contains("method") && message.contains("id");
    return error(message.is_object() ? message.value("id", json()) : json(), -32600, "invalid request");
  }
  isNotification = !message.contains("id");
  const json id = message.value("id", json());
  const std::string method = message["method"];
  const json params = message.contains("params") && message["params"].is_object() ? message["params"] : json::object();

  if (method == "initialize") {
    std::string version = kVersions[0];
    const std::string asked = params.value("protocolVersion", std::string());
    if (std::find(kVersions.begin(), kVersions.end(), asked) != kVersions.end())
      version = asked;
    json result = {{"protocolVersion", version},
                   {"capabilities", {{"tools", {{"listChanged", false}}}}},
                   {"serverInfo", {{"name", m_name}, {"version", m_version}}}};
    if (!m_instructions.empty())
      result["instructions"] = m_instructions;
    return reply(id, std::move(result));
  }
  if (method == "ping")
    return reply(id, json::object());
  if (method == "tools/list") {
    json tools = json::array();
    for (const Tool &tool : m_tools)
      tools.push_back({{"name", tool.name}, {"description", tool.description}, {"inputSchema", tool.inputSchema}});
    return reply(id, {{"tools", std::move(tools)}});
  }
  if (method == "tools/call") {
    const std::string name = params.value("name", std::string());
    if (std::none_of(m_tools.begin(), m_tools.end(), [&](const Tool &tool) { return tool.name == name; }))
      return error(id, -32602, "unknown tool: " + name);
    json arguments = params.contains("arguments") && params["arguments"].is_object() ? params["arguments"]
                                                                                    : json::object();
    try {
      return reply(id, m_call(name, arguments));
    } catch (const std::exception &failure) {
      return reply(id, textResult(std::string("the tool failed: ") + failure.what(), true));
    }
  }
  if (method.rfind("notifications/", 0) == 0)
    return json(); // initialized, cancelled...: nothing to do
  return error(id, -32601, "method not found: " + method);
}

json McpProtocol::textResult(const std::string &text, bool isError) {
  return json{{"content", json::array({{{"type", "text"}, {"text", text}}})}, {"isError", isError}};
}

json McpProtocol::imageResult(const std::string &pngBytes, const std::string &caption) {
  json content = json::array();
  content.push_back({{"type", "image"}, {"data", base64Encode(pngBytes)}, {"mimeType", "image/png"}});
  if (!caption.empty())
    content.push_back({{"type", "text"}, {"text", caption}});
  return json{{"content", std::move(content)}, {"isError", false}};
}

std::string base64Encode(const std::string &bytes) {
  static const char *kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve((bytes.size() + 2) / 3 * 4);
  size_t i = 0;
  for (; i + 2 < bytes.size(); i += 3) {
    const uint32_t n = (static_cast<uint8_t>(bytes[i]) << 16) | (static_cast<uint8_t>(bytes[i + 1]) << 8) |
                       static_cast<uint8_t>(bytes[i + 2]);
    out += kAlphabet[(n >> 18) & 63];
    out += kAlphabet[(n >> 12) & 63];
    out += kAlphabet[(n >> 6) & 63];
    out += kAlphabet[n & 63];
  }
  if (i < bytes.size()) {
    uint32_t n = static_cast<uint8_t>(bytes[i]) << 16;
    if (i + 1 < bytes.size())
      n |= static_cast<uint8_t>(bytes[i + 1]) << 8;
    out += kAlphabet[(n >> 18) & 63];
    out += kAlphabet[(n >> 12) & 63];
    out += i + 1 < bytes.size() ? kAlphabet[(n >> 6) & 63] : '=';
    out += '=';
  }
  return out;
}
