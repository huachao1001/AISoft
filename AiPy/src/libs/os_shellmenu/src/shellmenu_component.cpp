// 动态右键菜单组件的注册端：菜单模型与 CLSID 写 HKLM，挂载键写 HKCU。
//
// ── 为什么模型写在注册表，而不是编进 dll ──
//
// 组件由资源管理器加载，编进 dll 就等于「每次改文案都要重新分发 dll」，而
// 一个通用 dll 服务所有 AiPy 应用。把「哪个应用、显示哪几项」写在注册表：
// 组件每次弹菜单读一遍，改文案只要重跑一次 Python 脚本。
//
// ── 键布局 ──
//
//   HKCU\Software\Classes\*\shellex\ContextMenuHandlers\AIUI_AiPyShellMenu  默认值 = CLSID
//   HKCU\Software\Classes\Directory\shellex\ContextMenuHandlers\AIUI_AiPyShellMenu  默认值 = CLSID
//
//   HKLM\Software\Classes\CLSID\{...}                          默认值 = 显示名
//   HKLM\Software\Classes\CLSID\{...}\InprocServer32           默认值 = 组件绝对路径，ThreadingModel=Apartment
//   HKLM\Software\Classes\CLSID\{...}\AppPath                  默认值 = 宿主 exe 绝对路径
//   HKLM\Software\Classes\CLSID\{...}\Menu                     菜单模型（见 shellmenu.h 的 ComponentModel）
//
// ── 为什么 CLSID 在 HKLM、挂载键在 HKCU ──
//
// 见下面 `kComponentScope` 与 `kHandlerScope` 的注释：Win11 的 Explorer 只在
// HKLM 里找 shellex 组件的 CLSID，而挂载键放在 HKCU 才能做到「只对装的这个
// 用户生效」。两者不对称是必须的，不是笔误。
//
// ── 为什么先写菜单模型，最后才挂 shellex ──
//
// 外壳一旦看到挂载键就会开始调组件。若这时 `Menu` 还没写全，用户在那一瞬间
// 右键会看到一个空的「用爱压打开」或干脆没有项——虽然只持续几毫秒，但顺序
// 没有成本，按「先备料、再挂牌」写。
#include "aipy/os_shellmenu/shellmenu.h"

#include "aipy/fsutil.h"
#include "aipy/winreg.h"

#include <string>
#include <vector>

