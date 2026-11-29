// 布局的二进制格式：读端实现。格式与理由见 `format.h` 与
// `tools/layoutc/include/layoutc/format.h` 的文件头。
#include "layout/format.h"

#include <cstring>
#include <string>
#include <vector>

namespace aipy {
namespace ui {
namespace {

// 值类型标记。与 `layoutc::ValueType` 逐项对应。
enum class ValueType : std::uint8_t {
  kString = 0,
  kInt = 1,
  kFloat = 2,
  kBool = 3,
  kStringList = 4,
  kSize = 5,
};

// 嵌套深度上限。编译器那边也夹在同一个数上；两边取同一个值是为了让
// 「编译通过的布局一定能读」这件事成立。递归读取遇到构造出来的深树会直接
// 吃掉调用栈，而在 Windows 上那是「进程无声退出」。
constexpr int kMaxDepth = 64;

// 下标上限。产物是可信的（自己编译的），但一个写错的长度字段会让这层
// 按一个荒谬的计数去循环——夹一下，代价是两个比较。
constexpr std::uint32_t kMaxStrings = 65536;
constexpr std::uint32_t kMaxNodes = 65536;

class Cursor {
 public:
  Cursor(const std::uint8_t* data, std::size_t size)
      : data_(data), size_(size) {}

  bool ok() const { return ok_; }
  std::size_t offset() const { return at_; }

  std::uint8_t u8() {
    if (!require(1)) return 0;
    return data_[at_++];
  }

  std::uint32_t u32() {
    if (!require(4)) return 0;
    std::uint32_t value = 0;
    for (int i = 0; i < 4; ++i) {
      value |= static_cast<std::uint32_t>(data_[at_++]) << (i * 8);
    }
    return value;
  }

  std::int64_t i64() {
    if (!require(8)) return 0;
    std::uint64_t bits = 0;
    for (int i = 0; i < 8; ++i) {
      bits |= static_cast<std::uint64_t>(data_[at_++]) << (i * 8);
    }
    return static_cast<std::int64_t>(bits);
  }

  double f64() {
    if (!require(8)) return 0.0;
    std::uint64_t bits = 0;
    for (int i = 0; i < 8; ++i) {
      bits |= static_cast<std::uint64_t>(data_[at_++]) << (i * 8);
    }
    double value = 0.0;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
  }

  std::string text() {
    const std::uint32_t length = u32();
    if (!ok_ || !require(length)) return std::string();
    std::string value(reinterpret_cast<const char*>(data_ + at_), length);
    at_ += length;
    return value;
  }

 private:
  bool require(std::size_t count) {
    if (!ok_) return false;
    if (at_ + count > size_ || at_ + count < at_) {
      ok_ = false;
      return false;
    }
    return true;
  }

  const std::uint8_t* data_;
  std::size_t size_;
  std::size_t at_ = 0;
  bool ok_ = true;
};

struct Reader {
  Cursor cursor;
  std::vector<std::string> strings;
  std::string error;
  std::uint32_t nodesRead = 0;

  bool fail(const std::string& what) {
    if (error.empty()) error = what;
    return false;
  }

  // 字符串池下标 → 字符串。越界当成「格式损坏」而不是空串：空串会静默
  // 变成「没有这个属性」，而界面上少一块的症状最难定位。
  bool stringAt(std::uint32_t index, std::string* out) {
    if (index >= strings.size()) {
      return fail("布局格式损坏：字符串下标越界");
    }
    *out = strings[index];
    return true;
  }

