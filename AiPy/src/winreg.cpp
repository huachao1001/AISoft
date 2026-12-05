// `HKCU\Software\Classes` 下的注册表读写。`os.fileassoc` 与 `os.shellmenu`
// 共用这一份实现。
//
// 只碰当前用户的类注册区：写它不需要管理员权限，也不会影响别的用户。
#include "aipy/winreg.h"

#include "aipy/fsutil.h"

#include <string>

#if defined(_WIN32)
#include <windows.h>
#include <shlobj.h>
#endif

namespace aipy {
namespace winreg {

namespace {

#if defined(_WIN32)

// 脚本能看见的那一段键路径（如 `.mydata`）→ 完整宽字符路径。
//
// 所有键都挂在 `Software\Classes` 下，根键由 `Scope` 决定，集中拼这一处。
std::wstring fullKeyPath(const std::string& keyPath) {
  return std::wstring(L"Software\\Classes\\") + fsutil::toNativePath(keyPath);
}

// 根键。`perMachine` 是 HKLM（写它要管理员权限），其余是 HKCU。
HKEY rootKey(Scope scope) {
  return scope == Scope::perMachine ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
}

// 系统错误码 → 可读原因（Win32 的 `ERROR_*`，不是 errno）。
//
// 只有本文件用，所以不进头文件。别处的同名需求应该用
// `aipy::fsutil::reasonOf`，那是 errno 的口径，与这里的 Win32 错误码不是
// 一回事。
std::string systemErrorText(long code) {
  wchar_t* buffer = nullptr;
  const DWORD length = FormatMessageW(
      FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
          FORMAT_MESSAGE_IGNORE_INSERTS,
      nullptr, static_cast<DWORD>(code),
      MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
      reinterpret_cast<wchar_t*>(&buffer), 0, nullptr);
  std::string text;
  if (length != 0 && buffer != nullptr) {
    text = fsutil::toNativeUtf8(std::wstring(buffer, length));
    LocalFree(buffer);
    // 系统消息带 "\r\n"，去掉——错误描述会拼进一句给脚本读的话里。
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' ||
                             text.back() == ' ')) {
      text.pop_back();
    }
  }
  if (text.empty()) text = "registry error " + std::to_string(code);
  return text;
}

// 打开（并按需创建）一个键。调用方负责 RegCloseKey。
//
// ── 为什么两条分支必须是不同的 API ──
//
// `RegCreateKeyExW` **没有「只打开」的选项**：它拿到的路径不存在就一定创建，
// `KEY_READ` 权限掩码并不阻止创建。用它实现只读打开的话，一次
// `query(".ext")` 就会把一个刚被撤销的扩展名键重新建出来（空壳），症状是
// 「卸载了但注册表里永远留着垃圾」。这个坑实测踩过，所以只读走
// `RegOpenKeyExW`。
HKEY openKey(const std::string& keyPath, bool create, long* status,
             REGSAM access = KEY_READ | KEY_WRITE,
             Scope scope = Scope::perUser) {
  HKEY key = nullptr;
  const std::wstring full = fullKeyPath(keyPath);
  const HKEY root = rootKey(scope);
  long result = 0;
  if (create) {
    result = RegCreateKeyExW(root, full.c_str(), 0, nullptr,
                             REG_OPTION_NON_VOLATILE, KEY_READ | KEY_WRITE,
                             nullptr, &key, nullptr);
  } else {
    result = RegOpenKeyExW(root, full.c_str(), 0, access, &key);
  }
  if (status != nullptr) *status = result;
  return result == ERROR_SUCCESS ? key : nullptr;
}

// 读一个值；用来实现「先读 HKCU，读不到再读 HKLM」。
std::string readStringFrom(HKEY root, const std::string& keyPath,
                           const std::string& name) {
  const std::wstring full = fullKeyPath(keyPath);
  HKEY key = nullptr;
  if (RegOpenKeyExW(root, full.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS) {
    return std::string();
  }
  const std::wstring wideName = fsutil::toNativePath(name);
  DWORD type = 0;
  DWORD bytes = 0;
  long result = RegQueryValueExW(key, name.empty() ? nullptr : wideName.c_str(),
                                 nullptr, &type, nullptr, &bytes);
  if (result != ERROR_SUCCESS || type != REG_SZ || bytes == 0) {
    RegCloseKey(key);
    return std::string();
  }
  std::wstring buffer(bytes / sizeof(wchar_t), L'\0');
  result = RegQueryValueExW(key, name.empty() ? nullptr : wideName.c_str(),
                            nullptr, &type,
                            reinterpret_cast<BYTE*>(&buffer[0]), &bytes);
  RegCloseKey(key);
  if (result != ERROR_SUCCESS) return std::string();
  // 去掉结尾的 '\0'：REG_SZ 里一定有它，留着会让比较永远不等。
  while (!buffer.empty() && buffer.back() == L'\0') buffer.pop_back();
  return fsutil::toNativeUtf8(buffer);
}

#endif  // _WIN32

}  // namespace

std::string writeString(const std::string& keyPath, const std::string& name,
                        const std::string& value, Scope scope) {
#if !defined(_WIN32)
  (void)keyPath;
  (void)name;
  (void)value;
  (void)scope;
  return "registry access is only supported on Windows";
#else
  long status = 0;
  HKEY key = openKey(keyPath, true, &status, KEY_READ | KEY_WRITE, scope);
  if (key == nullptr) return systemErrorText(status);

  const std::wstring wideName = fsutil::toNativePath(name);
  const std::wstring wideValue = fsutil::toNativePath(value);
  // REG_SZ 必须带结尾 '\0'，长度按字节算（含 '\0'）。
  const DWORD bytes =
      static_cast<DWORD>((wideValue.size() + 1) * sizeof(wchar_t));
  const long result = RegSetValueExW(
      key, name.empty() ? nullptr : wideName.c_str(), 0, REG_SZ,
      reinterpret_cast<const BYTE*>(wideValue.c_str()), bytes);
  RegCloseKey(key);
  if (result != ERROR_SUCCESS) return systemErrorText(result);
  return std::string();
#endif
}

std::string readString(const std::string& keyPath, const std::string& name,
                       Scope scope) {
#if !defined(_WIN32)
  (void)keyPath;
  (void)name;
  (void)scope;
  return std::string();
#else
  // ── 默认只读 HKCU，不往 HKLM 兜底 ──
  //
  // 「读不到就落到 HKLM」看起来更像 HKCR 合并视图，但对 `os.fileassoc.query`
  // 是错的：它回答的是「**我们**把 .7z 关联成了什么」，不是「这个系统上 .7z
  // 最终归谁」。加了兜底之后，卸载完自己的关联，query 会读到别的程序（比如
  // 机器上装的 HaoZip）在 HKLM 的登记，于是「卸载干净了吗」永远回答「没有」。
  //
  // 需要跨根键看的只有组件自己（它读菜单模型），那一段在 C++ 侧直接读两个
  // 根键，与这里无关。
  return readStringFrom(rootKey(scope), keyPath, name);
#endif
}

std::string deleteKey(const std::string& keyPath, Scope scope) {
#if !defined(_WIN32)
  (void)keyPath;
  (void)scope;
  return "registry access is only supported on Windows";
#else
  // ── 两步删，缺一不可 ──
  //
  // `RegDeleteTreeW` **只删子键与值，不删这个键自己**（文档明确写的，
  // 实测也是：删完 reg query 仍能打开它，只是里面空了）。留给用户的是
  // 一个空壳键，而资源管理器会把它当成一项垃圾。
  //
  // 所以先递归清空，再删空壳。第一次删不存在时返回 ERROR_FILE_NOT_FOUND，
  // 那是「已经删干净了」，算成功。
  const std::wstring full = fullKeyPath(keyPath);
  const HKEY root = rootKey(scope);
  long result = RegDeleteTreeW(root, full.c_str());
  if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND) {
    return systemErrorText(result);
  }
  result = RegDeleteKeyW(root, full.c_str());
  if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND) {
    return systemErrorText(result);
  }
  return std::string();
