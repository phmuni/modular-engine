#pragma once
// A small HTTP/1.1 server for this machine only (127.0.0.1): what the editor's MCP server listens with. One thread
// accepts connections and answers each on a thread of its own (kMaxConnections at once), one request per connection
// and `Connection: close`; the handler runs on that thread, so it must be thread-safe. No TLS, no keep-alive, bodies up
// to kMaxBody: enough for a local tool talking JSON.

#include <atomic>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <thread>
#include <utility>

class LocalHttpServer {
public:
  static constexpr size_t kMaxBody = 8u << 20;
  static constexpr size_t kMaxConnections = 8; // answered at once (each on its own thread)
  static constexpr int kRequestSeconds = 15;   // for a request to arrive whole, from when it was accepted

  struct Request {
    std::string method;                         // "POST", "GET"...
    std::string path;                           // without the query
    std::map<std::string, std::string> headers; // names in lowercase
    std::string body;
  };
  struct Response {
    int status = 200;
    std::string contentType = "application/json";
    std::string body;
  };
  using Handler = std::function<Response(const Request &)>;

  LocalHttpServer() = default;
  ~LocalHttpServer();
  LocalHttpServer(const LocalHttpServer &) = delete;
  LocalHttpServer &operator=(const LocalHttpServer &) = delete;

  // Listens on 127.0.0.1:`port` (0: any free port); false when the port cannot be had (taken by another program)
  bool start(int port, Handler handler);
  void stop();
  bool running() const { return m_running; }
  int port() const { return m_port; }

private:
  void serve();
  void answer(intptr_t client);

  Handler m_handler;
  std::thread m_thread;
  std::atomic<bool> m_running{false};
  std::atomic<bool> m_stop{false};
  intptr_t m_socket = -1;
  int m_port = 0;
};

// For tests: one request to 127.0.0.1:`port`; the status and the body, nothing when it could not connect
std::optional<std::pair<int, std::string>> localHttpRequest(int port, const std::string &method,
                                                            const std::string &path, const std::string &body,
                                                            const std::map<std::string, std::string> &headers = {});
// For tests: sends `raw` bytes as they are and returns the status and body of the answer (nothing when it could not
// connect or no answer came)
std::optional<std::pair<int, std::string>> localHttpRaw(int port, const std::string &raw);
// For tests: opens a connection, sends `raw` and leaves it open without reading; call the result to close it
std::function<void()> localHttpOpen(int port, const std::string &raw);
