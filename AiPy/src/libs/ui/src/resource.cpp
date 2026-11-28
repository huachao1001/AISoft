// `ui.load("main")` 的实现：从**自己的 exe** 里取布局并解析。
//
// ── 为什么要单独一个编译单元 ──
//
// 它依赖 `aipy/bytecode.h`（资源区的格式）与平台层（读自己的映像）。把这两件
// 事混进 `layout.cpp` 会让「解析 XML」与「资源在哪」纠缠在一起，而它们是两个
// 独立的失败模式：一个是 XML 写错、一个是打包时没把 `assets/` 收进去。
// 分开之后，错误消息也能分开说。
//
// ── 为什么找的是「自己的 exe」而不是磁盘上的 assets/ ──
//
// 交付形态是一个 exe。如果这里回退到「读脚本旁边的 assets/」，那么打包产物
// 在开发机上能跑、拷到别处就跑不了——而那种差异只在真正交付时才暴露。
// 所以只有一条路径：**资源必须在打包时进去**。开发期想看 XML 的效果就多打
// 一次包（一秒），换来「所见即所交付」。
//
// 对裸 launcher（`aipy_app.exe app.bc`）这条路径会失败并说清楚原因：那种
// 运行方式本来就没有资源区，不是配置问题。
#include "aipy/ui/layout.h"

#include "aipy/bytecode.h"

#include "native.h"
#include "resource_internal.h"

namespace aipy {
namespace ui {
namespace {

std::string joinNames(const std::vector<std::string>& names) {
  if (names.empty()) return "（一个都没有）";
  std::string out;
  for (std::size_t i = 0; i < names.size(); ++i) {
    if (i != 0) out += ", ";
    out += names[i];
  }
  return out;
}

}  // namespace

// 进程级缓存自己映像。
//
// 为什么缓存：一个窗口可能 `load()` 好几份布局（主界面 + 标题栏 + 对话框），
// 每份布局里的图标又要从同一份映像里取。每次重读几百 KB 的 exe 是纯浪费。
//
// 为什么用函数内静态而不是全局对象：静态局部变量的构造是线程安全的（C++11），
// 而 ui 的回调有可能从子线程里调进来（`threading` 会在后台线程跑脚本函数）。
bool selfImageBytes(const std::uint8_t** data, std::size_t* size) {
  static std::vector<std::uint8_t> image;
  static bool loaded = false;
  static bool ok = false;
  if (!loaded) {
    loaded = true;
    ok = native::readSelfImage(&image);
  }
  if (!ok || image.empty()) return false;
  *data = image.data();
  *size = image.size();
  return true;
}

bool loadResourceLayout(const std::string& name, ViewPtr* root,
                        std::string* error) {
  const std::uint8_t* image = nullptr;
  std::size_t imageSize = 0;
  if (!selfImageBytes(&image, &imageSize)) {
    *error = "ui.load: 读不到自己的可执行文件（裸 launcher 没有资源区）";
    return false;
  }

  bytecode::Resource resource;
  if (!bytecode::findResource(image, imageSize, name, &resource)) {
    *error = "ui.load: 产物里没有布局 '" + name + "'（有：" +
             joinNames(layoutResourceNames()) + "）";
    return false;
  }

  const std::string xml(reinterpret_cast<const char*>(resource.data),
                        resource.size);
  // 来源写成「资源名」而不是文件路径：报错时作者要找的是 assets/ 里那个
  // 同名文件，而路径在打包机上才有意义。
  return parseLayout(xml, "assets/" + name, root, error);
}

std::vector<std::string> layoutResourceNames() {
  const std::uint8_t* image = nullptr;
  std::size_t imageSize = 0;
  if (!selfImageBytes(&image, &imageSize)) return std::vector<std::string>();
  return bytecode::resourceNames(image, imageSize);
}

}  // namespace ui
}  // namespace aipy
