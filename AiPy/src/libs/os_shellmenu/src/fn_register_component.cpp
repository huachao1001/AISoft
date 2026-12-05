// `os.shellmenu.register_component(model)` —— 挂上动态右键菜单组件。
//
// ── 参数是一个字典 ──
//
//   {
//     "title": "用爱压打开...",          # 第一项，永远显示
//     "title_argument": "",             # 第一项的启动参数
//     "archive_exts": [".zip", ".7z"],  # 哪些后缀算压缩包
//     "double_exts": [".tar.gz"],       # 双段后缀
//     "items": [
//       {"label": "解压到 \"{stem}\"", "argument": "-extract-to-folder",
//        "when": "singleArchive"},
//     ]
//   }
//
// ── 为什么收字典而不是一长串位置参数 ──
//
// 模型有六七个字段，其中两个是列表、一个还是列表套字典。位置参数写到第三个
// 就没人记得顺序了，而「第几个参数是后缀表」这种错误只会在右键时暴露。
//
// 返回空串表示成功。失败原因直接可读（与 os.shellmenu.add 同一条约定）。
#include "aipy/os_shellmenu/shellmenu.h"
#include "aipy/fsutil.h"
#include "aipy/pylib.h"
#include "aipy/vm.h"

#include <string>
#include <vector>

namespace {

// 从字典里取一个字符串字段。缺失或类型不对时返回空串。
std::string stringOf(const aipy::Value& dict, const char* key) {
  if (!dict.isDict()) return std::string();
  const long long index = dict.dictIndex(aipy::Value(key));
  if (index < 0) return std::string();
  return dict.dictValues()[static_cast<size_t>(index)].toString();
}

// 取一个字符串列表字段。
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

aipy::os_shellmenu::ComponentModel modelOf(const aipy::Value& dict) {
  aipy::os_shellmenu::ComponentModel model;
  model.title = stringOf(dict, "title");
  model.titleArgument = stringOf(dict, "title_argument");
  model.archiveExtensions = listOf(dict, "archive_exts");
  model.doubleExtensions = listOf(dict, "double_exts");
  model.titleSeparatorAfter = false;

  // 本应用的历史登记：旧实现用过的 CLSID / 挂载键 / 静态动词 id。
  // 组件是通用的，不认识任何应用的 GUID，所以「清掉哪份旧登记」只能由
  // 应用自己声明（见 shellmenu.h 的 ComponentModel）。
  model.legacyClsids = listOf(dict, "legacy_clsids");
  model.legacyHandlerIds = listOf(dict, "legacy_handler_ids");
  model.legacyVerbIds = listOf(dict, "legacy_verb_ids");

  if (dict.isDict()) {
    const long long index = dict.dictIndex(aipy::Value("items"));
    if (index >= 0) {
      const aipy::Value& items = dict.dictValues()[static_cast<size_t>(index)];
      if (items.isList()) {
        for (const aipy::Value& entry : items.asList()) {
          aipy::os_shellmenu::ComponentItem item;
          item.label = stringOf(entry, "label");
          item.argument = stringOf(entry, "argument");
          item.when = stringOf(entry, "when");
          const std::string separator = stringOf(entry, "separator");
          item.separatorAfter = (separator == "1" || separator == "true");
          model.items.push_back(item);
        }
      }
    }
  }
  return model;
}

// 组件 DLL 的位置：与当前 exe 同目录。
//
// `pcc --exe` 会把载荷解到输出 exe 旁边，所以「同目录」就是唯一正确的
// 答案——不需要用户再传一个路径，也不存在「装了但找不到 dll」的状态。
std::string dllPathNextToExe() {
  const std::vector<std::string>& args = aipy::vm::commandLine();
  if (args.empty() || args.front().empty()) return std::string();
  const std::string exe = aipy::fsutil::absolutePath(args.front());
  const std::size_t slash = exe.find_last_of("\\/");
  const std::string dir =
      (slash == std::string::npos) ? std::string() : exe.substr(0, slash);
  if (dir.empty()) return std::string();
  return dir + "\\" + aipy::os_shellmenu::componentDllName();
}

aipy::Value registerImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value(std::string("register_component expects a model dict"));
  const std::vector<std::string>& commandLine = aipy::vm::commandLine();
  if (commandLine.empty() || commandLine.front().empty()) {
    return aipy::Value(std::string("cannot determine this executable's path"));
  }
  const std::string exe = aipy::fsutil::absolutePath(commandLine.front());
  const std::string dll = dllPathNextToExe();
  if (dll.empty()) {
    return aipy::Value(std::string("cannot determine the component path"));
  }
  bool isDirectory = false;
  if (!aipy::fsutil::pathExists(dll, &isDirectory) || isDirectory) {
    // 打包时载荷没解出来是唯一可能：`pcc --exe` 会把 dll 放到 exe 旁边。
    return aipy::Value(
        std::string("missing ") + aipy::os_shellmenu::componentDllName() +
        " next to the executable (repack with pcc --exe so the payload is "
        "extracted)");
  }
  return aipy::Value(aipy::os_shellmenu::registerComponent(
      exe, dll, modelOf(args[0])));
}

}  // namespace

AIPY_PYLIB_FUNCTION_NAMED(os_shellmenu, "os.shellmenu", register_component,
                          registerImpl);
