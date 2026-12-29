// `ui.picture(data, max_edge)` —— 从内存里的图片造位图，可选限制长边。
//
// ── 为什么需要它，而不是继续用 `ui.icon` ──
//
// `ui.icon(name)` 的名字是**产物里的资源名**：打包时定死，运行期只读不写。
// 而看图工具要打开的是用户磁盘上任意一张图——它的字节在运行期才有，名字
// 也不知道。两者是同一件事的两个方向：
//
//   ui.icon("logo.png")     打包时的资源   → 常量，可预加载
//   ui.picture(open(p,"rb").read())       运行期的一段字节 → 随用户选
//
// 除了 bytes，序列化文档中的图片也可以是自带全部数据的 data URI。
// 路径、网络地址都不在这里打开，数据来源由应用决定。
//
// ── 失败返回 None，不抛异常 ──
//
// 用户可能选到一个改了后缀的文本文件。那时要的是「提示这个文件打不开」，
// 而不是一个异常把消息循环带走——Ui 线程没有脚本栈，异常在那里表现为
// 「输出停在中途、stderr 一片空白」。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

#include <string>

namespace {

// 限制在常见位图格式。只解码完整的 Base64，避免截断的数据被当成图片。
bool imageData(const std::string& uri, std::string& out) {
  const auto comma = uri.find(',');
  if (comma == std::string::npos || comma > 32) return false;
  const auto header = uri.substr(0, comma);
  if (header != "data:image/png;base64" && header != "data:image/jpeg;base64" &&
      header != "data:image/webp;base64" && header != "data:image/gif;base64" &&
      header != "data:image/bmp;base64" && header != "data:image/jpg;base64") return false;
  const auto length = uri.size() - comma - 1;
  if (!length || length % 4 || length > 16 * 1024 * 1024) return false;
  out.reserve(length / 4 * 3);
  unsigned buffer = 0;
  int bits = 0;
  for (std::size_t i = comma + 1; i < uri.size(); ++i) {
    const char c = uri[i];
    unsigned value;
    if (c >= 'A' && c <= 'Z') value = c - 'A';
    else if (c >= 'a' && c <= 'z') value = c - 'a' + 26;
    else if (c >= '0' && c <= '9') value = c - '0' + 52;
    else if (c == '+') value = 62;
    else if (c == '/') value = 63;
    else if (c == '=') {
      return (buffer & ((1u << bits) - 1)) == 0 &&
             ((bits == 2 && i + 1 == uri.size()) ||
              (bits == 4 && i + 2 == uri.size() && uri.back() == '='));
    } else return false;
    buffer = (buffer << 6) | value;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out.push_back(static_cast<char>((buffer >> bits) & 255));
    }
  }
  return bits == 0;
}

aipy::Value pictureImpl(const aipy::Value* args, int count) {
  if (count < 1 || count > 2) {
    aipy::diagnose("ui.picture 需要图片数据和可选的长边上限");
    return aipy::Value();
  }
  int maxEdge = 0;
  if (count == 2) {
    if (args[1].type() != aipy::Value::Type::kInt ||
        args[1].toInt() < 1 || args[1].toInt() > 16384) {
      aipy::diagnose("ui.picture 的长边上限应为 1 至 16384 的整数");
      return aipy::Value();
    }
    maxEdge = static_cast<int>(args[1].toInt());
  }
  std::string decoded;
  if (!args[0].isBytes() && !imageData(args[0].asString(), decoded)) {
    aipy::diagnose("ui.picture 需要图片字节或 Base64 图片 data URI");
    return aipy::Value();
  }
  const auto& bytes = args[0].isBytes() ? args[0].asString() : decoded;
  aipy::ui::IconPtr icon =
      aipy::ui::Icon::fromImage(aipy::ui::decodeImage(bytes.data(), bytes.size(), maxEdge));
  if (!icon) {
    aipy::diagnose("ui.picture: 这段字节不是能解码的图片");
    return aipy::Value();
  }
  return aipy::ui::wrapIcon(icon);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, picture, pictureImpl);
