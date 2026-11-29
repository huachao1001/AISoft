// `ui.load("main")` 的实现：从**自己的 exe** 里取已编译的布局并建树。
//
// ── 为什么要单独一个编译单元 ──
//
// 它依赖 `aipy/bytecode.h`（资源区的格式）与平台层（读自己的映像）。把这两件
// 事混进解析器会让「读布局」与「资源在哪」纠缠在一起，而它们是两个独立的
// 失败模式：一个是布局编坏了、一个是打包时没把 `assets/` 收进去。分开之后，
// 错误消息也能分开说。
//
// ── 为什么找的是「自己的 exe」而不是磁盘上的 assets/ ──
//
// 交付形态是一个 exe。如果这里回退到「读脚本旁边的 assets/」，那么打包产物
// 在开发机上能跑、拷到别处就跑不了——而那种差异只在真正交付时才暴露。
// 所以只有一条路径：**资源必须在打包时进去**。
//
// ── 为什么没有 XML 回退 ──
//
// 早先这里读到的是一段 XML 原文，运行期解析。现在产物里存的是 `layoutc`
// 编译过的二进制布局，读端只认那一种格式。刻意不做「认不出来就当 XML 再试
// 一次」的回退：
//
//   * 那条路会把整个 XML 解析器留在运行期，而它正是这次要移走的东西；
//   * 两条路径并存时，「哪条在生效」取决于资源内容，而症状是「同一份 XML
//     在旧包里看着对、新包里错了」——那比一句明确的报错难查得多。
//
// 所以读到旧格式时明确说「这是未编译的布局」，并指出该怎么做。
#include "aipy/ui/layout.h"

#include "aipy/bytecode.h"

#include "layout/format.h"
#include "platform/native.h"
#include "layout/resource_internal.h"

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

  // 来源写成「资源名」而不是文件路径：报错时作者要找的是 assets/ 里那个
  // 同名源文件，而路径在打包机上才有意义。
  return parseCompiledLayout(resource.data, resource.size, "assets/" + name,
                             root, error);
}

std::vector<std::string> layoutResourceNames() {
  const std::uint8_t* image = nullptr;
  std::size_t imageSize = 0;
  if (!selfImageBytes(&image, &imageSize)) return std::vector<std::string>();
  return bytecode::resourceNames(image, imageSize);
}

}  // namespace ui
}  // namespace aipy
