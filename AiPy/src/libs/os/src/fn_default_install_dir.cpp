// `os.default_install_dir(subdir)` —— 按策略挑盘，拼成默认安装目录。
//
// 返回如 `D:\AISoft\MyApp`。没有可写的盘时返回空串。本库不抛异常。
//
// ── 为什么清单只写子目录、盘符在运行期决定 ──
//
// 装到哪个盘是**本机事实**。清单是构建期产物，写进 `D:\` 换台机器就可能
// 不存在——而那时用户看到的是一句莫名其妙的「无法创建安装目录」。
//
// ── 选盘只看盘，不看范围 ──
//
// 「所有用户」与「仅当前用户」走同一套策略，子目录永远来自清单。
// **不要**把「仅当前用户」改成 `%USERPROFILE%\Programs`：用户目录必然在
// 系统盘上，那样「不装 C 盘」会被悄悄绕过。
//
// ── 盘存在不等于装得进去 ──
//
// 有些机器的盘根 ACL 只给管理员写权限。选盘前建一个探针文件确认能写，不可
// 写就换下一个盘；非系统盘全都不可写时才回退系统盘——只有系统盘可用时
// 必须能用它。
//
// ── 只认固定盘 ──
//
// 可移动盘拔掉后程序就没了。`DRIVE_FIXED` 排除 U 盘与光驱。
#include "aipy/fsutil.h"
#include "aipy/pylib.h"

#include <string>

#if defined(_WIN32)
#include <windows.h>
#endif

#include <string>
#include <vector>

namespace {

#if defined(_WIN32)

struct Volume {
  std::wstring root;
  bool system = false;
};

std::vector<Volume> listVolumes() {
  std::vector<Volume> volumes;
  wchar_t windowsDir[MAX_PATH] = {};
  const wchar_t systemDrive =
      (::GetWindowsDirectoryW(windowsDir, MAX_PATH) != 0) ? windowsDir[0] : L'C';
  for (wchar_t letter = L'A'; letter <= L'Z'; ++letter) {
    const std::wstring root = std::wstring(1, letter) + L":\\";
    // 只认固定盘：可移动盘拔掉后程序就没了。
    if (::GetDriveTypeW(root.c_str()) != DRIVE_FIXED) continue;
    ULARGE_INTEGER freeBytes{};
    if (!::GetDiskFreeSpaceExW(root.c_str(), &freeBytes, nullptr, nullptr))
      continue;
    Volume volume;
    volume.root = root;
    volume.system = letter == systemDrive;
    volumes.push_back(volume);
  }
  return volumes;
}

// 盘根能不能写：建一个探针文件再删。比让用户在安装末尾看到「无法创建
// 目录」好，也比读 ACL 可靠（ACL 有继承、组、拒绝项）。
bool volumeWritable(const std::wstring& root) {
  if (root.empty()) return false;
  const std::wstring probe =
      root + L".aipy_probe_" + std::to_wstring(::GetCurrentProcessId());
  HANDLE handle = ::CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr,
                                CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY,
                                nullptr);
  if (handle == INVALID_HANDLE_VALUE) return false;
  ::CloseHandle(handle);
  ::DeleteFileW(probe.c_str());
  return true;
}

std::wstring pickVolume() {
  const std::vector<Volume> volumes = listVolumes();
  // 1. 非系统盘且可写，按盘符字母序取第一个。
  for (const Volume& volume : volumes) {
    if (volume.system) continue;
    if (volumeWritable(volume.root)) return volume.root;
  }
  // 2. 没有这样的盘时退系统盘——只有系统盘可用时必须能用它。
  for (const Volume& volume : volumes) {
    if (!volume.system) continue;
    if (volumeWritable(volume.root)) return volume.root;
  }
  return std::wstring();
}

#endif

aipy::Value defaultInstallDirImpl(const aipy::Value* args, int count) {
  if (count < 1) return aipy::Value(std::string());
  const std::string subdir = args[0].toString();
  if (subdir.empty()) return aipy::Value(std::string());

#if defined(_WIN32)
  const std::wstring volume = pickVolume();
  if (volume.empty()) {
    aipy::diagnose("os.default_install_dir: 没有找到可写的固定盘");
    return aipy::Value(std::string());
  }
  std::wstring full = volume;
  // 去掉子目录开头的分隔符，避免拼出 `D:\\AISoft`。
  std::string trimmed = subdir;
  while (!trimmed.empty() && (trimmed.front() == '\\' || trimmed.front() == '/')) {
    trimmed.erase(trimmed.begin());
  }
  full += aipy::fsutil::toNativePath(trimmed);
  return aipy::Value(aipy::fsutil::toNativeUtf8(full));
#else
  return aipy::Value(std::string());
#endif
}

}  // namespace

AIPY_PYLIB_FUNCTION(os, default_install_dir, defaultInstallDirImpl);
