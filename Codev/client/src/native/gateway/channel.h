#pragma once
#include <functional>

#include "config.h"
namespace codev {
struct Link {
  string self, peer, localEpoch, remoteEpoch, key;
  string outgoing(const Json& data) const {
    return seal(key, address(self, peer, localEpoch, remoteEpoch), data);
  }
  Json incoming(const string& box) const {
    return openBox(key, address(peer, self, remoteEpoch, localEpoch), box);
  }
};
class Channel {
  const Json& config;
  std::mutex mutex;
  std::map<string, string> epochs;
  std::function<bool(const string&)> write;

 public:
  explicit Channel(const Json& cfg) : config(cfg) {}
  Link link(const string& peer);
  void send(const Link& link, const Json& data);
  void run(std::function<void(const Link&, const Json&)> receive);
};
void startModels(Json& cfg, Channel& channel);
}  // namespace codev
