// 「出参 box」：脚本给出的一块 8 字节存储，供被调库写入。
//
// ── 为什么不让脚本自己持有指针 ──
//
// `aizip_open(path, pwd, &archive)` 的第三个参数是「调用方给一块内存，
// 被调库往里写一个句柄」。脚本里没有内存地址这个概念，所以本库先分配一
// 块，把它的**编号**交给脚本；脚本再把这个编号当作参数传回来。真正的
// 分配与释放都关在库内，脚本于是不可能漏释放或释放两次。
//
// ── 为什么是编号而不是指针 ──
//
// 直接把指针当整数交给脚本也能跑，然后一个手滑的 `box + 8` 就会写坏堆，
// 而那种崩溃的位置与出错的地方毫无关系。编号查表则挡住一切越界写法：
// 查不到就是一个可读的错误。
#include "aipy/os_dll/dll.h"

#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <new>

namespace aipy {
namespace os_dll {
namespace {

struct Box {
  // 被调库只写前 8 字节；这里给 8 字节刚好承载指针或 64 位整数。
  unsigned char storage[8] = {};
};

std::mutex g_mutex;
std::map<int, Box*> g_boxes;
int g_nextId = 1;

}  // namespace

int NewBox() {
  auto* box = new (std::nothrow) Box();
  if (box == nullptr) return 0;
  std::lock_guard<std::mutex> lock(g_mutex);
  const int id = g_nextId++;
  g_boxes[id] = box;
  return id;
}

void* BoxStorage(int id) {
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_boxes.find(id);
  return it == g_boxes.end() ? nullptr : it->second->storage;
}

void FreeBox(int id) {
  Box* box = nullptr;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    auto it = g_boxes.find(id);
    if (it == g_boxes.end()) return;
    box = it->second;
    g_boxes.erase(it);
  }
  delete box;
}

long long BoxInt(int id) {
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_boxes.find(id);
  if (it == g_boxes.end()) return 0;
  long long value = 0;
  // 用 memcpy 而不是解引用：storage 只有字节对齐，直接当 long long* 读在
  // 严格对齐的平台上会崩。
  std::memcpy(&value, it->second->storage, sizeof(value));
  return value;
}

}  // namespace os_dll
}  // namespace aipy
