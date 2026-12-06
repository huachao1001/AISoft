// `.pylib`：一个模块的交付物。
//
// ── 为什么不是一堆 `.lib` ──
//
// 设计理念第二条：第三方能力以 `pylib` 进来。**交付物**应当是一个实体，
// 而不是「一个 .lib + 若干约定」。所以 `.pylib` 是一个 ZIP 归档：
//
//     threading.pylib
//       manifest.json                 模块名、格式版本、提供的函数、平台表
//       lib/win-x64/threading.lib     原生部分（按 .obj 粒度，供函数级按需）
//       bytecode/threading.bc         库自带的 Python 层（可选）
//
// 好处不只是「好看」：库提供哪些函数从「解析 link.exe 的文本输出」变成
// 「读自己的 manifest」，那是现在最脆的一环。
//
// ── 为什么静态库按平台分目录 ──
//
// 一个 `.pylib` 可以同时带 Windows 与 Linux 的原生实现。归档布局本身就能
// 回答「这个库支持哪些平台」——不解包、不读任何额外文件，看目录名即可。
// manifest 的 `platforms` 把这件事写成显式字段，读取端据此挑当前平台的
// 那一个；缺了才退回 `nativeLibrary`（单平台库的简化写法）。
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "pcc/backend/zip.h"

namespace pcc {

// 合并归档里的一个模块。
//
// ── 为什么模块级字段要独立存在 ──
//
// 合并之后一个 `system.pylib` 里装着 fs / os / os.path / …… 九个模块，
// 它们共享同一份原生库，但**对外属性各不相同**：函数清单不同、裸名只有
// fs 有（`open` / `input`）、子系统只有 os.tray 要 gui。把这些字段留在
// 归档级，就只能挑一个值代表九个模块——托盘产物会带回黑窗口，或者所有
// 系统库产物都失去控制台。
struct PylibModule {
  std::string module;
  // 符号前缀（`os.path` → `os_path`）。链接器拼 `/INCLUDE` 与打包器扫
  // 符号用的是同一条换算，所以它由 manifest 给出，不在这里再算一次。
  std::string symbolPrefix;
  std::vector<std::string> functions;
  std::vector<std::string> bareNames;
  std::string subsystem;
};

// 一个载荷文件（跟着产物走的非链接输入）。
//
// ── 为什么带 `triggerFunctions` ──
//
// 一个模块里可能混着两种能力：`os.shellmenu` 的静态动词（`add` / `remove`，
// 只写注册表）不需要任何 dll，而动态菜单（`register_component`）需要那个
// 进程内 COM 组件。只按模块名筛，用静态动词的程序也会多一个 dll。
//
// 所以载荷可以声明「只有脚本真的调了这几个函数之一时才带上」。空表示
// 「只要模块被链接就带」——那是绝大多数载荷的语义，不必每个都写。
struct PylibPayload {
  std::string module;
  std::string role;
  std::string path;  // 归档内路径
  std::vector<std::string> triggerFunctions;
};

// manifest.json 的内容。
struct PylibManifest {
  std::string module;                 // 模块名，如 "threading"
  int formatVersion = 1;
  std::string nativeLibrary;          // 归档内路径；单平台库可以直接写它
  // 平台 → 归档内路径，键形如 "win-x64"、"linux-x64"。
  // 两个字段都在时优先用本表——它才表达得了「一个包带多份实现」。
  std::vector<std::pair<std::string, std::string>> platforms;
  // 平台 → 多个文件（名字 → 归档内路径）。给 `core.pylib` 这类
  // 「一个平台要带好几个库」的包用：运行时是 aipy.lib + aipy_base.lib +
  // launcher.lib 三件套，它们必须一起出现、一起解出来。
  //
  // 为什么与 platforms 分成两个字段而不是统一成「平台 → 列表」：绝大多数
  // 模块就是一个库里一个文件，让它们也写列表形态会让 manifest 变啰嗦，
  // 而且老读取端（只看 platforms）会读不懂。
  std::vector<std::pair<std::string, std::vector<std::pair<std::string,
                                                          std::string>>>>
      platformFiles;
  std::string bytecode;               // 归档内路径，可为空
  std::vector<std::string> functions; // 提供的导出函数名（不含模块前缀）
  // 裸名：脚本里可以直接写的短名。`fs` 的 manifest 里会是 {"open"}，
  // 意思是 `open(...)` 等价于 `fs.open(...)`。
  //
  // 为什么放在 manifest 而不是让链接器去符号表里猜：链接器需要**在打开
  // 归档之前**就知道「哪些库声明了 open」，才能挑出该链的那几个。挨个解包
  // 读符号表既慢，又要把「哪个符号是裸名」这条规则复制一份。
  std::vector<std::string> bareNames;
  // 这个库要求什么样的可执行子系统：空表示不关心（控制台），"gui" 表示
  // 产物必须没有控制台窗口。
  //
  // 为什么由库声明：`tray` 的实现是窗口消息循环，控制台子系统下也能跑，
  // 只是会在背后多一个黑窗口。那是不是错误取决于库在做什么，不该让脚本
  // 作者去记一个 `--gui` 开关。
  std::string subsystem;
  // 这个库必须**整库链接**（`/WHOLEARCHIVE:`），不能按函数 `/INCLUDE` 抽取。
  //
  // ── 判据是「它有没有靠静态初始化注册自己」 ──
  //
  // 7-Zip 的格式与编解码器用全局对象的构造函数注册（`CRegisterArc
  // g_RegisterArc;`），那些对象没有任何外部引用。静态库按 `.obj` 抽取时
  // 它们被整体丢弃——实测：只 `/INCLUDE` 入口时 `aizip_open(zip)` 返回 0，
  // 整库链接才返回 1。症状（「能打开文件、却一个格式都不认」）不会报错，
  // 只会让所有解压失败，所以必须是库自己的显式属性。
  bool wholeArchive = false;
  // 合并归档的模块表。空表示这是单模块包（绝大多数第三方库）：
  // 此时 `module` / `functions` / `bareNames` / `subsystem` 就是全部答案。
  //
  // 有了它，一个包能回答「我提供哪些模块」，于是 `<module>.pylib` 与
  // `system.pylib` 在读取端是同一种东西——查找顺序是「先按模块名找文件，
  // 找不到再问合并包」，第三方库那条路完全没变。
  std::vector<PylibModule> modules;

