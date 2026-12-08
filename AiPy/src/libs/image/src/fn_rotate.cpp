// `image.rotate(data, turns)` —— 按顺时针 90° 的整数倍重排像素，返回新图的
// bytes。
//
// 输入输出都是**图片字节**，不是像素对象：这类库不该在脚本层维护一个「像素
// 对象」的生命周期（谁负责释放、能不能跨函数传），而 bytes 天然是值语义。
// 代价是每次旋转都要「解 → 转 → 编」一遍，但另存本来就是低频操作。
//
// `format` 决定输出格式，默认跟着输入走（由调用方给；这里不收这个参数，
// 而是要求调用方显式给——「跟输入走」是业务策略，属于应用层）。
#include "aipy/image/image.h"
#include "aipy/pylib.h"

#include <string>
#include <vector>

namespace {

aipy::Value rotateImpl(const aipy::Value* args, int count) {
  if (count < 3) {
    aipy::diagnose("image.rotate 需要 3 个参数（图片字节, 圈数, 格式）");
    return aipy::Value();
  }
  if (!args[0].isBytes()) {
    aipy::diagnose("image.rotate 的第一个参数必须是 bytes");
    return aipy::Value();
  }
  const std::string& raw = args[0].asString();
  const int turns = static_cast<int>(args[1].toInt());
  const std::string format = args[2].toString();

  aipy::image::Image decoded;
  std::string error;
  if (!aipy::image::decode(reinterpret_cast<const std::uint8_t*>(raw.data()),
                           raw.size(), &decoded, &error)) {
    aipy::diagnose("image.rotate: " + error);
    return aipy::Value();
  }
  const aipy::image::Image rotated = aipy::image::rotate(decoded, turns);

  std::vector<std::uint8_t> encoded;
  if (!aipy::image::encode(rotated, format, &encoded, &error)) {
    aipy::diagnose("image.rotate: " + error);
    return aipy::Value();
  }
  return aipy::Value::bytes(
      std::string(reinterpret_cast<const char*>(encoded.data()), encoded.size()));
}

}  // namespace

AIPY_PYLIB_FUNCTION(image, rotate, rotateImpl);
