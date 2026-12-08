// `image.info(data)` —— 只看元信息，不解出整张像素矩阵。
//
// ── 为什么值得单独一个函数 ──
//
// 打开一张 5000×4000 的照片时，「适应窗口」只需要知道宽高就能算，而完整
// 解码要分配 80 MB。真正的解码交给绘制层（它反正要建一张位图），这里只回答
// 「这是多大的图、有没有透明区」。
//
// 返回字典：`width` / `height` / `has_alpha`。失败返回 None。
//
// ── 为什么返回字典而不是列表 ──
//
// 三个字段里两个是数字、一个是布尔，调用方按名字取才不会记错顺序。列表在
// 加字段时还得回答「新字段放第几位」。
#include "aipy/image/image.h"
#include "aipy/pylib.h"

#include <string>
#include <vector>

namespace {

aipy::Value infoImpl(const aipy::Value* args, int count) {
  if (count < 1) {
    aipy::diagnose("image.info 需要 1 个参数（图片字节）");
    return aipy::Value();
  }
  if (!args[0].isBytes()) {
    aipy::diagnose("image.info 的参数必须是 bytes（文本请以 'rb' 打开再读）");
    return aipy::Value();
  }
  const std::string& raw = args[0].asString();
  aipy::image::Image decoded;
  std::string error;
  if (!aipy::image::decode(reinterpret_cast<const std::uint8_t*>(raw.data()),
                           raw.size(), &decoded, &error)) {
    aipy::diagnose("image.info: " + error);
    return aipy::Value();
  }

  bool hasAlpha = false;
  for (std::uint32_t pixel : decoded.pixels) {
    if (((pixel >> 24) & 0xFF) != 0xFF) {
      hasAlpha = true;
      break;
    }
  }

  aipy::Value::List keys;
  aipy::Value::List values;
  keys.push_back(aipy::Value("width"));
  values.push_back(aipy::Value(static_cast<long long>(decoded.width)));
  keys.push_back(aipy::Value("height"));
  values.push_back(aipy::Value(static_cast<long long>(decoded.height)));
  keys.push_back(aipy::Value("has_alpha"));
  values.push_back(aipy::Value(hasAlpha));
  return aipy::Value::dict(keys, values);
}

}  // namespace

AIPY_PYLIB_FUNCTION(image, info, infoImpl);
