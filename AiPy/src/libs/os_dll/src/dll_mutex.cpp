// 命名互斥体的状态：句柄与「拿到了没有」。
//
// ── 为什么单独一个文件而不是塞进 fn_mutex_*.cpp ──
//
// 句柄必须活到进程退出（释放太早会让第二个实例以为没人持有）。它不能挂在
// 脚本能看到的任何对象上——脚本一旦拿到句柄就会去 CloseHandle，而那条路
// 会让单实例保护在用户看不见的地方失效。
//
// 与 `dll_state.cpp` 同一形状：库级单例，进程生命周期。
#include "aipy/fsutil.h"
#include "aipy/os_dll/dll.h"

#include <vector>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace aipy {
namespace os_dll {
namespace {

#if defined(_WIN32)
// 每个 mutex 一个句柄。脚本用名字取，这里按名字顺序存——容量够用就好，
// 单实例保护通常只要一个。
struct HeldMutex {
  std::string name;
  void* handle;
};

std::vector<HeldMutex> g_mutexes;

HeldMutex* FindMutex(const std::string& name) {
  for (HeldMutex& entry : g_mutexes) {
    if (entry.name == name) return &entry;
  }
  return nullptr;
}
#endif

}  // namespace

int AcquireMutex(const std::string& name) {
#if defined(_WIN32)
  if (name.empty()) {
    SetLastError("mutex: name is empty");
    return -1;
  }
  HeldMutex* existing = FindMutex(name);
  if (existing != nullptr) {
    // 已经由本进程持有：再问一次就是「我在跑」，与第二次启动等价。
    return 0;
  }
  const std::wstring wide = fsutil::toNativePath(name);
  if (wide.empty()) {
    SetLastError("mutex: name could not be converted");
    return -1;
  }
  HANDLE handle = CreateMutexW(nullptr, FALSE, wide.c_str());
  if (handle == nullptr) {
    SetLastError("mutex: CreateMutexW failed");
    return -1;
  }
  // ── 判据是 ERROR_ALREADY_EXISTS，不是 GetLastError 的值本身 ──
  //
  // CreateMutexW 在「刚创建」与「已存在」两种情况下都返回有效句柄，
  // 区别只在 GetLastError。前者是 0（或残留值），后者明确是 183。
  // 用「句柄非空就算拿到」会让第二个实例也认为自己拿到了——单实例保护
  // 在最需要它的那一刻失效。
  const bool already = GetLastError() == ERROR_ALREADY_EXISTS;
  if (already) {
    // 这个句柄仍然要留到进程退出：现在关掉会让互斥体在收集窗口里消失。
    CloseHandle(handle);
    return 0;
  }
  HeldMutex held;
  held.name = name;
  held.handle = handle;
  g_mutexes.push_back(held);
  return 1;
#else
  (void)name;
  SetLastError("mutex: not implemented on this platform");
  return -1;
#endif
}

bool ReleaseMutex(const std::string& name) {
#if defined(_WIN32)
  HeldMutex* existing = FindMutex(name);
  if (existing == nullptr) return false;
  CloseHandle(static_cast<HANDLE>(existing->handle));
  for (std::size_t i = 0; i < g_mutexes.size(); ++i) {
    if (g_mutexes[i].name == name) {
      g_mutexes.erase(g_mutexes.begin() + static_cast<std::ptrdiff_t>(i));
      break;
    }
  }
  return true;
#else
  (void)name;
  return false;
#endif
}

}  // namespace os_dll
}  // namespace aipy
