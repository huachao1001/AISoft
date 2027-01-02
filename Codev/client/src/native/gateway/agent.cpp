#include "agent.h"
#include "model_access.h"
namespace codev {
namespace {
const std::map<string, string> rights = {
    {"session.list", "read"},   {"session.history", "read"},
    {"turn.subscribe", "read"}, {"turn.start", "run"},
    {"turn.input", "run"},
    {"turn.interrupt", "run"},  {"approval.respond", "approve"},
    {"git.status", "git"},      {"file.list", "files"},
    {"file.read", "files"},     {"model.list", "read"}};

void filterState(Json& state, const Json& grant) {
  if (!state.is_object() || !state.contains("run")) return;
  if (!permitted(grant, "approve")) state.erase("approval");
}
}
void Agent::reply(const Link& link, const string& id, const Json& data,
                  const string& error) {
  Json msg = {{"jsonrpc", "2.0"}, {"id", id}};
  if (error.empty())
    msg["result"] = data;
  else
    msg["error"] = {{"code", -32000}, {"message", error}};
  channel.send(link, msg);
}
void Agent::request(const Link& link, const Json& call) {
  if (!call.contains("method") || call.at("method") == "turn.changed") {
    clientEvent(link, call);
    return;
  }
  string id = call.at("id");
  require(isHex(id, 32) && call.at("jsonrpc") == "2.0");
  try {
    const auto& peer = config.at("peers").at(link.peer);
    string method = call.at("method");
    const auto& params = call.at("params");
    const bool uploads = params.contains("attachments") &&
                         (method == "turn.start" || method == "turn.input");
    require(params.is_object() && encode(params).size() <= (uploads ? 2560 : 128) * 1024);
    {
      Lock guard(mutex);
      auto& ids = seen[link.peer];
      if (ids.epoch != link.remoteEpoch + link.localEpoch) {
        ids.epoch = link.remoteEpoch + link.localEpoch;
        ids.requests.clear();
      }
      require(ids.requests.size() < 65536 && ids.requests.insert(id).second);
    }
    if (method == "model.catalog") {
      reply(link, id, modelCatalog(config, link.peer));
      return;
    }
    require(permitted(peer, "read"));
    if (method == "project.list") {
      reply(link, id,
            {{"projects", peer.at("projects")}, {"rights", peer.at("rights")}});
      return;
    }
    string project = params.at("project");
    require(includes(peer.at("projects"), project) &&
            permitted(peer, rights.at(method)));
    string root = config.at("projects").at(project);
    if (method == "file.list" || method == "file.read") {
      reply(link, id, fileRequest(root, method, params.at("path")));
      return;
    }
    auto ticket = secret(16);
    {
      Lock guard(mutex);
      for (auto i = pending.begin(); i != pending.end();) {
        if (i->second.expires < now())
          i = pending.erase(i);
        else
          ++i;
      }
      require(pending.size() < 64);
      if (method == "turn.subscribe" || method == "turn.start")
        watchers[link.peer] = {link, project, params.value("deltas", false)};
      pending.emplace(ticket, Pending{link, id, now() + 60});
    }
    output({{"type", "call"},
            {"ticket", ticket},
            {"method", method},
            {"params", params},
            {"root", root},
            {"peer", link.peer},
            {"mayApprove", permitted(peer, "approve")}});
    std::clog << link.peer << " " << method << '\n';
  } catch (...) {
    reply(link, id, nullptr, "请求无效、重复或未获授权");
  }
}
void Agent::desktop(const Json& msg) {
  if (msg.at("type") == "client") {
    clientCall(msg);
  } else if (msg.at("type") == "reply") {
    string ticket = msg.at("ticket");
    Pending target;
    {
      Lock guard(mutex);
      auto it = pending.find(ticket);
      if (it == pending.end()) return;
      target = it->second;
      pending.erase(it);
    }
    auto result = msg.at("result");
    filterState(result, config.at("peers").at(target.link.peer));
    reply(target.link, target.id, result, msg.value("error", ""));
  } else if (msg.at("type") == "turn") {
    const auto& snapshot = msg.at("state");
    const auto delta = stream.advance(snapshot);
    std::map<string, Subscription> subscriptions;
    {
      Lock guard(mutex);
      for (auto& [id, watch] : watchers) {
        if (config.at("projects").at(watch.project) != msg.at("root")) continue;
        subscriptions.emplace(id, watch);
        watch.sequence = snapshot.at("seq");
      }
    }
    for (auto& [id, watch] : subscriptions) {
      const bool incremental = watch.deltas && delta.is_object() &&
                               watch.sequence == delta.at("base");
      Json state = incremental ? delta : snapshot;
      state["project"] = watch.project;
      filterState(state, config.at("peers").at(id));
      channel.send(
          watch.link,
          {{"jsonrpc", "2.0"}, {"method", "turn.changed"}, {"params", state}});
    }
  }
}
}  // namespace codev