  // 载荷文件表：模块 → 角色 → 归档内路径。
  //
  // ── 为什么它与 `platform_files` 分开 ──
  //
  // `platform_files` 是**链接器输入**：那些文件会被解出来放到 link.exe 的
  // 命令行上。载荷文件不参与链接——`os.shellmenu` 的右键菜单组件必须由
  // 资源管理器 `LoadLibrary`，链进 exe 就失效了。它只是「要跟着产物走」，
  // 所以 `pcc --exe` 链接完把它解到输出目录。
  std::vector<PylibPayload> payloadFiles;

  // ── 按模块名取载荷 ──
  //
  // 只回答「这个模块名下的载荷有哪些」，不管触发函数。调用方（`pcc --exe`）
  // 把「本次真的链进来的函数」一起考虑，才能做到「没用动态菜单就不带 dll」。
  std::vector<PylibPayload> payloadForModule(const std::string& module) const;

  // 按模块名取这个模块的属性。单模块包在名字匹配时把它自己填进来。
  // 找不到返回 false。
  //
  // 用输出参数而不是返回指针：单模块包没有 `modules` 数组可指，返回指针
  // 就得在对象里存一份可变副本（或返回悬空的临时对象）。
  bool moduleInfo(const std::string& name, PylibModule* out) const;
};

// 当前构建目标的平台键（"win-x64"）。不认识的平台由调用方报错。
std::string hostPlatformKey();

// 一个已打开的 `.pylib`。
class Pylib {
 public:
  // 从文件打开并读 manifest。失败返回 false。
  bool open(const std::string& path, std::string* error);

  const PylibManifest& manifest() const { return manifest_; }
  const std::string& path() const { return path_; }

  // 当前平台该解哪一个原生库（归档内路径）。没有可用实现时返回空串。
  // 报错细节（比如「包里只有 linux-x64，本机是 win-x64」）另由
  // extractLibrary 给——这里只负责挑。
  std::string libraryForHost() const;

  // 把原生静态库解出来写到 outputPath。返回写出的字节数。
  //
  // 为什么解到磁盘而不是内存：`link.exe` 只接受文件路径。所以打包一个
  // 用到扩展的脚本时，流程是「解 .lib 到临时目录 → 链接 → 删临时目录」。
  bool extractLibrary(const std::string& outputPath, std::uint64_t* size,
                      std::string* error) const;

  // 这个包在本平台带了哪些文件：角色 → 归档内路径。
  //
  // 单文件库（绝大多数模块）用 platforms 表；多文件包（core.pylib）用
  // platform_files 表。两者都返回同一种形状，调用方不必分情况。
  //
  // 角色名对单文件库就是模块名——没有更好的名字可用，而调用方反正只取
  // 那一个。
  std::vector<std::pair<std::string, std::string>> filesForHost() const;

  // 按角色解出文件。角色不存在时返回 false 并说明有哪些角色。
  bool extractFile(const std::string& role, const std::string& outputPath,
                   std::uint64_t* size, std::string* error) const;

  // 某个模块名下的载荷。没有则返回空。
  std::vector<PylibPayload> payloadForModule(const std::string& module) const;

  // 按归档内路径取一份载荷文件的内容（解压后写进 out）。
  bool readPayload(const std::string& storedPath,
                   std::vector<std::uint8_t>* out, std::string* error) const;

  // 取出库自带的字节码（没有就返回 false）。
  bool readBytecode(std::vector<std::uint8_t>* out, std::string* error) const;

 private:
  std::string path_;
  ZipArchive archive_;
  PylibManifest manifest_;
};

// 在目录里找 `<module>.pylib`（也接受 `lib/` 子目录）。
// 找不到返回空串。
//
// 只找**单模块包**。合并包（`system.pylib`）由 findPylibForModule 负责：
// 它先调这里，找不到再去合并包的模块表里查。这样第三方库 `<module>.pylib`
// 的路径与合并前一模一样，合并只是给系统库多留了一条兜底。
std::string findPylibArchive(const std::string& directory,
                             const std::string& module);

// 找一个提供 `module` 的归档，返回归档路径与它所属的合并包（没有则为空）。
//
// 顺序是「先具体、后合并」：目录里有 `fs.pylib` 就用它，哪怕是用户自己
// 替换的一份；只有没有时才问 `system.pylib`。这条顺序让「第三方库」与
// 「系统库」共用同一套读取代码，同时保证用户永远能覆盖系统实现。
std::string findPylibForModule(const std::string& directory,
                               const std::string& module,
                               std::string* error);

// 合并包的固定文件名。dist/lib 与构建目录里都叫这个。
std::string mergedArchiveName();

// 解析 manifest.json 文本。失败返回 false。
bool parseManifest(const std::string& text, PylibManifest* manifest,
                   std::string* error);

}  // namespace pcc
