// `os.shellmenu.unregister_component([model])` —— 撤掉动态右键菜单组件（幂等）。
//
// 卸载时调它。幂等：没装过也返回空串（成功），所以卸载脚本可以无条件调。
//
// ── 为什么可以带一个模型 ──
//
// 组件本身是通用的，它不知道自己上一版把菜单注册在哪。而「升级后卸载」时
// 老实现的 CLSID 与挂载键还指着旧 dll——不带模型的话，那条登记会一直留着，
// 右键里剩下一个点了没反应的项。模型里那几个 `legacy_*` 字段就是告诉它
// 「这些是我的历史，一起清掉」。
//
// 不带模型时行为与之前完全一样（只撤当前这一份），所以老调用点不用改。
#include "aipy/os_shellmenu/shellmenu.h"
#include "aipy/pylib.h"

#include <string>
#include <vector>

namespace {

// 从字典里取一个字符串列表字段。缺失或类型不对时返回空表。
std::vector<std::string> listOf(const aipy::Value& dict, const char* key) {
  std::vector<std::string> out;
  if (!dict.isDict()) return out;
  const long long index = dict.dictIndex(aipy::Value(key));
  if (index < 0) return out;
  const aipy::Value& list = dict.dictValues()[static_cast<size_t>(index)];
  if (!list.isList()) return out;
  for (const aipy::Value& item : list.asList()) {
    out.push_back(item.toString());
  }
  return out;
}

// 只取卸载需要的三项。菜单文案那些字段与撤销无关，不在这里解析——
// 少读一个字段就少一处「签名变了但忘了同步」。
aipy::os_shellmenu::ComponentModel modelOf(const aipy::Value& dict) {
  aipy::os_shellmenu::ComponentModel model;
  model.legacyClsids = listOf(dict, "legacy_clsids");
  model.legacyHandlerIds = listOf(dict, "legacy_handler_ids");
  model.legacyVerbIds = listOf(dict, "legacy_verb_ids");
  return model;
}

aipy::Value unregisterImpl(const aipy::Value* args, int count) {
  if (count >= 1 && args[0].isDict()) {
    return aipy::Value(
        aipy::os_shellmenu::unregisterComponent(modelOf(args[0])));
  }
  return aipy::Value(aipy::os_shellmenu::unregisterComponent());
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_shellmenu, "os.shellmenu", unregister_component,
                          unregisterImpl);
