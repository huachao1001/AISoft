#include <filesystem>
#include <fstream>

#include "agent.h"
namespace codev {
namespace fs = std::filesystem;
namespace {
bool visible(const fs::path& name) {
  auto text = name.u8string();
  return !text.empty() && text.front() != '.' &&
         text.find_first_of(":\\") == string::npos;
}
}  // namespace
Json fileRequest(const string& root, const string& method, const string& path) {
  auto base = fs::canonical(fs::u8path(root));
  auto relative = fs::u8path(path);
  require(!relative.has_root_path() && path.size() < 1024 &&
          path.find('\0') == string::npos);
  auto target = base;
  for (auto& piece : relative) {
    require(visible(piece));
    target /= piece;
    require(!fs::is_symlink(target) && fs::canonical(target) == target);
  }
  if (method == "file.list") {
    Json items = Json::array();
    for (auto& entry : fs::directory_iterator(target)) {
      if (!visible(entry.path().filename()) || entry.is_symlink()) continue;
      items.push_back({{"name", entry.path().filename().u8string()},
                       {"dir", entry.is_directory()}});
      if (items.size() >= 500) break;
    }
    return items;
  }
  require(fs::is_regular_file(target) && fs::file_size(target) <= 256 * 1024);
  std::ifstream in(target, std::ios::binary);
  require(bool(in));
  string text(256 * 1024, '\0');
  in.read(text.data(), text.size());
  text.resize(in.gcount());
  require(text.find('\0') == string::npos);
  return text;
}
}  // namespace codev
