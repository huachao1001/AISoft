// `os.dll.box_int(id)` —— 读回 box 里那 8 字节，当作整数/句柄。
//
// box 不存在时返回 0：句柄 0 在原生 ABI 里本来就是「无效」，所以失败与
// 「真的写入了 0」无法区分——而这在调用方那里是同一件事：都代表「没有
// 得到可用的对象」。
#include "aipy/os_dll/dll.h"
#include "aipy/pylib.h"

namespace {

aipy::Value boxIntImpl(const aipy::Value* args, int count) {
  if (count < 1) {
    aipy::os_dll::SetLastError("box_int: missing id");
    return aipy::Value(0LL);
  }
  const int id = static_cast<int>(args[0].toInt());
  return aipy::Value(aipy::os_dll::BoxInt(id));
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_dll, "os.dll", box_int, boxIntImpl);
