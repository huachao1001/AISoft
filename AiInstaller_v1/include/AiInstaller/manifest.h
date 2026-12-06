// 安装包清单：一个文本文件说清「装什么、界面显示什么、装完执行什么」。
//
// 为什么用 INI：清单要被构建脚本手写、被排查的人直接打开看，键值文本最省事。
// 打包器读它并补上文件偏移，安装器读打包后的版本。
//
// 段与键（大小写不敏感）：
//
//   [app]       displayName / version / publisher / exeName / installSubdir
//               / afterInstall
//   [ui]        windowTitle / title / description / icon / installText
//               / cancelText / browseText / allUsers
//   [config]    module（按 config_abi.h 的 ABI 导出；安装后生效、卸载时撤销）
//   [commands]  cmd.<n>.path / args / text / wait / required   （安装后执行）
//   [uninstall] cmd.<n>.path / args / text / wait / required   （卸载时执行）
//   [files]     file.<n>.path / offset / size / packed / install（打包器填写）
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace AiInstaller {

// 包内一个文件。offset 相对载荷区起点，由打包器填写。
struct ManifestFile {
  // 安装后的相对路径，如 "MyApp.exe"、"config\\x.dll"
  std::wstring path;
  // 相对载荷区起点的字节偏移
  uint64_t offset = 0;
  // 解压后的字节数
  uint64_t size = 0;
  // 压缩块的字节数（逐文件独立压缩）
  uint64_t packedSize = 0;
  // false 表示只随包携带、不装到磁盘（界面图标这类品牌素材）。
  bool install = true;
};

// 一条安装后/卸载时执行的命令。
struct ManifestCommand {
  // 可执行文件。含路径分隔符时直接用；裸文件名（reg.exe）由系统按 PATH
  // 搜索；相对路径相对安装目录解析。
  std::wstring path;
  std::wstring args;
  // 进度条下方显示的文案。留空时用 path 兜底。
  std::wstring text;
  // true（默认）等它执行完再继续。
  bool wait = true;
  // 失败是否影响结果。默认 true。
  bool required = true;
};

struct Manifest {
  // ── 身份（[app]）──
  std::wstring displayName;
  std::wstring version;
  std::wstring publisher;
  // 主程序文件名，快捷方式与「打开程序」都指向它。可空。
  std::wstring exeName;
  // 安装子目录，不含盘符，如 "AISoft\\MyApp"。
  std::wstring installSubdir;
  // 完成页「打开程序」要执行的命令，可带参数。留空则隐藏那个按钮。
  std::wstring afterInstall;

  // ── 界面（[ui]）──
  std::wstring windowTitle;
  std::wstring title;
  std::wstring description;
  // 包内图标（相对路径），显示在标题左侧并作为 exe 图标。可空。
  std::wstring icon;
  std::wstring installText = L"安装";
  std::wstring cancelText = L"退出";
  std::wstring browseText = L"浏览...";
  // 是否需要管理员权限（写 HKLM、装到 Program Files）。
  bool allUsers = false;

  // ── 系统集成（[config]）──
  //
  // 按 config_abi.h 标准 ABI 导出的配置 dll（安装目录里的文件名）。安装后
  // 调 Apply、卸载时调 Remove。可空——不写就是「没有需要注册的系统集成」。
  //
  // 为什么不把它写成两条命令：右键菜单、文件关联需要 COM 与成套的注册表
  // 写入，写成命令行要么得带一个巨大的脚本，要么只能覆盖最简单的场景。
  // 这条通道让应用提供 dll，安装器只按固定 ABI 调它。
  std::wstring configModule;

  // ── 命令 ──
  std::vector<ManifestCommand> commands;
  std::vector<ManifestCommand> uninstallCommands;

  // ── 载荷（[files]）──
  std::vector<ManifestFile> files;
};

// 解析清单文本。成功返回 true；失败时 error 里是行号与原因。
bool parseManifest(const std::wstring& text, Manifest& out, std::wstring& error);

// 序列化成清单文本（UTF-8 编码由调用方负责）。
std::wstring formatManifest(const Manifest& manifest);

}  // namespace AiInstaller

