#include "channel.h"

#include <httplib.h>

#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif
extern "C" int CodevStartClient(const char*);
extern "C" void CodevStopClient();
namespace codev {
namespace {
// Refresh display information on every connection. Identity is still
// established exclusively by the server token and the paired device key.
Json presence(const Json& token, const string& epoch) {
  Json hello = {{"token", token}, {"epoch", epoch}};
#ifdef _WIN32
  hello["platform"] = "windows";
  wchar_t name[MAX_COMPUTERNAME_LENGTH + 1]{};
  DWORD length = MAX_COMPUTERNAME_LENGTH + 1;
  if (GetComputerNameW(name, &length)) {
    char utf8[4 * MAX_COMPUTERNAME_LENGTH + 1]{};
    if (WideCharToMultiByte(CP_UTF8, 0, name, -1, utf8, sizeof(utf8),
                            nullptr, nullptr))
      hello["computerName"] = utf8;
  }
#else
#if defined(__APPLE__)
  hello["platform"] = "macos";
#elif defined(__linux__)
  hello["platform"] = "linux";
#endif
  char name[256]{};
  if (gethostname(name, sizeof(name) - 1) == 0)
    hello["computerName"] = name;
#endif
  return hello;
}

void attachFrp(const Json& config, const Json& transport) {
  string id = config.at("id");
  auto& grants = config.at("peers");
  Json options = {{"server", config.at("server")},
                  {"token", transport.at("token")},
                  {"port", transport.at("port")},
                  {"ticket", transport.at("ticket")},
                  {"relayOnly", config.value("relayOnly", false)},
                  {"directOnly", config.value("directOnly", false)},
                  {"stun", config.value("stun", "")}};
  auto route = [&](const string& peer, int port, bool serving) {
    string name = "cv-" + (serving ? id : peer) + "-" + (serving ? peer : id);
    auto key = grants.at(peer).at("key").get<string>();
    return Json{{"name", name},
                {"secret", digest("codev/frp/" + name + "/" + key)},
                {"port", port}};
  };
  for (const auto& peer : config.at("exports").items())
    options["providers"].push_back(route(peer.key(), config.at("providerPort"), true));
  for (const auto& visitor : config.at("visitors").items())
    options["visitors"].push_back(route(visitor.key(), visitor.value(), false));
  if (options.contains("providers") || options.contains("visitors"))
    require(CodevStartClient(encode(options).c_str()) == 0,
            "embedded frpc failed to start");
}
}  // namespace
Json login(const string& server, const Json& params) {
  httplib::Client client(server);
  auto result = client.Post("/v1/login", encode(params), "application/json");
  require(result && result->status == 200, "login failed");
  return Json::parse(result->body);
}
Link Channel::link(const string& peer) {
  Lock guard(mutex);
  const string me = config.at("id");
  require(epochs.count(me) && epochs.count(peer), "device offline");
  return {me, peer, epochs.at(me), epochs.at(peer),
          config.at("peers").at(peer).at("key")};
}
void Channel::send(const Link& link, const Json& data) {
  auto box = link.outgoing(data);
  Lock guard(mutex);
  if (write && epochs.count(link.self) && epochs.count(link.peer) &&
      epochs.at(link.self) == link.localEpoch &&
      epochs.at(link.peer) == link.remoteEpoch)
    write(encode({{"to", link.peer}, {"box", box}}));
}
void Channel::run(std::function<void(const Link&, const Json&)> receive) {
  string url = config.at("server");
  url.replace(0, 4, "ws");
  while (true) {
    try {
      auto ws = std::make_shared<httplib::ws::WebSocketClient>(url + "/v1/ws");
      ws->set_websocket_ping_interval(15);
      ws->set_websocket_max_missed_pongs(2);
      ws->set_write_timeout(10);
      auto epoch = secret(16);
      require(ws->connect() && ws->send(encode(presence(config.at("token"), epoch))));
      string raw;
      bool transport = false;
      while (ws->read(raw) == httplib::ws::Text) {
        auto frame = Json::parse(raw);
        if (frame.at("type") == "transport") {
          attachFrp(config, frame);
          transport = true;
        } else if (frame.at("type") == "devices") {
          std::map<string, string> fresh;
          for (auto& d : frame.at("devices"))
            if (d.contains("epoch")) fresh.emplace(d.at("id"), d.at("epoch"));
          require(fresh.at(config.at("id").get<string>()) == epoch);
          {
            Lock guard(mutex);
            epochs.swap(fresh);
            write = [ws](const string& msg) { return ws->send(msg); };
          }
          auto devices = frame.at("devices");
          for (auto& d : devices)
            d["paired"] = config.at("peers").contains(d.at("id").get<string>());
          output({{"type", "status"}, {"online", true}, {"devices", devices},
                  {"transport", transport}, {"modelAccess", config.at("modelAccess")}});
        } else if (frame.at("type") == "packet") {
          try {
            auto sender = link(frame.at("from"));
            receive(sender, sender.incoming(frame.at("box")));
          } catch (
              ...) { /* Reject unknown devices and unauthenticated frames. */
          }
        }
      }
    } catch (...) {
      std::clog << "Codev connection lost or configuration invalid\n";
    }
    {
      Lock guard(mutex);
      write = nullptr;
      epochs.clear();
    }
    CodevStopClient();
    output({{"type", "status"}, {"online", false}});
    std::this_thread::sleep_for(std::chrono::seconds(4));
  }
}
}  // namespace codev
