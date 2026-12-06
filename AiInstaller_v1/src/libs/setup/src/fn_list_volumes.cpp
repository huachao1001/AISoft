// `setup.list_volumes()` —— 可安装的固定盘。
//
// 每项是 {"root": "D:\\", "system": bool, "free": 字节数}。可移动盘与光驱
// 被排除：拔掉后程序就没了。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

namespace {

aipy::Value listVolumesImpl(const aipy::Value*, int) {
  const std::vector<aipy::setup::Volume> volumes = aipy::setup::listVolumes();
  aipy::Value::List items;
  for (const aipy::setup::Volume& volume : volumes) {
    aipy::Value::List keys;
    aipy::Value::List values;
    keys.push_back(aipy::Value(std::string("root")));
    values.push_back(aipy::Value(volume.root));
    keys.push_back(aipy::Value(std::string("system")));
    values.push_back(aipy::Value(volume.system));
    keys.push_back(aipy::Value(std::string("free")));
    values.push_back(aipy::Value(static_cast<long long>(volume.freeBytes)));
    items.push_back(aipy::Value::dict(keys, values));
  }
  return aipy::Value::list(std::move(items));
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, list_volumes, listVolumesImpl);
