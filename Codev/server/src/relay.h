#pragma once
#include <httplib.h>

#include "accounts.h"
namespace codev {
class Relay {
  struct Connection {
    Device device;
    string epoch;
    string platform, computerName;
    string ticket;
    std::mutex writer;
    httplib::ws::WebSocket* socket = nullptr;
    void send(const Json& packet);
  };
  using Peer = std::shared_ptr<Connection>;
  Accounts& accounts;
  int frpPort;
  string frpToken;
  std::mutex mutex;
  std::map<string, Peer> peers;
  void announce(const string& user);
  void forward(const Peer& source, const Json& packet);

 public:
  explicit Relay(Accounts& store);
  void serve(httplib::ws::WebSocket& socket);
};
}  // namespace codev
