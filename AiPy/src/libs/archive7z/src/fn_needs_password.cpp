// `archive7z.needs_password()` —— 上一次 open 是不是因为「要口令」失败。
//
// 与 `error()` 分开的必要性：界面要据此弹一个输入框而不是一句报错。
// 把两种失败揉成一句文字，用户看到的是「打开失败」——而他明明有密码。
#include "aipy/archive7z/kernel.h"
#include "aipy/pylib.h"

namespace {

aipy::Value needsPasswordImpl(const aipy::Value*, int) {
  return aipy::Value(aizip_needs_password() != 0);
}

}  // namespace

AIPY_PYLIB_FUNCTION(archive7z, needs_password, needsPasswordImpl);
