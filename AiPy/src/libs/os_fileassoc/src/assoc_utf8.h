// `os.fileassoc` 内部的编码转换短名。
//
// ── 为什么还要这一层 ──
//
// 真正的实现只有一份，在 `aipy/fsutil.h`。这里只是把它起个短名字，让
// 下面拼注册表键的代码读起来不至于堆满 `aipy::fsutil::` 前缀。
//
// ── 之前是什么样 ──
//
// `assoc_keys.cpp` 与 `assoc_paths.cpp` 各自写了一份逐字相同的
// `toWide`/`toUtf8`，都放在匿名 namespace 里，所以编译不冲突、行为也一致
// ——恰好一致。这种「两份恰好一样」最危险：哪天有人只改了其中一份，
// 症状是中文路径只在某几个导出函数上出乱码，排查方向会被引向
// 「注册表编码问题」而不是「转换代码抄错了」。
//
// 用 `inline` 而不是另开编译单元：它只有两行转发，不值得一个 `.obj`。
#pragma once

#include "aipy/fsutil.h"

#include <string>

#if defined(_WIN32)

namespace aipy {
namespace os_fileassoc {

inline std::wstring toWide(const std::string& utf8) {
  return fsutil::toNativePath(utf8);
}

inline std::string toUtf8(const std::wstring& wide) {
  return fsutil::toNativeUtf8(wide);
}

}  // namespace os_fileassoc
}  // namespace aipy

#endif
