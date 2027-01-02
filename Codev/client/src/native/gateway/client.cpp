#include "agent.h"
namespace codev {
// Only a locally issued call may create a pending desktop response.
// Do not route a peer's arbitrary JSON back into the host's control pipe.
void Agent::clientCall(const Json& cmd) {
  string peer = cmd.at("peer"), method = cmd.at("method"),
         ticket = cmd.at("ticket");
  try {
    auto connection = channel.link(peer);
    auto id = secret(16);
    {
      Lock guard(mutex);
      for (auto it = outgoing.begin(); it != outgoing.end();) {
        if (it->second.expires <= now())
          it = outgoing.erase(it);
        else
          ++it;
      }
      require(outgoing.size() < 64);
      // Project discovery can be outstanding on multiple devices. Only a
      // subscription selects the source of unsolicited task updates.
      if (method == "turn.subscribe" || method == "turn.start") selected = peer;
      outgoing.emplace(id, Pending{connection, ticket, now() + 30});
    }
    channel.send(connection, {{"jsonrpc", "2.0"},
                              {"id", id},
                              {"method", method},
                              {"params", cmd.at("params")}});
  } catch (...) {
    output({{"type", "response"},
            {"ticket", ticket},
            {"error", "设备未连接或未配对"}});
  }
}
void Agent::clientEvent(const Link& link, const Json& message) {
  Lock guard(mutex);
  if (message.at("jsonrpc") != "2.0") return;
  if (message.value("method", "") == "turn.changed") {
    if (selected != link.peer) return;
    output({{"type", "update"},
            {"peer", link.peer},
            {"epoch", link.remoteEpoch},
            {"state", message.at("params")}});
    return;
  }
  auto it = outgoing.find(message.at("id").get<string>());
  if (it == outgoing.end() || it->second.link.peer != link.peer ||
      it->second.link.remoteEpoch != link.remoteEpoch ||
      it->second.link.localEpoch != link.localEpoch)
    return;
  auto pending = it->second;
  outgoing.erase(it);
  Json result = {{"type", "response"}, {"ticket", pending.id},
                 {"peer", link.peer}, {"epoch", link.remoteEpoch}};
  if (message.contains("error"))
    result["error"] = "请求未获授权或设备繁忙";
  else
    result["result"] = message.at("result");
  output(result);
}
}  // namespace codev
