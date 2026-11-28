// `custom.greet(name)` —— 演示「一个函数一个编译单元」的第一个函数。
//
// 实现约定（与系统库一致，也是库层唯一要遵守的语义约定）：
//   - 参数不够**不报错**，给一个可预期的默认值。库层用返回值表达失败，
//     抛异常是语言层的事，第三方库不该决定脚本中不中断。
//   - 返回值就是 `aipy::Value`，`str()`、`+`、`print` 对它都和对别的值一样。
#include "aipy/pylib.h"

#include <string>

namespace {

aipy::Value greetImpl(const aipy::Value* args, int count) {
  // 不给参数时用默认名字：示例要能 `custom.greet()` 直接跑。
  std::string name = "world";
  if (count >= 1) name = args[0].toString();
  return aipy::Value("Hello, " + name + "!");
}

}  // namespace

AIPY_PYLIB_FUNCTION(custom, greet, greetImpl);
