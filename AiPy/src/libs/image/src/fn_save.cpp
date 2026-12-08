// `image.save(data, format)` —— 把一段图片字节按另一种格式重新编码。
//
// ── 为什么不带路径 ──
//
// 写文件是 `fs` 的事（`open(p, "wb").write(...)`）。让这个库也认路径，两个库
// 就各有一份「写失败怎么报」的逻辑；而路径处理（中文目录、只读盘、覆盖提示）
// 本来就是 `fs` 已经解决过的问题。这里只做「字节 → 字节」。
//
// 返回新的 bytes；失败返回 None。
#include "aipy/image/image.h"
#include "aipy/pylib.h"

#include <string>
#include <vector>

namespace {

aipy::Value saveImpl(const aipy::Value* args, int count) {
  if (count < 2) {
    aipy::diagnose("image.save 需要 2 个参数（图片字节, 格式）");
    return aipy::Value();
  }
  if (!args[0].isBytes()) {
    aipy::diagnose("image.save 的第一个参数必须是 bytes");
    return aipy::Value();
  }
  const std::string& raw = args[0].asString();
  const std::string format = args[1].toString();

  aipy::image::Image decoded;
  std::string error;
  if (!aipy::image::decode(reinterpret_cast<const std::uint8_t*>(raw.data()),
                           raw.size(), &decoded, &error)) {
    aipy::diagnose("image.save: " + error);
    return aipy::Value();
  }
  std::vector<std::uint8_t> encoded;
  if (!aipy::image::encode(decoded, format, &encoded, &error)) {
    aipy::diagnose("image.save: " + error);
    return aipy::Value();
  }
  return aipy::Value::bytes(
      std::string(reinterpret_cast<const char*>(encoded.data()), encoded.size()));
}

}  // namespace

AIPY_PYLIB_FUNCTION(image, save, saveImpl);
