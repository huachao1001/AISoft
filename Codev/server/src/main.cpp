#include "relay.h"
using namespace codev;
namespace {
class LoginLimit {
  std::mutex mutex;
  struct Bucket {
    int64_t until = 0;
    int tries = 0;
  };
  std::map<string, Bucket> counts;

 public:
  bool allow(const string& ip) {
    Lock guard(mutex);
    auto time = now();
    if (counts.size() >= 4096) {
      for (auto it = counts.begin(); it != counts.end();) {
        if (it->second.until <= time)
          it = counts.erase(it);
        else
          ++it;
      }
      if (counts.size() >= 4096 && !counts.count(ip)) return false;
    }
    auto& b = counts[ip];
    if (b.until <= time) b = {time + 60, 0};
    return ++b.tries <= 12;
  }
};
}  // namespace
int main(int argc, char** argv) try {
  require(argc >= 4,
          "usage: codev-server add DB USER | list DB USER | revoke DB USER ID "
          "| serve DB PORT ORIGIN [WEB_DIR]");
  string op = argv[1];
  Accounts accounts(argv[2]);
  if (op == "add") {
    accounts.create(argv[3], readPassword());
    return 0;
  }
  if (op == "list") {
    std::cout << accounts.list(argv[3]).dump(2) << std::endl;
    return 0;
  }
  if (op == "revoke" && argc == 5) {
    accounts.revoke(argv[3], argv[4]);
    return 0;
  }
  require(op == "serve" && (argc == 5 || argc == 6));
  string origin = argv[4];
  require(origin.rfind("https://", 0) == 0 ||
              origin.rfind("http://127.0.0.1:", 0) == 0,
          "HTTPS required");
  LoginLimit limit;
  Relay relay(accounts);
  httplib::Server server;
  server.set_payload_max_length(4096);
  server.set_websocket_max_message_length(8 * 1024 * 1024 + 256);
  server.set_websocket_ping_interval(15);
  server.set_websocket_max_missed_pongs(2);
  server.set_write_timeout(10);
  server.new_task_queue = []() { return new httplib::ThreadPool(8, 96); };
  server.set_default_headers(
      {{"Cache-Control", "no-store"},
       {"X-Content-Type-Options", "nosniff"},
       {"Referrer-Policy", "no-referrer"},
       {"Content-Security-Policy",
        "default-src 'self'; object-src 'none'; base-uri 'none'; "
        "frame-ancestors 'none'; form-action 'self'"}});
  auto allowed = [&](const httplib::Request& r) {
    return !r.has_header("Origin") || r.get_header_value("Origin") == origin;
  };
  server.Post(
      "/v1/login", [&](const httplib::Request& r, httplib::Response& res) {
        if (!allowed(r) ||
            r.get_header_value("Content-Type") != "application/json") {
          res.status = 403;
          return;
        }
        // Only the loopback reverse proxy may supply X-Real-IP.
        auto ip = r.has_header("X-Real-IP") ? r.get_header_value("X-Real-IP")
                                            : r.remote_addr;
        if (!limit.allow(ip)) {
          res.status = 429;
          return;
        }
        try {
          auto session = accounts.login(Json::parse(r.body));
          res.set_content(encode(session), "application/json");
        } catch (...) {
          res.status = 401;
        }
      });
  server.Post("/v1/logout",
              [&](const httplib::Request& r, httplib::Response& res) {
                try {
                  auto auth = r.get_header_value("Authorization");
                  require(allowed(r) && auth.rfind("Bearer ", 0) == 0);
                  auto d = accounts.authenticate(auth.substr(7));
                  accounts.revoke(d.user, d.id);
                  res.status = 204;
                } catch (...) {
                  res.status = 401;
                }
              });
  server.WebSocket("/v1/ws", [&](const auto& r, auto& ws) {
    if (allowed(r))
      relay.serve(ws);
    else
      ws.close(httplib::ws::CloseStatus::PolicyViolation);
  });
  if (argc == 6)
    require(server.set_mount_point("/", argv[5]), "missing web directory");
  require(server.listen("127.0.0.1", std::stoi(argv[3])), "listener failed");
} catch (const std::exception& e) {
  std::cerr << e.what() << '\n';
  return 1;
}
