// 从磁盘读取 SVG 并解析为矢量图标，供文件预览使用。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"
#include "icons/icon_internal.h"

#include <fstream>
#include <sstream>
#include <string>

namespace {

aipy::Value loadSvgImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value();
  const std::string path = args[0].toString();
  if (path.empty()) return aipy::Value();
  std::ifstream in(path, std::ios::binary);
  if (!in.is_open()) return aipy::Value();
  std::ostringstream buffer;
  buffer << in.rdbuf();
  const std::string text = buffer.str();
  if (text.empty() || text.size() > 8 * 1024 * 1024) return aipy::Value();
  std::string error;
  aipy::ui::IconPtr icon =
      aipy::ui::parseSvgIcon(text, path, &error);
  if (!icon) return aipy::Value();
  return aipy::ui::wrapIcon(icon);
}

}  // namespace

AIPY_PYLIB_FUNCTION(agentui, load_svg, loadSvgImpl);