namespace aipy {
namespace os_shellmenu {
namespace {

// 与组件源码 `shellmenu.cpp` 里的 `AIPY_SHELLMENU_CLSID` 必须一字不差。
// 两处各自定义是因为组件不能 include 本库的头（它不链 aipy），而 CLSID 是
// 发布后不可再改的常量——改一处漏一处的症状是「菜单根本不出现」。
constexpr const char* kComponentClsid =
    "{8F3C1E2A-7B4D-4A6E-9C1F-2D3E4F5A6B7C}";

// 挂载键前缀。带应用前缀，避免与别的程序装的处理器重名。
constexpr const char* kHandlerId = "AIUI_AiPyShellMenu";

std::string clsidKey() {
  return std::string("CLSID\\") + kComponentClsid;
}

std::string handlerKey(const std::string& target) {
  return target + "\\shellex\\ContextMenuHandlers\\" + kHandlerId;
}

// 删掉老版本留下的组件登记（CLSID + 挂载键），两个根键都清。
//
// ── 这属于「通用组件」还是「某个应用」 ──
//
// 属于**应用**：`shellmenu.dll` 服务所有 AiPy 程序，它不该认识 AiZip 的
// GUID。哪些旧登记要清是应用自己的历史，所以由模型带进来
// （`ComponentModel::legacyClsids` / `legacyHandlerIds`）。
//
// ── 为什么要清，以及为什么可以不问「它是不是还在用」 ──
//
// 老版 AiZip 用的是另一份实现（CLSID 不同、DLL 不同、写在 HKCU）。升级后
// 不清掉它，右键里会**同时**出现两份菜单——文案还几乎一样，用户看到的是
// 「同一项重复了两遍」，而查任何一份登记都是对的。
//
// 那个 CLSID 是应用独占的命名空间，同名项一定是它自己的，删掉不会误伤。
// 老版把登记写在 HKCU（按安装范围选根键），开发期/绿色版也可能写进
// HKLM，所以两边都删。
//
// ── 先查一次再删 ──
//
// 主程序每次启动都会调 `registerComponent`，而绝大多数机器的模型没变、走
// 的是「已经对了就不动」那条快路（见下面第 0 步）。这条清理若不加判断地
// 嵌进去，每次启动就会多出十几次注册表往返。所以先用 `RegOpenKeyEx` 问
// 「旧登记还在吗」。
//
// 返回「真的清掉了东西没有」：`SHChangeNotify` 会让资源管理器重新枚举外壳
// 扩展，没有旧登记时发它就是白让桌面刷一次。
bool removeLegacyComponentRegistrations(const ComponentModel& model) {
  if (model.legacyClsids.empty() && model.legacyHandlerIds.empty()) return false;

  bool present = false;
  for (const std::string& clsid : model.legacyClsids) {
    const std::string key = "CLSID\\" + clsid;
    if (winreg::keyExists(key, winreg::Scope::perUser) ||
        winreg::keyExists(key, winreg::Scope::perMachine)) {
      present = true;
    }
  }
  // CLSID 没了但挂载键还在也是可能的（老版卸载只删了一边）。那种情况下
  // 挂载键指向一个不存在的 CLSID，右键里不会多出项，但注册表是脏的。
  if (!present) {
    for (const char* target : {"*", "Directory"}) {
      for (const std::string& id : model.legacyHandlerIds) {
        const std::string key =
            std::string(target) + "\\shellex\\ContextMenuHandlers\\" + id;
        if (winreg::keyExists(key, winreg::Scope::perUser) ||
            winreg::keyExists(key, winreg::Scope::perMachine)) {
          present = true;
        }
      }
    }
  }
  if (!present) return false;

  const winreg::Scope roots[] = {winreg::Scope::perUser,
                                 winreg::Scope::perMachine};
  for (const winreg::Scope scope : roots) {
    for (const char* target : {"*", "Directory"}) {
      for (const std::string& id : model.legacyHandlerIds) {
        winreg::deleteKey(std::string(target) +
                              "\\shellex\\ContextMenuHandlers\\" + id,
                          scope);
      }
    }
    for (const std::string& clsid : model.legacyClsids) {
      winreg::deleteKey("CLSID\\" + clsid, scope);
    }
  }
  return true;
}

// 清掉老版本用 `os.shellmenu.add` 注册过的静态动词。
//
// 与上面同一类：升级到动态组件之后那些 `*\shell\<id>` 项没人删了，会与
// 组件一起出现，同一批动作在右键里重复两遍。id 同样由应用声明。
//
// 静态动词由本库写入，一直是 HKCU；但开发期/绿色版可能手工在 HKLM 里留过
// 一份（早期验证时出现过），所以两边都查——id 是应用自己起的名字，
// 同名项一定是它自己的。
bool removeLegacyStaticVerbs(const ComponentModel& model) {
  if (model.legacyVerbIds.empty()) return false;
  const winreg::Scope roots[] = {winreg::Scope::perUser,
                                 winreg::Scope::perMachine};
  bool removed = false;
  for (const winreg::Scope scope : roots) {
    for (const char* target : {"*", "Directory"}) {
      for (const std::string& id : model.legacyVerbIds) {
        const std::string key = std::string(target) + "\\shell\\" + id;
        if (!winreg::keyExists(key, scope)) continue;
        winreg::deleteKey(key, scope);
        removed = true;
      }
    }
  }
  return removed;
}

// 组件的 CLSID 必须写在 HKLM，不能用 HKCU。
//
// ── 这条是实测出来的，不是选择 ──
//
// Win11 22H2 的外壳扩展加载器不认 `HKCU\Software\Classes\CLSID`。用同一个
// dll 做过四组对照（handler 挂载键 × CLSID 根键），在 **medium 与 high 两种
// 完整性**下各跑一遍，结果完全一致：
//
//     handler=HKCU clsid=HKCU  → 不加载
//     handler=HKCU clsid=HKLM  → 加载
//     handler=HKLM clsid=HKCU  → 不加载
//     handler=HKLM clsid=HKLM  → 加载
//
// 也就是说 handler 键挂在哪无所谓，**CLSID 的 InprocServer32 必须在 HKLM**。
//
// ── 为什么这条坑特别难查 ──
//
// 用 `CoCreateInstance` 按 CLSID 直接创建时，**HKCU 里那份是成功的**——通用
// COM 激活会读用户类登记。于是「COM 能创建、注册表逐项看都对、右键就是没有
// 项」三件事同时成立，很容易把排查引向组件本身（Initialize 拿不到选中项、
// 模型读空）。分界其实在更上面一层：外壳枚举 `shellex\ContextMenuHandlers`
// 里的处理器时，只接受 HKLM 登记的 CLSID（Windows 8 起把用户侧注册的外壳
// 扩展当劫持向量挡掉了）。
//
// 所以判据必须是 `SHCreateDefaultContextMenu` 那条官方路径——它与 Explorer
// 弹菜单走的是同一段代码。`IShellFolder::GetUIObjectOf` 不合并 shellex，
// 用它测会得到「HKCU 也是坏的、HKLM 也是坏的」这种全灰结果。
//
// ── 所以静态动词不受影响 ──
//
// `*\shell\<id>` 是外壳直接读的静态动词，HKCU 照常工作——那部分继续留在
// HKCU，不需要提权。
constexpr winreg::Scope kComponentScope = winreg::Scope::perMachine;

// 把 `items` 拼成 `a;b;c`。注册表里存一条字符串，组件自己 split——
// 比每个后缀一个子键省几十次注册表往返，而这条字符串只被读一次。
std::string joinList(const std::vector<std::string>& values) {
  std::string out;
  for (const std::string& value : values) {
    if (value.empty()) continue;
    if (!out.empty()) out.push_back(';');
    out += value;
  }
  return out;
}

// 把模型拼成一段文本，用来和注册表里的现状比。
//
// 逐字段读回比对要十几次注册表往返，而这里只需要回答「一样吗」。拼成一份
// 定长表示后一次读、一次比即可，而且以后加字段不会漏比——漏比的症状是
// 「改了模型但菜单不更新」，与没写这段代码一样。
std::string fingerprintOf(const ComponentModel& model) {
  std::string out;
  out += joinList(model.archiveExtensions);
  out += '\n';
  out += joinList(model.doubleExtensions);
  out += '\n';
  out += model.title;
  out += '\n';
  out += model.titleArgument;
  out += '\n';
  out += model.titleSeparatorAfter ? "1" : "0";
  // 历史登记也进摘要：老版本的摘要里没有这几行，升级后第一次启动必然不等，
  // 于是会走一遍全量重写——那正好是清理旧登记需要的时机。不进摘要的话，
  // 「文案没变」的机器永远不会清，旧菜单与新的并排出现。
  out += '\n';
  out += joinList(model.legacyClsids);
  out += '\n';
  out += joinList(model.legacyHandlerIds);
  out += '\n';
  out += joinList(model.legacyVerbIds);
  for (const ComponentItem& item : model.items) {
    out += '\n';
    out += item.label;
    out += '\x1f';
    out += item.argument;
    out += '\x1f';
    out += item.when.empty() ? "always" : item.when;
    out += '\x1f';
    out += item.separatorAfter ? "1" : "0";
  }
  return out;
}

// 组件相关的键全部在 CLSID 树里，因此一律写 HKLM（见 `kComponentScope`）。
std::string writeComponent(const std::string& key, const std::string& name,
                           const std::string& value) {
  return winreg::writeString(key, name, value, kComponentScope);
}

std::string readComponent(const std::string& key, const std::string& name) {
  return winreg::readString(key, name, kComponentScope);
}

// 挂载键（`*\shellex\ContextMenuHandlers\...`）留在 HKCU。
//
// ── 为什么和 CLSID 用不同的根键 ──
//
// CLSID 必须在 HKLM（见 `kComponentScope` 的注释），但**挂载键在哪个根键
// 都行**——四组对照里 `handler=HKCU clsid=HKLM` 是加载成功的。
//
// 选 HKCU 是为了作用域正确：HKLM 的挂载键会让**所有用户**都在右键里看到
// 这一项，而 `AppPath` 指向的是装这个程序的那个用户的目录。别的用户点了
// 会启动一个可能不存在、或属于别人的 exe。HKCU 的挂载键只对当前用户生效，
// 与「谁装谁用」一致，也不需要提权。
constexpr winreg::Scope kHandlerScope = winreg::Scope::perUser;

std::string writeHandler(const std::string& key, const std::string& value) {
  return winreg::writeString(key, std::string(), value, kHandlerScope);
}

std::string readHandler(const std::string& key) {
  return winreg::readString(key, std::string(), kHandlerScope);
}

}  // namespace

std::string componentDllName() { return "shellmenu.dll"; }

std::string registerComponent(const std::string& hostExe,
                              const std::string& dllPath,
                              const ComponentModel& model) {
  if (hostExe.empty()) return "hostExe must not be empty";
  if (dllPath.empty()) return "dllPath must not be empty";

  const std::string clsid = clsidKey();

  // ── 0. 已经是对的就不动 ──
  //
  // 主程序每次启动都会调这里（用户可能把 exe 挪了位置）。全量重写要几十次
  // 注册表往返再加一次 `SHChangeNotify`，实测约 950ms——而绝大多数启动时
  // 什么都没变。
  //
  // 判据必须包含**模型**，不能只看路径：升级后文案或项数变了、路径却没变
  // 时，只比路径会让新菜单永远写不进去（用户看到的还是上一版的项）。
  //
  // ── `Fingerprint` 是 `Menu` 下的**值**，不是子键 ──
  //
  // 早先这里写成 `readComponent(clsid + "\\Menu\\Fingerprint", "")`——把值名
  // 拼进了键路径。那条读操作永远返回空串（没有叫 Fingerprint 的子键），于是
  // 「已经对了就不动」这条快路**一次都没走过**：每次启动都全量重写。
  //
  // 提权时看不出来（重写照样成功，只是慢）；非提权时就变成「拒绝访问」——
  // 明明什么都没变，却因为要去写 HKLM 而失败。症状是「每次启动都提示右键
  // 菜单注册失败」，而注册表里的内容其实完全正确。
  const std::string menuKey = clsid + "\\Menu";
  const std::string current = readComponent(menuKey, "Fingerprint");
  if (current == fingerprintOf(model) && !current.empty()) {
    // 模型没变，但路径可能变了（exe 被挪走）。这两条仍然要确认。
    if (readComponent(clsid + "\\InprocServer32", std::string()) !=
        dllPath) {
      const std::string error = writeComponent(clsid + "\\InprocServer32", std::string(),
                                        dllPath);
      if (!error.empty()) return error;
    }
    if (readComponent(clsid + "\\AppPath", std::string()) != hostExe) {
      const std::string error =
          writeComponent(clsid + "\\AppPath", std::string(), hostExe);
      if (!error.empty()) return error;
    }
    for (const char* target : {"*", "Directory"}) {
      if (readHandler(handlerKey(target)) !=
          kComponentClsid) {
        const std::string error =
            writeHandler(handlerKey(target), kComponentClsid);
        if (!error.empty()) return error;
      }
    }
    // 这条快路同样要清老版本：模型没变不代表机器上没有旧组件（比如用户
    // 先装了新版、又跑过一次老安装包）。函数内部先查后删，没有旧登记时
    // 只多几次 `RegOpenKeyEx`。
    //
    // 两件事都要跑，所以不用 `||`（它会短路掉后一个）。
    const bool droppedComponent = removeLegacyComponentRegistrations(model);
    const bool droppedVerbs = removeLegacyStaticVerbs(model);
    if (droppedComponent || droppedVerbs) winreg::notifyClassesChanged();
    return std::string();
  }

  // ── 1. 组件本体 ──
  std::string error = writeComponent(clsid, std::string(), "AiPy 右键菜单");
  if (!error.empty()) return error;
  error = writeComponent(clsid + "\\InprocServer32", std::string(), dllPath);
  if (!error.empty()) return error;
  // 资源管理器在 UI 线程上调用组件，必须是 Apartment
  error = writeComponent(clsid + "\\InprocServer32", "ThreadingModel", "Apartment");
  if (!error.empty()) return error;
  error = writeComponent(clsid + "\\AppPath", std::string(), hostExe);
  if (!error.empty()) return error;

  // ── 2. 菜单模型 ──
  //
  // 旧的 `itemN` 子键要先删：项数变少时残留的 `item5` 会继续被组件读出来，
  // 症状是「删掉的那一项还在菜单里」。
  const std::string menu = menuKey;
  for (int index = 0; index < 64; ++index) {
    winreg::deleteKey(menu + "\\item" + std::to_string(index),
                      kComponentScope);
  }
  error = writeComponent(menu, "ArchiveExts", joinList(model.archiveExtensions));
  if (!error.empty()) return error;
  error = writeComponent(menu, "DoubleExts", joinList(model.doubleExtensions));
  if (!error.empty()) return error;
  error = writeComponent(menu, "Title", model.title);
  if (!error.empty()) return error;
  error = writeComponent(menu, "Argument", model.titleArgument);
  if (!error.empty()) return error;
  error = writeComponent(menu, "Separator", model.titleSeparatorAfter ? "1" : "0");
  if (!error.empty()) return error;

  for (std::size_t index = 0; index < model.items.size(); ++index) {
    const ComponentItem& item = model.items[index];
    const std::string key = menu + "\\item" + std::to_string(index);
    error = writeComponent(key, std::string(), item.label);
    if (!error.empty()) return error;
    error = writeComponent(key, "Argument", item.argument);
    if (!error.empty()) return error;
    error = writeComponent(key, "When", item.when.empty() ? "always" : item.when);
    if (!error.empty()) return error;
    error = writeComponent(key, "Separator", item.separatorAfter ? "1" : "0");
    if (!error.empty()) return error;
  }
  // 最后写摘要：它出现就代表上面那份模型已经写全了。中途失败时摘要还是旧的，
  // 下次启动会重写——fail-safe 的方向是「多写一次」，不是「少写一次」。
  error = writeComponent(menu, "Fingerprint", fingerprintOf(model));
  if (!error.empty()) return error;

  // ── 3. 挂到「所有文件」与「所有目录」 ──
  //
  // 放在模型之后：外壳一看到挂载键就会调组件，那一刻 `Menu` 必须已经写全。
  for (const char* target : {"*", "Directory"}) {
    error = writeHandler(handlerKey(target), kComponentClsid);
    if (!error.empty()) return error;
  }

  // ── 3.5 清掉老版本留下的东西 ──
  //
  // 放在挂载之后：新的一份已经完整可用，删旧的任何一刻都不会出现「两份都
  // 没了」的窗口。升级机器上这一步是必需的——老版的 CLSID 与挂载键还在，
  // 右键里会多出一份重复的（或加载失败的）项。
  //
  // 两样都由应用在模型里声明：组件是通用的一份，它不认识任何应用的 GUID
  // 或旧 id（见 `removeLegacyComponentRegistrations` 的注释）。
  removeLegacyComponentRegistrations(model);
  removeLegacyStaticVerbs(model);

  winreg::notifyClassesChanged();
  return std::string();
}

std::string unregisterComponent() {
  for (const char* target : {"*", "Directory"}) {
    const std::string error =
        winreg::deleteKey(handlerKey(target), kHandlerScope);
    if (!error.empty()) return error;
  }
  std::string error = winreg::deleteKey(clsidKey(), kComponentScope);
  if (!error.empty()) return error;
  // 旧版本把 CLSID 写在 HKCU（见 `kComponentScope` 的注释）。升级过的机器上
  // 那里还留着一份——不删的话，卸载完注册表里仍有一个指向已删 dll 的 CLSID，
  // 重装时 HKCU 那份还会盖住 HKLM 的新登记，症状与升级前一模一样。
  error = winreg::deleteKey(clsidKey(), winreg::Scope::perUser);
  if (!error.empty()) return error;
  winreg::notifyClassesChanged();
  return std::string();
}

std::string unregisterComponent(const ComponentModel& model) {
  std::string error = unregisterComponent();
  if (!error.empty()) return error;
  // 卸载也要清老版本那份登记：用户升级后卸载，旧 CLSID 还指着 AiZipExt.dll
  // （多半已经被删了），右键里会留一项点了没反应的菜单。清理本身是幂等的，
  // 没装过老版本时什么都不做。
  const bool droppedComponent = removeLegacyComponentRegistrations(model);
  const bool droppedVerbs = removeLegacyStaticVerbs(model);
  if (droppedComponent || droppedVerbs) winreg::notifyClassesChanged();
  return std::string();
}

bool componentReady(const std::string& hostExe, const std::string& dllPath) {
  if (hostExe.empty() || dllPath.empty()) return false;
  bool isDirectory = false;
  if (!fsutil::pathExists(dllPath, &isDirectory) || isDirectory) return false;

  const std::string clsid = clsidKey();
  if (readComponent(clsid + "\\InprocServer32", std::string()) != dllPath) {
    return false;
  }
  if (readComponent(clsid + "\\AppPath", std::string()) != hostExe) {
    return false;
  }
  if (readHandler(handlerKey("*")) != kComponentClsid) {
    return false;
  }
  return true;
}

}  // namespace os_shellmenu
}  // namespace aipy
