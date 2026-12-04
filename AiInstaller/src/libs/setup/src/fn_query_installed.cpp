// `setup.query_installed(display, preferred_all_users)` —— 装过没、装在哪。
//
// 返回 {"found": bool, "dir": str, "all_users": bool}。用字典而不是元组：
// 本语言的多返回值只有这一种形状，而命名比按下标取更不容易错。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "script_util.h"

namespace {

aipy::Value queryInstalledImpl(const aipy::Value* args, int count) {
  const aipy::setup::InstalledInfo info = aipy::setup::queryInstalled(
      aipy::setup::script::argText(args, count, 0),
      aipy::setup::script::argBool(args, count, 1));

  aipy::Value::List keys;
  aipy::Value::List values;
  keys.push_back(aipy::Value(std::string("found")));
  values.push_back(aipy::Value(info.found));
  keys.push_back(aipy::Value(std::string("dir")));
  values.push_back(aipy::Value(info.dir));
  keys.push_back(aipy::Value(std::string("all_users")));
  values.push_back(aipy::Value(info.allUsers));
  return aipy::Value::dict(keys, values);
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, query_installed, queryInstalledImpl);
