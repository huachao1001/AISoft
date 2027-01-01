// `os.filedialog` 的内部共用层：现代 COM 文件对话框的参数构造与结果转换。
//
// `open` / `save` / `folder` 都通过 `IFileOpenDialog` / `IFileSaveDialog` 弹出
// 资源管理器风格的现代对话框。它不属于任何单个函数，但也不是脚本可见的
// 能力，所以放头文件、只在本库内部包含。
//
// ── 为什么不用旧的 `GetOpenFileNameW` ──
//
// 旧 API 在 Win10/11 上仍会退回到 `OFN_EXPLORER` 风格的旧式对话框，尤其
// 是选目录时那套「先进入目录、再点选择文件夹」的勾当（靠子类化 + 通知钩子
// 拼出来）与现代资源管理器完全不像。`IFileDialog` 是 Vista 之后系统真正的
// 文件对话框，`FOS_PICKFOLDERS` 也直接支持选目录。
//
// ── COM 初始化 ──
//
// `IFileDialog` 是 COM 组件。AiPy 交付的是单个 exe，进程不一定初始化过
// COM；直接 `CoCreateInstance` 会得到 `CO_E_NOTINITIALIZED`，表现是「点了
// 没反应」。所以每个对话框入口先用 `ComScope` 做一次 `CoInitializeEx`：
//   - 未初始化：按 STA 初始化，离开作用域时 `CoUninitialize`；
//   - 已经是 STA（例如 Ui 进程）：返回 `S_FALSE`，仍按规则配对释放；
//   - 已经被别的模式初始化（MTA）：`RPC_E_CHANGED_MODE` 不算失败，也不
//     擅自 `CoUninitialize` 别人的计数，直接尝试创建对话框。
//
// ── 为什么这些 inline 全写在头里 ──
//
// 本库的导出函数各占一个 `.cpp`，它们都要用这几个工具。写成 `.cpp` 就是
// 跨 obj 调用（本项目关 `/GL`，实测每个调用点多一档开销），而这里的函数
// 全是十几行的薄封装——跨 obj 没有任何收益。
#pragma once

#include "aipy/fsutil.h"
#include "aipy/pylib.h"

#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#include <objbase.h>
#include <shobjidl.h>
#include <wrl/client.h>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "uuid.lib")
#endif

namespace aipy {
namespace filedialog {

// 本库只实现 Windows 外壳能力。别的平台上五个函数返回空值而不是链接失败
// ——`system.pylib` 是跨平台归档，某个模块只在一个平台有效时，另外两个
// 平台的构建不该因此挂掉。
#if defined(_WIN32)

inline std::wstring toWide(const std::string& text) {
  return aipy::fsutil::toNativePath(text);
}

inline std::string toUtf8(const wchar_t* text) {
  return aipy::fsutil::toNativeUtf8(text);
}

// 线程 COM 作用域：只释放自己成功拿到的那一份计数。`RPC_E_CHANGED_MODE`
// 表示线程已经被别人按别的套间模式初始化，不能也不该替别人收尾。
class ComScope {
 public:
  ComScope() {
    const HRESULT hr = CoInitializeEx(
        nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (hr == S_OK || hr == S_FALSE) {
      initialized_ = true;
      ok_ = true;
    } else if (hr == RPC_E_CHANGED_MODE) {
      // 线程已在 MTA：不拥有初始化权，但可沿用现有 COM 环境尝试。
      ok_ = true;
    }
  }
  ~ComScope() {
    if (initialized_) CoUninitialize();
  }
  ComScope(const ComScope&) = delete;
  ComScope& operator=(const ComScope&) = delete;

  bool ok() const { return ok_; }

 private:
  bool initialized_ = false;
  bool ok_ = false;
};

// ── 过滤器表：`["名称", "模式", "名称", "模式", ...]` ──
//
// `IFileDialog::SetFileTypes` 要的是 `COMDLG_FILTERSPEC` 数组，里面存的是
// 指向名称 / 模式的指针。所以文本必须先全部放进稳定存储，再生成指针表；
// 否则 vector 扩容会搬走字符串，留下悬空指针。
//
// 元素个数是奇数时最后那个名字没有配对的模式，直接丢掉：留着的话 Windows
// 会把下一个名字当模式用，下拉框里出现两个字面量拼在一起的怪东西。
//
// 为什么不用 `"文本文件|*.txt"` 这种分隔串：本语言没有 `%` 格式化、也没有
// 反转义，而路径里本来就可能出现 `|`——定好的转义规则脚本侧无法表达。
struct FilterList {
  std::vector<std::wstring> labels;
  std::vector<std::wstring> patterns;
  std::vector<COMDLG_FILTERSPEC> specs;

