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
// 是同一类东西：都在改 `HKCU\Software\Classes`，都在告诉资源管理器「遇到
// 这种对象时把这条命令列出来」。`ui` 那边的菜单是应用自己画的像素，与
// 这里没有交集——一条命令由 Explorer 启动，一个菜单由本进程绘制。
//
// ── 为什么用静态动词（注册表），不是 shell 扩展 DLL ──
//
// 官方给「动态」菜单留的是 `IContextMenu` 扩展：一个进程内 DLL，由
// Explorer 加载来问「现在要显示哪些项」。它能按内容变化，代价是必须写
// 原生 DLL、按位数（32/64）各编一份、还要处理 Explorer 进程里的崩溃隔离。
//
// 本项目的交付模型是「一个 exe」，不往用户机器上装 DLL。所以只支持
// **静态动词**：菜单项在注册那一刻就定下来，点了启动我们的 exe。要「按
// 选中项变化」就注册多条，或者让程序启动后再判断。
//
// ── 只写 HKCU ──
//
// 与 `os.fileassoc` 同一条理由：写 HKLM 要管理员权限，装个应用不该弹 UAC。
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

}  // namespace os_shellmenu
}  // namespace aipy
