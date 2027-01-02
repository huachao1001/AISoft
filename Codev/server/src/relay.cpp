#include "relay.h"
extern "C" int CodevStartServer(const char*, const char*, int);
extern "C" void CodevGrant(const char*, const char*);
namespace codev {
Relay::Relay(Accounts& store) : accounts(store), frpPort(0) {
  if (const auto port = std::getenv("CODEV_FRP_PORT"))
    frpPort = std::stoi(port);
  if (!frpPort) return;
  require(frpPort > 0 && frpPort <= 65535);
  frpToken = secret(32);
  auto bind = std::getenv("CODEV_FRP_BIND");
  require(CodevStartServer(bind ? bind : "127.0.0.1", frpToken.c_str(),
                           frpPort) == 0,
          "embedded frps failed to start");
}
void Relay::Connection::send(const Json& packet) {
  Lock guard(writer);
  if (socket) socket->send(encode(packet));
}
void Relay::announce(const string& user) {
  auto list = accounts.list(user);
  std::vector<Peer> targets;
  {
    Lock guard(mutex);
    for (auto& d : list) {
      auto it = peers.find(d["id"].get<string>());
      if (it == peers.end()) continue;
      d["epoch"] = it->second->epoch;
      if (!it->second->platform.empty()) d["platform"] = it->second->platform;
      if (!it->second->computerName.empty()) d["computerName"] = it->second->computerName;
      targets.push_back(it->second);
    }
  }
  for (auto& target : targets)
    target->send(
        {{"type", "devices"}, {"self", target->device.id}, {"devices", list}});
}
void Relay::forward(const Peer& source, const Json& packet) {
  string to = packet.at("to"), box = packet.at("box");
  require(isHex(to, 32) && to != source->device.id &&
          box.size() <= 8 * 1024 * 1024);
  Peer target;
  {
    Lock guard(mutex);
    auto it = peers.find(to);
    if (it != peers.end() && it->second->device.user == source->device.user)
      target = it->second;
  }
  if (!target) {
    source->send({{"type", "unavailable"}, {"id", to}});
    return;
  }
  target->send({{"type", "packet"}, {"from", source->device.id}, {"box", box}});
}
void Relay::serve(httplib::ws::WebSocket& socket) {
  auto me = std::make_shared<Connection>();
  bool registered = false;
  try {
    string msg;
    socket.set_read_timeout(5);
    require(socket.read(msg) == httplib::ws::Text && msg.size() <= 512);
    auto auth = Json::parse(msg);
    string token = auth.at("token");
    me->device = accounts.authenticate(token);
    me->epoch = auth.at("epoch");
    require(isHex(me->epoch, 32));
    // Optional, untrusted display metadata lives only for this connection.
    const auto os = auth.value("platform", "");
    if (os == "windows" || os == "macos" || os == "linux" ||
        os == "android" || os == "ios" || os == "chromeos")
      me->platform = os;
    if (me->device.kind == "agent") {
      const auto name = auth.value("computerName", "");
      if (name.size() <= 255 &&
          std::none_of(name.begin(), name.end(),
                       [](unsigned char c) { return c < 32 || c == 127; }))
        me->computerName = name;
    }
    me->socket = &socket;
    {
      Lock guard(mutex);
      require(peers.emplace(me->device.id, me).second, "already connected");
      registered = true;
    }
    std::clog << "online " << me->device.id << std::endl;
    if (frpPort && me->device.kind == "agent") {
      me->ticket = secret(32);
      CodevGrant(me->ticket.c_str(), me->device.id.c_str());
      me->send({{"type", "transport"},
                {"port", frpPort},
                {"token", frpToken},
                {"ticket", me->ticket}});
    }
    announce(me->device.user);
    socket.set_read_timeout(2);
    while (true) {
      auto type = socket.read(msg);
      if (type == httplib::ws::Fail) break;
      accounts.authenticate(token);
      if (type == httplib::ws::Timeout) continue;
      require(type == httplib::ws::Text);
      forward(me, Json::parse(msg));
    }
  } catch (...) {
    socket.close(httplib::ws::CloseStatus::PolicyViolation,
                 "authorization or protocol error");
  }
  if (!registered) return;
  if (!me->ticket.empty()) CodevGrant(me->ticket.c_str(), "");
  {
    Lock guard(mutex);
    peers.erase(me->device.id);
  }
  {
    Lock guard(me->writer);
    me->socket = nullptr;
  }
  std::clog << "offline " << me->device.id << std::endl;
  announce(me->device.user);
}
}  // namespace codev
