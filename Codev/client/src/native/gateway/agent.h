#pragma once
#include "turn_stream.h"
namespace codev {
Json fileRequest(const string& root, const string& method, const string& path);
class Agent {
  struct Pending {
    Link link;
    string id;
    int64_t expires;
  };
  const Json& config;
  Channel& channel;
  std::mutex mutex;
  std::map<string, Pending> pending;
  std::map<string, Pending> outgoing;
  string selected;
  void clientCall(const Json& command);
  void clientEvent(const Link& link, const Json& message);
  std::map<string, Subscription> watchers;
  TurnStream stream;
  struct History {
    string epoch;
    std::set<string> requests;
  };
  std::map<string, History> seen;
  void reply(const Link& link, const string& id, const Json& result,
             const string& error = "");

 public:
  Agent(const Json& cfg, Channel& client) : config(cfg), channel(client) {}
  void request(const Link& link, const Json& call);
  void desktop(const Json& event);
};
}  // namespace codev
