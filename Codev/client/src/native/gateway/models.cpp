#include <httplib.h>
#include <openssl/evp.h>

#include <thread>

#include "channel.h"

namespace codev {
namespace {
using Ws = httplib::ws::WebSocket;
using Visitor = httplib::ws::WebSocketClient;
// Each upstream response chunk may end mid UTF-8 character.
string base64(const char* data, size_t n) {
  string out(4 * ((n + 2) / 3) + 1, '\0');
  out.resize(EVP_EncodeBlock(reinterpret_cast<unsigned char*>(out.data()),
                             reinterpret_cast<const unsigned char*>(data),
                             int(n)));
  return out;
}
string decode64(const string& data) {
  require(!data.empty() && data.size() % 4 == 0);
  string bytes(data.size(), '\0');
  auto n = EVP_DecodeBlock(reinterpret_cast<unsigned char*>(bytes.data()),
                           reinterpret_cast<const unsigned char*>(data.data()),
                           int(data.size()));
  require(n >= 3);
  bytes.resize(n - (data.back() == '=') - (data[data.size() - 2] == '='));
  return bytes;
}
bool live(Channel& channel, const Link& original) {
  try {
    auto link = channel.link(original.peer);
    return link.remoteEpoch == original.remoteEpoch &&
           link.localEpoch == original.localEpoch;
  } catch (...) {
    return false;
  }
}
void provide(const Json& cfg, Channel& channel, Ws& ws) {
  ws.set_read_timeout(10);
  string frame;
  require(ws.read(frame) == httplib::ws::Text && isHex(frame, 32));
  require(permitted(cfg.at("peers").at(frame), "model"));
  auto connection = channel.link(frame);
  auto challenge = secret(16);
  require(ws.send(connection.outgoing({{"challenge", challenge}})));
  require(ws.read(frame) == httplib::ws::Text);
  auto request = connection.incoming(frame);
  require(request.at("challenge") == challenge && live(channel, connection));
  const auto& sources = cfg.at("exports").at(connection.peer);
  const auto source = request.value("source", "");
  if (source.empty()) require(sources.size() == 1 && sources.begin()->at("legacy") == true);
  const auto& provider = source.empty() ? *sources.begin() : sources.at(source);
  string path = request.at("path");
  int seq = 0;
  auto send = [&](Json item) {
    item["challenge"] = challenge;
    item["seq"] = ++seq;
    return live(channel, connection) && ws.send(connection.outgoing(item));
  };
  auto body = [&](const string& data, int code) {
    send({{"status", code}, {"stream", false}});
    send({{"chunk", base64(data.data(), data.size())}});
    send({{"done", true}});
  };
  if (path == "/v1/models") {
    Json list = Json::array();
    for (auto& model : provider.at("models"))
      list.push_back({{"object", "model"}, {"id", model}});
    body(encode({{"object", "list"}, {"data", list}}), 200);
    return;
  }
  require(path == "/v1/responses" || path == "/v1/chat/completions");
  const auto& input = request.at("body");
  if (!includes(provider.at("models"), input.at("model"))) {
    body(R"({"error":{"message":"model not shared"}})", 403);
    return;
  }
  // Never accept an upstream URL, credentials or headers from the visitor.
  httplib::Client client(provider.at("origin").get<string>());
  client.set_read_timeout(180);
  client.set_follow_location(false);
  httplib::Request req;
  req.method = "POST";
  req.path = provider.value("prefix", "/v1") + path.substr(3);
  req.set_header("Content-Type", "application/json");
  string key = provider.value("apiKey", "");
  if (!key.empty()) req.set_header("Authorization", "Bearer " + key);
  req.body = encode(input);
  bool started = false;
  req.response_handler = [&](const httplib::Response& res) {
    if (res.status != 200) return false;
    started = true;
    return send({{"status", 200},
                 {"stream", res.get_header_value("Content-Type")
                                    .find("text/event-stream") == 0}});
  };
  req.content_receiver = [&](const char* data, size_t n, size_t, size_t) {
    return n == 0 || send({{"chunk", base64(data, n)}});
  };
  auto response = client.send(req);
  if (!started)
    body(R"({"error":{"message":"upstream rejected request"}})", 502);
  else if (response)
    send({{"done", true}});
}
void consume(const Json& consumer, Channel& channel,
             const httplib::Request& req, httplib::Response& res) {
  if (req.has_header("Origin") ||
      !equal(req.get_header_value("Authorization"),
             "Bearer " + consumer.at("token").get<string>())) {
    res.status = 401;
    return;
  }
  auto link = channel.link(consumer.at("device"));
  auto visitor = std::make_shared<Visitor>(
      "ws://127.0.0.1:" +
      std::to_string(consumer.at("visitorPort").get<int>()) + "/model");
  // A revoked visitor may still have a local XTCP socket with no active peer.
  // Bound tunnel setup independently from the model's first-token timeout.
  visitor->set_connection_timeout(5);
  visitor->set_read_timeout(6);
  string raw;
  require(visitor->connect() && visitor->send(link.self) &&
          visitor->read(raw) == httplib::ws::Text);
  string challenge = link.incoming(raw).at("challenge");
  require(isHex(challenge, 32));
  visitor->set_read_timeout(185);
  Json data = {{"challenge", challenge}, {"path", req.path}};
  if (consumer.contains("source")) data["source"] = consumer.at("source");
  if (req.method == "POST") {
    data["body"] = Json::parse(req.body);
    if (consumer.contains("models") &&
        !includes(consumer.at("models"), data.at("body").at("model"))) {
      res.status = 403;
      return;
    }
  }
  require(visitor->send(link.outgoing(data)));
  auto next = [visitor, challenge, link, &channel, seq = 0]() mutable {
    string raw;
    require(visitor->read(raw) == httplib::ws::Text && live(channel, link));
    auto msg = link.incoming(raw);
    require(msg.at("challenge") == challenge && msg.at("seq") == ++seq);
    return msg;
  };
  auto head = next();
  res.status = head.at("status");
  res.set_header("Cache-Control", "no-store");
  res.set_chunked_content_provider(
      head.at("stream").get<bool>() ? "text/event-stream" : "application/json",
      [next](size_t, httplib::DataSink& sink) mutable {
        try {
          auto frame = next();
          if (frame.value("done", false)) {
            sink.done();
            return true;
          }
          auto bytes = decode64(frame.at("chunk"));
          return sink.write(bytes.data(), bytes.size());
        } catch (...) {
          return false;
        }
      });
}
int listen(const std::shared_ptr<httplib::Server>& server, int port = 0) {
  if (port == 0)
    port = server->bind_to_any_port("127.0.0.1");
  else
    require(port > 0 && port < 65536 && server->bind_to_port("127.0.0.1", port),
            "loopback port busy");
  require(port > 0);
  std::thread([server] { server->listen_after_bind(); }).detach();
  return port;
}

// One loopback API for all imported sources. Tokens and routes are generated
// here, never supplied by a remote client or stored in the chat model file.
int localApi(const Json& routes, Channel& channel, int port = 0) {
  auto server = std::make_shared<httplib::Server>();
  server->set_payload_max_length(3 * 1024 * 1024);
  auto handle = [routes, &channel](const auto& req, auto& res) {
    const auto auth = req.get_header_value("Authorization");
    res.status = 401;
    for (const auto& c : routes) {
      if (!equal(auth, "Bearer " + c.at("token").template get<string>())) continue;
      try {
        consume(c, channel, req, res);
      } catch (...) {
        res.status = 502;
      }
      return;
    }
  };
  server->Get("/v1/models", handle);
  server->Post("/v1/responses", handle);
  server->Post("/v1/chat/completions", handle);
  return listen(server, port);
}
}  // namespace

void startModels(Json& cfg, Channel& channel) {
  if (!cfg.at("exports").empty()) {
    auto server = std::make_shared<httplib::Server>();
    server->new_task_queue = []() { return new httplib::ThreadPool(2, 8, 16); };
    server->WebSocket("/model", [&](const auto&, Ws& ws) {
      try {
        provide(cfg, channel, ws);
      } catch (...) {
        ws.close(httplib::ws::CloseStatus::PolicyViolation);
      }
    });
    cfg["providerPort"] = listen(server, cfg.contains("provider")
        ? cfg.at("provider").at("port").get<int>() : 0);
  }
  auto& visitors = cfg["visitors"] = Json::object();
  if (cfg.contains("consumer")) {
    const auto& c = cfg.at("consumer");
    require(isHex(c.at("token"), 64) && isHex(c.at("device"), 32));
    visitors[c.at("device").get<string>()] = c.at("visitorPort");
    localApi(Json::array({c}), channel, c.at("port"));
  }
  auto routes = Json::array();
  std::vector<std::shared_ptr<httplib::Server>> reservations;
  for (auto& item : cfg.at("modelAccess").items()) {
    auto& a = item.value();
    if (a.at("imports").empty()) continue;
    const auto& id = item.key();
    if (!visitors.contains(id)) {
      auto probe = std::make_shared<httplib::Server>();
      int port = probe->bind_to_any_port("127.0.0.1");
      require(port > 0);
      visitors[id] = port;
      reservations.push_back(probe);
    }
    for (const auto& src : a.at("imports").items()) {
      const auto token = secret(32);
      a["tokens"][src.key()] = token;
      routes.push_back({{"token", token}, {"source", src.key()}, {"device", id},
                        {"visitorPort", visitors.at(id)}, {"models", src.value()}});
    }
  }
  if (!routes.empty()) {
    int port = localApi(routes, channel);
    for (auto& a : cfg.at("modelAccess"))
      if (a.contains("tokens")) a["port"] = port;
  }
  for (const auto& probe : reservations) probe->stop();
}
}  // namespace codev
