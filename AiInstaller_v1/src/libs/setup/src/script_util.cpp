// 脚本侧工具的实现：清单段读取。
#include "script_util.h"

#include <cctype>

namespace aipy {
namespace setup {
namespace script {
namespace {

std::string trim(const std::string& text) {
  std::size_t begin = 0;
  std::size_t end = text.size();
  while (begin < end && (text[begin] == ' ' || text[begin] == '\t')) ++begin;
  while (end > begin &&
         (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\r')) {
    --end;
  }
  return text.substr(begin, end - begin);
}

std::string lower(std::string text) {
  for (char& ch : text) {
    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  }
  return text;
}

}  // namespace

std::string manifestValue(const std::string& text, const std::string& section,
                          const std::string& key, const std::string& fallback) {
  const std::string targetSection = lower(section);
  const std::string targetKey = lower(key);
  std::string current;
  std::size_t pos = 0;
  while (pos <= text.size()) {
    const std::size_t eol = text.find('\n', pos);
    const std::size_t stop = eol == std::string::npos ? text.size() : eol;
    const std::string line = trim(text.substr(pos, stop - pos));
    pos = eol == std::string::npos ? text.size() + 1 : eol + 1;
    if (line.empty() || line[0] == ';' || line[0] == '#') continue;
    if (line.front() == '[') {
      const std::size_t close = line.find(']');
      current = close == std::string::npos ? std::string()
                                           : lower(trim(line.substr(1, close - 1)));
      continue;
    }
    if (current != targetSection) continue;
    const std::size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    if (lower(trim(line.substr(0, eq))) != targetKey) continue;
    return trim(line.substr(eq + 1));
  }
  return fallback;
}

}  // namespace script
}  // namespace setup
}  // namespace aipy
