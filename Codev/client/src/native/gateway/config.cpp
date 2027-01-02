#include "model_access.h"

#include <filesystem>
#include <fstream>
#include <sstream>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#endif
namespace codev {
namespace fs = std::filesystem;
bool validOrigin(const string& url) {
  if (url.find_first_of("/@?#\\ \t\r\n", url.find("://") + 3) != string::npos)
    return false;
  if (url.rfind("https://", 0) == 0) return url.size() > 8;
  const string prefix = "http://127.0.0.1:";
  return url.rfind(prefix, 0) == 0 && url.size() > prefix.size() &&
         url.find_first_not_of("0123456789", prefix.size()) == string::npos;
}
namespace {
int port(const string& arg) {
  require(arg.size() <= 5 &&
          arg.find_first_not_of("0123456789") == string::npos);
  int value = std::stoi(arg);
  require(value > 0 && value <= 65535);
  return value;
}
}  // namespace
void output(const Json& message) {
  static std::mutex mutex;
  Lock guard(mutex);
  std::cout << encode(message) << std::endl;
}
Json loadConfig(const string& path) {
  std::ifstream in(fs::u8path(path));
  require(bool(in), "cannot open configuration");
  auto config = Json::parse(in);
  string server = config.at("server");
  require(validOrigin(server), "remote server must use HTTPS");
  require(isHex(config.at("id"), 32) && isHex(config.at("token"), 64));
  for (auto& peer : config.at("peers").items()) {
    require(isHex(peer.key(), 32) && isHex(peer.value().at("key"), 64),
            "invalid peer");
  }
  for (auto& item : config.at("projects").items()) {
    auto dir = fs::u8path(item.value().get<string>());
    require(dir.is_absolute() && fs::is_directory(dir),
            "project directory unavailable");
  }
  return config;
}
void saveConfig(const string& path, const Json& config) {
  auto name = fs::u8path(path),
       tmp = fs::u8path(path + "." + secret(6) + ".tmp");
  if (name.has_parent_path()) fs::create_directories(name.parent_path());
#ifndef _WIN32
  umask(0077);
#endif
  std::ofstream out(tmp, std::ios::binary);
  out << config.dump(2) << '\n';
  out.close();
  require(bool(out), "cannot write configuration");
#ifdef _WIN32
  require(MoveFileExW(tmp.c_str(), name.c_str(),
                      MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0);
#else
  fs::rename(tmp, name);
#endif
}
int configure(int argc, char** argv) {
  string op = argv[1], path = argv[2];
  if (op == "login" && argc == 6) {
    require(!fs::exists(fs::u8path(path)), "configuration exists");
    string url = argv[3];
    require(validOrigin(url), "expected HTTPS server origin");
    Json cfg = login(url, {{"user", argv[4]},
                           {"password", readPassword()},
                           {"name", argv[5]},
                           {"kind", "agent"}});
    cfg["server"] = url;
    cfg["projects"] = Json::object();
    cfg["peers"] = Json::object();
    saveConfig(path, cfg);
    std::cout << "Device ID: " << cfg.at("id").get<string>() << std::endl;
    return 0;
  }
  auto cfg = loadConfig(path);
  if (op == "provider" && argc >= 6) {
    auto models = Json::array();
    for (int i = 5; i < argc; ++i) models.push_back(argv[i]);
    cfg["provider"] = modelSource(path, argv[3], models);
    cfg["provider"]["port"] = port(argv[4]);
    saveConfig(path, cfg);
    return 0;
  }
  if (op == "unshare" || op == "disconnect") {
    cfg.erase(op == "unshare" ? "provider" : "consumer");
    for (auto& peer : cfg.at("peers")) {
      if (op == "disconnect") {
        peer.erase("imports");
      } else if (peer.contains("modelSources")) {
        peer.erase("modelSources");
        auto& rights = peer.at("rights");
        rights.erase(std::remove(rights.begin(), rights.end(), "model"), rights.end());
      }
    }
    saveConfig(path, cfg);
    return 0;
  }
  if (op == "project" && argc == 5) {
    auto root = fs::canonical(fs::u8path(argv[4]));
    string id = argv[3];
    require(!id.empty() && id.size() <= 64 && !cfg["projects"].contains(id) &&
            fs::is_directory(root) && root != root.root_path());
    cfg["projects"][id] = root.u8string();
    saveConfig(path, cfg);
    return 0;
  }
  require(argc >= 4);
  string id = argv[3];
  require(isHex(id, 32) && id != cfg["id"], "invalid device id");
  if (op == "pair" && argc == 4) {
    auto& peers = cfg.at("peers");
    require(!peers.contains(id), "already paired");
    peers[id] = {{"key", secret(32)}, {"rights", Json::array()}, {"projects", Json::array()}};
    saveConfig(path, cfg);
    std::cout << peers.at(id).at("key").get<string>() << std::endl;
    return 0;
  }
  if (op == "model-access" && argc == 4) {
    string line;
    require(bool(std::getline(std::cin, line)) && line.size() <= 1024 * 1024);
    configureModels(cfg.at("peers").at(id), path, Json::parse(line));
    saveConfig(path, cfg);
    return 0;
  }
  if (op == "consumer" && argc == 6) {
    require(cfg.at("peers").contains(id), "accept a pairing first");
    auto token = secret(32);
    cfg["consumer"] = {{"port", port(argv[4])},
                       {"visitorPort", port(argv[5])},
                       {"device", id},
                       {"token", token}};
    saveConfig(path, cfg);
    std::cout << "Local base URL: http://127.0.0.1:" << argv[4]
              << "/v1\nLocal token: " << token << std::endl;
    return 0;
  }
  if (op == "revoke") {
    cfg["peers"].erase(id);
    if (cfg.contains("consumer") && cfg.at("consumer").at("device") == id)
      cfg.erase("consumer");
    saveConfig(path, cfg);
    return 0;
  }
  Json projects = Json::array(), rights = Json::array();
  string key;
  if ((op == "grant" && argc >= 5) || (op == "grant-project" && argc == 7)) {
    std::istringstream args(argv[4]);
    string right;
    std::set<string> scope = {"read",  "run", "approve",
                              "files", "git", "model"};
    while (std::getline(args, right, ',')) {
      require(scope.count(right), "unknown permission");
      rights.push_back(right);
    }
    if (op == "grant-project") {
      auto root = fs::canonical(fs::u8path(argv[6]));
      string name = argv[5];
      require(!name.empty() && name.size() <= 128 && fs::is_directory(root) &&
              root != root.root_path());
      auto& known = cfg.at("projects");
      require(!known.contains(name) || known.at(name) == root.u8string(),
              "project name in use");
      known[name] = root.u8string();
    }
    for (int i = 5; i < (op == "grant-project" ? 6 : argc); i++) {
      require(cfg["projects"].contains(argv[i]), "unknown project");
      projects.push_back(argv[i]);
    }
    require(!rights.empty() &&
            (!projects.empty() || includes(rights, "model")));
    require((rights.size() == 1 && includes(rights, "model")) ||
                includes(rights, "read"),
            "chat requires read");
    require(!includes(rights, "approve") || includes(rights, "run"),
            "approve requires run");
    // An existing pairing is bidirectional. Each endpoint chooses its own
    // grants.
    key = cfg.at("peers").contains(id)
              ? cfg.at("peers").at(id).at("key").get<string>()
              : secret(32);
  } else if (op == "accept" && argc == 4) {
    std::cerr << "Pairing key: ";
    std::getline(std::cin, key);
    require(isHex(key, 64), "invalid pairing key");
    if (cfg.at("peers").contains(id) &&
        equal(key, cfg.at("peers").at(id).at("key")))
      return 0;
  } else
    throw std::runtime_error("invalid configuration command");
  auto& target = cfg["peers"][id];
  if (op == "accept") target = Json::object();
  if (op == "grant-project" && permitted(target, "model") && !includes(rights, "model"))
    rights.push_back("model");
  if (op == "grant" && !includes(rights, "model") && target.is_object())
    target.erase("modelSources");
  target["rights"] = rights;
  target["projects"] = projects;
  target["key"] = key;
  saveConfig(path, cfg);
  if (op == "grant" || op == "grant-project") std::cout << key << std::endl;
  return 0;
}
}  // namespace codev
