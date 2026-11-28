// `custom.shout(text)` —— 第二个函数，单独一个编译单元。
//
// ── 为什么要两个函数 ──
//
// 一份函数证明不了「按需链接真的按函数挑」。两个函数才能：只调 `greet` 的
// 脚本，产物里必须**恰好**是 `custom.greet`；`shout` 的 obj 不该被抽出。
// `tests/libs/check_custom.py` 就是拿这两份做那条断言。
#include "aipy/pylib.h"

#include <string>

namespace {

aipy::Value shoutImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value("!");
  std::string text = args[0].toString();
  // 只处理 ASCII：示例的重点是注册与按需链接，不是 Unicode 大小写规则。
  for (char& ch : text) {
    if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
  }
  return aipy::Value(text + "!");
}

}  // namespace

AIPY_PYLIB_FUNCTION(custom, shout, shoutImpl);
