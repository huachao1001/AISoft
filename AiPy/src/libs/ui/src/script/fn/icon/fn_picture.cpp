// `ui.picture(data)` —— 从一段图片字节造一个可画的位图。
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
// 所以这里收 `bytes` 而不是路径：读文件是 `fs` 的事，`ui` 不该也认识路径。
// 调用方写 `open(p, "rb").read()` 就够了，多一层「按路径读」只会让两个库
// 各有一份路径处理。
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

aipy::Value pictureImpl(const aipy::Value* args, int count) {
  if (count < 1) {
    aipy::diagnose("ui.picture 需要 1 个参数（图片字节）");
    return aipy::Value();
  }
  if (!args[0].isBytes()) {
    aipy::diagnose("ui.picture 的参数必须是 bytes（文本请以 'rb' 打开再读）");
    return aipy::Value();
  }
  const std::string& bytes = args[0].asString();
  aipy::ui::IconPtr icon =
      aipy::ui::Icon::fromImage(aipy::ui::decodeImage(bytes.data(), bytes.size()));
  if (!icon) {
    aipy::diagnose("ui.picture: 这段字节不是能解码的图片");
    return aipy::Value();
  }
  return aipy::ui::wrapIcon(icon);
}

}  // namespace

AIPY_PYLIB_FUNCTION(ui, picture, pictureImpl);