#endif
}

bool keyExists(const std::string& keyPath, Scope scope) {
#if !defined(_WIN32)
  (void)keyPath;
  (void)scope;
  return false;
#else
  long status = 0;
  HKEY key = openKey(keyPath, false, &status, KEY_READ, scope);
  if (key == nullptr) return false;
  RegCloseKey(key);
  return true;
#endif
}

std::string deleteValue(const std::string& keyPath, const std::string& name,
                        Scope scope) {
#if !defined(_WIN32)
  (void)keyPath;
  (void)name;
  (void)scope;
  return std::string();
#else
  long status = 0;
  // 删值要 `KEY_SET_VALUE`：只读打开会拿到「拒绝访问」，而那条错误看起来
  // 像权限问题（实际上只是权限掩码没给够）。
  HKEY key =
      openKey(keyPath, false, &status, KEY_READ | KEY_SET_VALUE, scope);
  // 键不存在 = 那个值也不存在，算成功。这里**不能用** openKey(create=true)：
  // 那会把刚被删掉的键重新建出来，留下一个空壳。
  if (key == nullptr) {
    return status == ERROR_FILE_NOT_FOUND ? std::string() : systemErrorText(status);
  }
  const std::wstring wideName = fsutil::toNativePath(name);
  const long result =
      RegDeleteValueW(key, name.empty() ? nullptr : wideName.c_str());
  RegCloseKey(key);
  // 值本来就不存在也是成功（幂等）。
  if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND) {
    return systemErrorText(result);
  }
  return std::string();
#endif
}

std::string deleteIfEmpty(const std::string& keyPath, Scope scope) {
#if !defined(_WIN32)
  (void)keyPath;
  (void)scope;
  return std::string();
#else
  long status = 0;
  HKEY key = openKey(keyPath, false, &status, KEY_READ | KEY_WRITE, scope);
  // 不存在：什么都不用做，而且**不能**用 RegCreateKeyExW 去「确认」——
  // 那会把它建出来。
  if (key == nullptr) return std::string();

  // 有子键就留着。先问个数：`RegQueryInfoKeyW` 给的子键数是当下的快照，
  // 而我们紧接着就关掉句柄，中间没有别人会插进来（这是本进程刚删完的场景）。
  DWORD subkeys = 0;
  DWORD values = 0;
  const long queried =
      RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, &subkeys, nullptr,
                       nullptr, &values, nullptr, nullptr, nullptr, nullptr);
  RegCloseKey(key);
  if (queried != ERROR_SUCCESS) return std::string();
  if (subkeys != 0 || values != 0) return std::string();

  // 空了：删掉它自己。`deleteKey` 的两步删在这里只需要第二步，用同一个
  // 函数也不算错（`RegDeleteTreeW` 对一个空键是无操作）。
  return deleteKey(keyPath, scope);
#endif
}

void notifyClassesChanged() {
#if defined(_WIN32)
  ::SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
#endif
}

}  // namespace winreg
}  // namespace aipy
