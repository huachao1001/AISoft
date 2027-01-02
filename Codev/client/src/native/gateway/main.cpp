#include <filesystem>
#include <fstream>
#include <thread>

#include "agent.h"
#include "model_access.h"
#ifdef _WIN32
#include <windows.h>

#include <shellapi.h>
#endif
int main(int argc, char** argv) try {
  using namespace codev;
#ifdef _WIN32
  SetConsoleOutputCP(CP_UTF8);
  SetConsoleCP(CP_UTF8);
  auto wide = CommandLineToArgvW(GetCommandLineW(), &argc);
  require(wide != nullptr);
  std::vector<string> utf8;
  std::vector<char*> pointers;
  for (int i = 0; i < argc; i++)
    utf8.push_back(std::filesystem::path(wide[i]).u8string());
  LocalFree(wide);
  for (auto& arg : utf8) pointers.push_back(arg.data());
  argv = pointers.data();
#endif
  require(argc >= 3,
          "usage: codev-gateway "
          "login|project|pair|model-access|grant|accept|revoke|provider|consumer|unshare|"
          "disconnect|run CONFIG ...");
  if (string(argv[1]) != "run") return configure(argc, argv);
  auto path = std::filesystem::u8path(argv[2]);
  auto stamp = std::filesystem::last_write_time(path);
  auto config = loadConfig(argv[2]);
  loadModels(config, argv[2]);
  output({{"type", "identity"},
          {"server", config.at("server")},
          {"id", config.at("id")}});
  // Fail closed on changed or removed grants. The desktop reloads the file.
  auto models = path.parent_path() / "models.json";
  std::error_code ignored;
  auto modelStamp = std::filesystem::last_write_time(models, ignored);
  std::thread([path, stamp, models, modelStamp, exports = config.at("exports")]() mutable {
    while (true) {
      std::this_thread::sleep_for(std::chrono::seconds(1));
      std::error_code ec;
      if (std::filesystem::last_write_time(path, ec) != stamp || ec) std::_Exit(42);
      const auto changed = std::filesystem::last_write_time(models, ec);
      if (changed == modelStamp) continue;
      modelStamp = changed;
      // Saving the current local chat selection should not drop active streams.
      try {
        auto current = loadConfig(path.u8string());
        loadModels(current, path.u8string());
        if (current.at("exports") != exports) std::_Exit(42);
      } catch (...) {
        std::_Exit(42);
      }
    }
  }).detach();
  Channel channel(config);
  Agent agent(config, channel);
  startModels(config, channel);
  std::thread network([&] {
    channel.run([&](const Link& p, const Json& msg) { agent.request(p, msg); });
  });
  string line;
  while (std::getline(std::cin, line)) {
    try {
      agent.desktop(Json::parse(line));
    } catch (...) {
      std::cerr << "Invalid local message\n";
    }
  }
  // Pipe closed: this companion is owned by the desktop, never an orphaned
  // listener.
  std::_Exit(0);
} catch (const std::exception& e) {
  std::cerr << e.what() << '\n';
  return 1;
}
