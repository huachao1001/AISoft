// `os.shellmenu` pylib 的对外契约。
//
// ── 它做什么 ──
//
// 往**资源管理器**的右键菜单里加一项。不是应用窗口里的自绘菜单——是用户在
// 桌面上右键一个文件或文件夹时，Windows 弹出来的那份菜单：
//
//   import os.shellmenu
//   os.shellmenu.add("compress", "用 MyZip 压缩", "--zip %1", "files")
//   os.shellmenu.remove("compress")
//
// 之后右键任意文件，菜单里就多出「用 MyZip 压缩」；点了之后系统启动本
// 程序，命令行是 `<exe> --zip <被右键的文件路径>`。
//
// ── 为什么落在 `os.` 下 ──
//
// 它操作的是**操作系统外壳**（shell 的动作登记表），与 `os.fileassoc`
// 是同一类东西：都在改 `Software\Classes`，都在告诉资源管理器「遇到
// 这种对象时把这条命令列出来」。`ui` 那边的菜单是应用自己画的像素，与
// 这里没有交集——一条命令由 Explorer 启动，一个菜单由本进程绘制。
//
// ── 两条路：静态动词，与一个通用组件 ──
//
// 静态动词（`add` / `remove`）只写注册表，菜单文字在注册那一刻就定死，点了
// 启动我们的 exe。要做「解压到 "a"」这种按文件名变的文案，只能用官方留的
// `IContextMenu` 扩展——一个由资源管理器加载的进程内 DLL。AiPy 自带一份通用
// 的（`shellmenu.dll`，见文件后半的组件部分），应用只需描述菜单长什么样。
//
// ── 根键：静态动词 HKCU，组件 CLSID HKLM ──
//
// 静态动词与 `os.fileassoc` 一样写 HKCU（写 HKLM 要管理员权限，装个应用
// 不该弹 UAC）。组件的 CLSID 必须写 HKLM——Win11 的 Explorer 只从那里找
// shellex 组件，而挂载键写回 HKCU（见 `registerComponent`）。
//
// ── 三个目标 ──
//
//   "files"       所有文件            `*\shell\<id>`
//   "directories" 文件夹（图标）       `Directory\shell\<id>`
//   "background"  文件夹空白处         `Directory\Background\shell\<id>`
//
// 名字照用户能听懂的说法起，不照注册表键名——`*` 与 `Directory` 是
// Windows 的实现细节，脚本不该背。另外两个目标（`AllFileSystemObjects`
// 覆盖文件与文件夹、`Drive` 覆盖驱动器）刻意不做：前者的「文件和文件夹
// 合并」在多数场景里会被当成「怎么我的文件菜单也多了这一项」，后者极少用
// 又容易误伤。
#pragma once

#include <string>
#include <vector>

