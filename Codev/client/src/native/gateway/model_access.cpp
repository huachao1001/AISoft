#include "model_access.h"

#include <filesystem>
#include <fstream>

namespace codev {
namespace {
Json store(const string& path) {
  std::ifstream in(std::filesystem::u8path(path).parent_path() / "models.json");
  require(bool(in), "models.json unavailable");
  return Json::parse(in).at("providers");
}
const Json& find(const Json& providers, const string& id) {
  for (const auto& p : providers)
    if (p.at("id") == id) return p;
  throw std::runtime_error("unknown provider");
}
void validate(const Json& models) {
  require(models.is_array() && !models.empty() && models.size() <= 256);
  for (const auto& model : models) {
    const auto& name = model.get_ref<const string&>();
    require(!name.empty() && name.size() <= 256 &&
            name.find_first_of("\r\n\t") == string::npos);
  }
}
// Snapshot the approved origin and prefix, never the provider credential.
Json sourceFor(const Json& p, const Json& models) {
  validate(models);
  string base = p.at("base_url");
  const string local = "http://localhost:";
  if (base.rfind(local, 0) == 0)
    base = "http://127.0.0.1:" + base.substr(local.size());
  auto split = base.find('/', base.find("://") + 3);
  auto url = base.substr(0, split);
  string prefix = split == string::npos ? "/v1" : base.substr(split);
  while (!prefix.empty() && prefix.back() == '/') prefix.pop_back();
  require(validOrigin(url) && prefix.find_first_of("?#\r\n") == string::npos,
          "invalid model base URL");
  const auto& list = p.at("models");
  for (const auto& name : models)
    require(std::any_of(list.begin(), list.end(), [&](const Json& m) {
      return m.at("id") == name;
    }), "unknown model");
  return {{"origin", url}, {"prefix", prefix}, {"source", p.at("id")}, {"models", models}};
}
void activate(Json& cfg, const string& peer, const Json& approved,
              const Json& providers, bool legacy) {
  const auto& p = find(providers, approved.at("source"));
  auto live = sourceFor(p, approved.at("models"));
  require(live.at("origin") == approved.at("origin") &&
          live.at("prefix") == approved.at("prefix"), "provider changed");
  const auto id = digest(encode(Json::array({live.at("source"), live.at("origin"),
                                              live.at("prefix")}))).substr(0, 32);
  live["apiKey"] = p.value("api_key", "");
  live["wire"] = p.value("wire_api", "responses") == "chat" ? "chat" : "responses";
  live["name"] = p.value("name", live.at("source").get<string>());
  live["contexts"] = Json::object();
  for (const auto& m : p.at("models")) {
    if (includes(live.at("models"), m.at("id")) && m.contains("context") &&
        m.at("context").is_number_unsigned())
      live["contexts"][m.at("id").get<string>()] = m.at("context");
  }
  live["legacy"] = legacy;
  cfg["exports"][peer][id] = live;
}
}  // namespace

Json modelSource(const string& path, const string& source, const Json& models) {
  return sourceFor(find(store(path), source), models);
}

void configureModels(Json& peer, const string& path, const Json& selection) {
  require(selection.is_object() && (selection.contains("imports") || selection.contains("shares")));
  if (selection.contains("imports")) {
    const auto& imports = selection.at("imports");
    require(imports.is_object() && imports.size() <= 32);
    for (const auto& item : imports.items()) {
      require(isHex(item.key(), 32));
      validate(item.value());
    }
    peer["imports"] = imports;
  }
  if (!selection.contains("shares")) return;
  const auto& shares = selection.at("shares");
  require(shares.is_object() && shares.size() <= 32);
  auto sources = Json::array();
  if (!shares.empty()) {
    const auto providers = store(path);
    for (const auto& item : shares.items())
      sources.push_back(sourceFor(find(providers, item.key()), item.value()));
  }
  auto& rights = peer.at("rights");
  rights.erase(std::remove(rights.begin(), rights.end(), "model"), rights.end());
  if (!sources.empty()) rights.push_back("model");
  peer["modelSources"] = sources;
}

void loadModels(Json& cfg, const string& path) {
  cfg["exports"] = Json::object();
  cfg["modelAccess"] = Json::object();
  Json providers;
  auto load = [&](const string& id, const Json& src, bool legacy) {
    try {
      if (providers.is_null()) providers = store(path);
      activate(cfg, id, src, providers, legacy);
    } catch (...) {
      // A removed model or changed URL must not take down unrelated projects.
      cfg["modelAccess"][id]["invalid"] = true;
    }
  };
  for (auto& item : cfg.at("peers").items()) {
    const auto& peer = item.value();
    const auto& id = item.key();
    auto& access = cfg["modelAccess"][id];
    access = {{"shares", Json::object()}, {"imports", peer.value("imports", Json::object())}};
    if (!permitted(peer, "model")) continue;
    auto add = [&](const Json& src, bool legacy) {
      access["shares"][src.at("source").get<string>()] = src.at("models");
      load(id, src, legacy);
    };
    if (peer.contains("modelSources")) {
      for (const auto& src : peer.at("modelSources")) add(src, false);
    } else if (cfg.contains("provider")) {
      add(cfg.at("provider"), true);
    }
  }
}

Json modelCatalog(const Json& cfg, const string& peer) {
  auto list = Json::array();
  const auto& shares = cfg.at("exports");
  if (shares.contains(peer))
    for (const auto& item : shares.at(peer).items()) {
      const auto& p = item.value();
      list.push_back({{"id", item.key()}, {"name", p.at("name")},
                      {"wire", p.at("wire")}, {"models", p.at("models")},
                      {"contexts", p.at("contexts")}});
    }
  return list;
}
}  // namespace codev