  void finalize() {
    specs.clear();
    specs.reserve(labels.size());
    for (std::size_t i = 0; i < labels.size(); ++i) {
      COMDLG_FILTERSPEC spec{};
      spec.pszName = labels[i].c_str();
      spec.pszSpec = patterns[i].c_str();
      specs.push_back(spec);
    }
  }
};

inline FilterList buildFilters(const aipy::Value& filters) {
  FilterList out;
  if (filters.isList()) {
    const aipy::Value::List& items = filters.asList();
    const std::size_t pairs = items.size() / 2;
    out.labels.reserve(pairs);
    out.patterns.reserve(pairs);
    for (std::size_t i = 0; i < pairs; ++i) {
      const std::string label = items[i * 2].toString();
      const std::string pattern = items[i * 2 + 1].toString();
      if (label.empty() && pattern.empty()) continue;
      out.labels.push_back(toWide(label));
      out.patterns.push_back(toWide(pattern));
    }
  }
  if (out.labels.empty()) {
    // 一个类型都没有时下拉框是空的，用户会以为对话框坏了。补一个「所有
    // 文件」，与系统默认一致。
    out.labels.push_back(L"所有文件");
    out.patterns.push_back(L"*.*");
  }
  out.finalize();
  return out;
}

inline void applyFilters(IFileDialog* dialog, const FilterList& filters) {
  if (filters.specs.empty()) return;
  dialog->SetFileTypes(static_cast<UINT>(filters.specs.size()),
                       filters.specs.data());
}

// 初值目录：解析成 shell item 再交给对话框。路径不存在 / 解析失败时静默
// 跳过，对话框退回系统的上次位置，而不是弹不出来。
inline void applyStartFolder(IFileDialog* dialog, const std::wstring& startDir) {
  if (startDir.empty()) return;
  Microsoft::WRL::ComPtr<IShellItem> folder;
  if (SUCCEEDED(SHCreateItemFromParsingName(
          startDir.c_str(), nullptr, IID_PPV_ARGS(&folder)))) {
    dialog->SetFolder(folder.Get());
  }
}

// 共同设置：标题、初值目录、既有的 FOS_* 选项。`FOS_NOCHANGEDIR` 不加时
// 对话框会顺手把本进程的当前目录改成用户选的那个——脚本之后再写相对路径
// 就落在别的地方了。
inline void applyCommon(IFileDialog* dialog, const std::wstring& title,
                        const std::wstring& startDir, DWORD flags) {
  if (!title.empty()) dialog->SetTitle(title.c_str());
  applyStartFolder(dialog, startDir);
  DWORD options = 0;
  if (SUCCEEDED(dialog->GetOptions(&options))) {
    dialog->SetOptions(options | flags);
  } else {
    dialog->SetOptions(flags);
  }
}

inline bool itemPath(IShellItem* item, std::string* out) {
  if (item == nullptr || out == nullptr) return false;
  PWSTR raw = nullptr;
  if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &raw)) || raw == nullptr) {
    return false;
  }
  *out = toUtf8(raw);
  CoTaskMemFree(raw);
  return !out->empty();
}

// 单个路径的对话框结果：空串或失败（含用户取消）返回 None。
//
// 取消不报错：它不是异常，写成错误会让每个调用点都要判一次「这是取消还是
// 真出错」，而这两者对脚本的处理是一样的——都是「没选」。
inline aipy::Value singleResult(IFileDialog* dialog) {
  Microsoft::WRL::ComPtr<IShellItem> item;
  if (FAILED(dialog->GetResult(&item))) return aipy::Value();
  std::string path;
  if (!itemPath(item.Get(), &path)) return aipy::Value();
  return aipy::Value(path);
}

// 多选结果：每个选中的 shell item 都取文件系统完整路径。取消或结果为空
// 返回 None；选中一个时也返回列表，与 `multi=True` 的调用约定一致。
inline aipy::Value multiResult(IFileOpenDialog* dialog) {
  Microsoft::WRL::ComPtr<IShellItemArray> items;
  if (FAILED(dialog->GetResults(&items)) || !items) return aipy::Value();
  DWORD count = 0;
  if (FAILED(items->GetCount(&count)) || count == 0) return aipy::Value();
  aipy::Value::List paths;
  paths.reserve(count);
  for (DWORD i = 0; i < count; ++i) {
    Microsoft::WRL::ComPtr<IShellItem> item;
    if (FAILED(items->GetItemAt(i, &item)) || !item) continue;
    std::string path;
    if (!itemPath(item.Get(), &path)) continue;
    paths.push_back(aipy::Value(path));
  }
  if (paths.empty()) return aipy::Value();
  return aipy::Value::list(std::move(paths));
}

inline bool showDialog(IFileDialog* dialog) {
  if (dialog == nullptr) return false;
  return SUCCEEDED(dialog->Show(GetActiveWindow()));
}

#endif  // _WIN32

}  // namespace filedialog
}  // namespace aipy