namespace aipy {
namespace os_shellmenu {

// 一个菜单项定义。`id` 是用来增删的稳定名字，`label` 是菜单上显示的文字。
struct Entry {
  std::string id;
  std::string label;
  // 命令行模板。`%1` 会被系统替换成被右键对象的完整路径。
  //
  // 为什么必须由调用方写 `%1` 而不是库里自动拼：命令不一定是「用本程序
  // 打开它」——也可能是 `explorer /select,%1` 这类别的动作。自动拼会把
  // 「模板」变成「一种约定」，而那种约定只能覆盖一半用法。
  std::string command;
};

// 目标归一：`"files"` / `"dirs"` / `"background"` → 注册表键前缀。
// 不认得的目标返回空串（调用方据此报错）。
//
// 单独一个函数是因为三个导出函数都要做这个换算，而「dirs 也接受
// directories 这种别名」必须只有一处实现。
std::string targetKey(const std::string& target);

// `target` 解析出来的别名集合，报错时用它列「认得的」。
std::vector<std::string> targetNames();

// 加一项（或覆盖同名项）。`id` 只能含字母、数字、下划线、点与连字符——
// 它会变成注册表键名，空格和斜杠会让键路径分叉。
// 返回空串表示成功，否则是可读原因。
//
// `appliesTo` 非空时写成 `AppliesTo` 值（AQS 查询），由外壳在弹菜单那一刻
// 求值，决定这一项显示还是隐藏。原版 AiZip 的动态菜单靠 `IContextMenu`
// 扩展做到「压缩包上只显示解压、普通文件上只显示压缩」；静态动词没有扩展
// DLL，`AppliesTo` 是唯一能做到同一件事的机制。
//
// 空串表示「总是显示」（与不写这个值等价）。
//
// `icon` 非空时写成 `Icon` 值（`"exe",0` 或一个图片路径），外壳在菜单左侧
// 画它。空串表示不画图标——刻意留空而不是默认填本 exe：菜单项不一定是
// 「打开本程序」，有的动作不该顶着程序图标出现。
std::string addEntry(const std::string& id, const std::string& label,
                     const std::string& command, const std::string& target,
                     const std::string& appliesTo,
                     const std::string& icon = std::string());

// 删掉一项。不存在也算成功（幂等）。
std::string removeEntry(const std::string& id, const std::string& target);

// 这一项存在吗。
bool hasEntry(const std::string& id, const std::string& target);

// 读回一项的菜单文字（空表示不存在）。
std::string labelOf(const std::string& id, const std::string& target);

// 读回一项的 `AppliesTo` 条件（空表示「总是显示」）。
//
// 单独暴露它的理由与 `labelOf` 相同：菜单是否按文件类型分组是**脚本层的
// 决定**，而注册表里写成什么样只有读回来才能验。只验「装了 6 项」时，
// 一个漏掉 `AppliesTo` 的实现照样全绿，而用户看到的是「所有文件上都有
// 解压项」。
std::string appliesToOf(const std::string& id, const std::string& target);

// 读回一项的命令行模板（空表示不存在）。
//
// 它让「这一项是不是已经指向当前 exe」可判断：`exe` 挪了位置之后命令行里
// 的路径就过期了，而 `has` 只回答「键在不在」。有了它，启动时可以只重写
// **真的变了**的那几项——每次都全量重写要几十次注册表往返，那是启动慢的
// 主要来源（见 aizip_v2 的 install_shell_integration）。
std::string commandOf(const std::string& id, const std::string& target);

// 读回一项的图标值（空表示没有图标）。
//
// 与 `commandOf` 同一个用途：安装时先比一比，只有真的变了才重写。少了这一
// 条，已装过的机器升级之后仍然看不到图标——因为「命令行与文字都没变」，
// 整项被跳过。
std::string iconOf(const std::string& id, const std::string& target);

// 枚举某个目标下**由本库登记**的全部项 id。
//
// 「由本库登记」的判据是键路径（`*\shell\<id>`）——不读别处登记的项。
// 枚举注册表全部子键会让「列出来的一堆」包含系统和别的程序装的项，而脚本
// 想知道的只是「我装了哪些」。
std::vector<std::string> entriesOf(const std::string& target);

// id 是否合法（见 `addEntry` 的约束）。合法返回空串。
std::string validateId(const std::string& id);

// ── 动态菜单组件（通用 IContextMenu DLL） ──
//
// 静态动词的文字在注册那一刻就定死，做不出「解压到 "a"」。要做动态文案只能
// 往资源管理器里挂一个进程内 COM 组件——那是个 DLL，AiPy 已随 `system.pylib`
// 携带一份通用的（`pcc --exe` 把它解到产物 exe 旁边）。
//
// 这里就是它的「配置端」：把菜单模型写进 `CLSID\{...}\Menu`（HKLM），把组件
// 登记写进 `HKLM\Software\Classes\CLSID`，把挂载键写进
// `HKCU\Software\Classes`。DLL 只读这些值来算文案，不含任何应用规则。
//
// 一项菜单的模型：
//   label    菜单文字，可用占位符 `{stem}` / `{name}` / `{parent}` /
//            `{target}` / `{path}`
//   argument 追加在宿主 exe 后的参数（`-extract` 这类）
//   when     "always"（默认）/ "singleArchive" / "notSingleArchive"
//   separator 这一项后是否加分隔线（"1"/"0"）
struct ComponentItem {
  std::string label;
  std::string argument;
  std::string when;
  bool separatorAfter = false;
};

// 组件的菜单模型（与应用无关的通用部分）。
struct ComponentModel {
  // 被当作压缩包的后缀（小写、带点）。决定 `singleArchive` 的判据。
  std::vector<std::string> archiveExtensions;
  // 双段后缀（`.tar.gz`），算主名时整段剥掉。
  std::vector<std::string> doubleExtensions;
  // 第一项：永远显示（「用爱压打开...」）。
  std::string title;
  std::string titleArgument;
  bool titleSeparatorAfter = false;
  // 其余项，按顺序。
  std::vector<ComponentItem> items;