  // 一个节点 → 一个控件 + 它的子树。
  ViewPtr readNode(const std::string& origin, int depth) {
    if (depth > kMaxDepth) {
      fail(origin + ": 布局嵌套过深（超过 " + std::to_string(kMaxDepth) +
           " 层）");
      return ViewPtr();
    }

    const std::uint32_t kindIndex = cursor.u32();
    const std::uint32_t textIndex = cursor.u32();
    const std::uint32_t attributeCount = cursor.u32();
    if (!cursor.ok()) {
      fail(origin + ": 布局格式损坏：节点头不完整");
      return ViewPtr();
    }

    std::string kind;
    if (!stringAt(kindIndex, &kind)) return ViewPtr();
    ++nodesRead;
    ViewPtr view = createView(kind);
    if (!view) {
      // 编译期已经用同一张表验过标签，所以走到这里说明编译器与运行期
      // 的控件清单不同步（库更新了、产物是旧的）。
      fail(origin + ": 控件种类 '" + kind +
           "' 这个版本不认识（产物比库旧？重新打包一次）");
      return ViewPtr();
    }

    // text 是节点头的字段，不是普通属性：文字是最常用的属性，不该为它
    // 查一次属性表。`kNoIndex` 表示「没写过 text」，与 `text=""` 不同。
    if (textIndex != kLayoutNoIndex) {
      std::string text;
      if (!stringAt(textIndex, &text)) return ViewPtr();
      view->setProperty("text", Value(text));
    }

    for (std::uint32_t i = 0; i < attributeCount; ++i) {
      const std::uint32_t nameIndex = cursor.u32();
      const auto type = static_cast<ValueType>(cursor.u8());
      if (!cursor.ok()) {
        fail(origin + ": 布局格式损坏：属性区不完整");
        return ViewPtr();
      }
      std::string name;
      if (!stringAt(nameIndex, &name)) return ViewPtr();

      switch (type) {
        case ValueType::kString: {
          const std::uint32_t index = cursor.u32();
          std::string value;
          if (!cursor.ok() || !stringAt(index, &value)) {
            fail(origin + ": 布局格式损坏：字符串属性越界");
            return ViewPtr();
          }
          view->setProperty(name, Value(value));
          break;
        }
        case ValueType::kInt: {
          const std::int64_t value = cursor.i64();
          if (!cursor.ok()) {
            fail(origin + ": 布局格式损坏：整数属性不完整");
            return ViewPtr();
          }
          view->setProperty(name, Value(static_cast<long long>(value)));
          break;
        }
        case ValueType::kFloat: {
          const double value = cursor.f64();
          if (!cursor.ok()) {
            fail(origin + ": 布局格式损坏：浮点属性不完整");
            return ViewPtr();
          }
          view->setProperty(name, Value(value));
          break;
        }
        case ValueType::kBool: {
          const std::uint8_t raw = cursor.u8();
          if (!cursor.ok()) {
            fail(origin + ": 布局格式损坏：布尔属性不完整");
            return ViewPtr();
          }
          view->setProperty(name, Value(raw != 0));
          break;
        }
        case ValueType::kStringList: {
          const std::uint32_t items = cursor.u32();
          if (!cursor.ok()) {
            fail(origin + ": 布局格式损坏：列表属性不完整");
            return ViewPtr();
          }
          Value::List list;
          for (std::uint32_t item = 0; item < items; ++item) {
            const std::uint32_t index = cursor.u32();
            std::string value;
            if (!cursor.ok() || !stringAt(index, &value)) {
              fail(origin + ": 布局格式损坏：列表元素越界");
              return ViewPtr();
            }
            list.push_back(Value(value));
          }
          view->setProperty(name, Value::list(std::move(list)));
          break;
        }
        case ValueType::kSize: {
          const std::uint8_t form = cursor.u8();
          if (!cursor.ok()) {
            fail(origin + ": 布局格式损坏：尺寸属性不完整");
            return ViewPtr();
          }
          if (form == 0) {
            const std::int64_t value = cursor.i64();
            if (!cursor.ok()) {
              fail(origin + ": 布局格式损坏：尺寸数值不完整");
              return ViewPtr();
            }
            view->setProperty(name, Value(static_cast<long long>(value)));
          } else {
            const std::uint32_t index = cursor.u32();
            std::string value;
            if (!cursor.ok() || !stringAt(index, &value)) {
              fail(origin + ": 布局格式损坏：尺寸关键字越界");
              return ViewPtr();
            }
            view->setProperty(name, Value(value));
          }
          break;
        }
        default:
          fail(origin + ": 布局格式损坏：未知的值类型 " +
               std::to_string(static_cast<int>(type)));
          return ViewPtr();
      }
    }

    const std::uint32_t childCount = cursor.u32();
    if (!cursor.ok()) {
      fail(origin + ": 布局格式损坏：子节点计数不完整");
      return ViewPtr();
    }
    for (std::uint32_t i = 0; i < childCount; ++i) {
      ViewPtr child = readNode(origin, depth + 1);
      if (!child) return ViewPtr();
      view->add(child);
    }
    return view;
  }
};

}  // namespace

bool isCompiledLayout(const std::uint8_t* data, std::size_t size) {
  return data != nullptr && size >= sizeof(kLayoutMagic) &&
         std::memcmp(data, kLayoutMagic, sizeof(kLayoutMagic)) == 0;
}

bool parseCompiledLayout(const std::uint8_t* data, std::size_t size,
                         const std::string& origin, ViewPtr* root,
                         std::string* error) {
  if (root == nullptr) return false;
  if (!isCompiledLayout(data, size)) {
    // 这一条是「旧包」的主要诊断。说得具体：它曾经是 XML 原文，报一句
    // 「格式不对」会让人去查资源名，而真正的原因是这个包没经过布局编译。
    *error = origin +
             ": 不是编译后的布局（不像是 XML 原文吗？布局要先经 layoutc "
             "编译，或用新版 pcc --exe 重新打包）";
    return false;
  }

  Reader reader{Cursor(data + sizeof(kLayoutMagic),
                       size - sizeof(kLayoutMagic)),
                {}, {}};
  const std::uint32_t stringCount = reader.cursor.u32();
  if (!reader.cursor.ok() || stringCount > kMaxStrings) {
    *error = origin + ": 布局格式损坏：字符串条数不合理";
    return false;
  }
  reader.strings.reserve(stringCount);
  for (std::uint32_t i = 0; i < stringCount; ++i) {
    std::string text = reader.cursor.text();
    if (!reader.cursor.ok()) {
      *error = origin + ": 布局格式损坏：字符串池被截断";
      return false;
    }
    reader.strings.push_back(std::move(text));
  }

  const std::uint32_t nodeCount = reader.cursor.u32();
  if (!reader.cursor.ok() || nodeCount == 0 || nodeCount > kMaxNodes) {
    *error = origin + ": 布局格式损坏：节点条数不合理";
    return false;
  }

  ViewPtr built = reader.readNode(origin, 0);
  if (!built) {
    *error = reader.error.empty() ? (origin + ": 布局格式损坏") : reader.error;
    return false;
  }
  // 读完根树之后不该还有剩余字节：有就说明节点数与实际记录不一致，那种
  // 产物多半是编译器写错，继续用会得到一棵缺了点什么树。
  //
  // 同时校验「真的读到了 nodeCount 棵」——读端按 childCount 递归，编译器
  // 按 children 写，两者一旦处分歧，这个数字就是最早能看出来的地方。
  if (reader.cursor.offset() != size - sizeof(kLayoutMagic)) {
    *error = origin + ": 布局格式损坏：节点记录之后还有多余字节";
    return false;
  }
  if (reader.nodesRead != nodeCount) {
    *error = origin + ": 布局格式损坏：节点计数与记录不一致";
    return false;
  }
  *root = built;
  return true;
}

}  // namespace ui
}  // namespace aipy