  // ── 本应用的历史登记（升级时清掉） ──
  //
  // 组件是一份通用的，它不认识任何应用的 GUID；而「我上一版把菜单注册在
  // 哪里」是应用自己的历史。所以由应用在模型里声明，注册时一并清理。
  //
  // 不清的后果：升级后右键里同时出现两份菜单（旧实现 + 新组件），文案还
  // 几乎一样，用户看到的是「同一项重复了两遍」。
  //
  // `legacyClsids`：旧实现用过的 CLSID（只写 GUID，不带 `CLSID\` 前缀）。
  // `legacyHandlerIds`：旧实现用过的 shellex 挂载键名（不带 `AIUI_` 前缀
  // 时也照样能写，库不做任何拼接）。
  // `legacyVerbIds`：旧版用 `os.shellmenu.add` 注册过的静态动词 id。
  std::vector<std::string> legacyClsids;
  std::vector<std::string> legacyHandlerIds;
  std::vector<std::string> legacyVerbIds;
};

// 注册动态菜单组件。`hostExe` 是点菜单时要启动的程序；`dllPath` 是组件
// DLL 的绝对路径（`pcc --exe` 会把它放到 exe 旁边）。
//
// CLSID 与菜单模型写 **HKLM**（Win11 的 Explorer 只在 `HKLM\...\CLSID` 里找
// shellex 组件，写在 HKCU 时注册表查什么都对、菜单就是不出现），因此这一步
// 需要管理员权限；失败原因会原样返回。挂载键
// （`*\shellex\ContextMenuHandlers\...`）仍写 HKCU——HKLM 的挂载键会让所有
// 用户都看到这一项，而 `AppPath` 指向的是装这个程序的那个用户的目录。
//
// 返回空串表示成功。
std::string registerComponent(const std::string& hostExe,
                              const std::string& dllPath,
                              const ComponentModel& model);

// 撤销动态菜单组件（幂等）。
//
// 带模型时一并清掉应用声明的历史登记（旧 CLSID、旧挂载键、旧静态动词）。
// 卸载时用这一版——用户升级后卸载，旧实现那份登记还在，会留一项点了没
// 反应的菜单。不带模型的那一版也保留：调用方没有旧登记信息时用它。
std::string unregisterComponent();
std::string unregisterComponent(const ComponentModel& model);

// 组件是否已就绪：DLL 在、CLSID/AppPath/挂载键都指向当前 hostExe 与 dllPath。
//
// 只回答「路径对不对」。菜单模型变没变由 `registerComponent` 自己比摘要
// （见它的第 0 步），所以主程序启动时可以直接调它，不必先用它挡一层。
bool componentReady(const std::string& hostExe, const std::string& dllPath);

// 组件 DLL 的固定文件名（与 CMake 里 `OUTPUT_NAME` 一致）。
std::string componentDllName();

}  // namespace os_shellmenu
}  // namespace aipy
