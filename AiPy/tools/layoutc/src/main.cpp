// `layoutc` 的入口：把布局 XML 编译成运行期只认的二进制布局。
//
// ── 为什么单独一个可执行文件 ──
//
// 「XML 在运行期不存在」这件事需要一个**能看见的**工具来兑现。如果只有
// `pcc --exe` 内部偷偷编译，作者改完 XML 想让界面变，只能重打整个包；而且
// 「布局编译是不是真的发生了」也就没有可断言的形式。
//
// 所以两个入口共用同一份编译器代码：
//
//     pcc --exe app.py app.exe     自动把 assets/*.xml 编译后嵌进产物
//     layoutc assets/main.xml main.layout   单独编译一份，可肉眼比对
//
// ── 为什么读文件用 fopen 而不是 iostream ──
//
// 与 launcher 同一条理由（AGENTS.md 铁律十）：`<fstream>` 会把整套 locale 与
// 格式化机器拖进产物，而这里只需要「把一个文件读进内存」。
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "layoutc/compiler.h"
#include "layoutc/format.h"
#include "layoutc/vocabulary.h"

namespace {

bool readWholeFile(const std::string& path, std::string* out) {
  std::FILE* handle = std::fopen(path.c_str(), "rb");
  if (handle == nullptr) return false;
  std::string data;
  char buffer[64 * 1024];
  for (;;) {
    const std::size_t read = std::fread(buffer, 1, sizeof(buffer), handle);
    if (read == 0) break;
    data.append(buffer, read);
  }
  std::fclose(handle);
  *out = std::move(data);
  return true;
}

bool writeWholeFile(const std::string& path,
                    const std::vector<std::uint8_t>& bytes) {
  std::FILE* handle = std::fopen(path.c_str(), "wb");
  if (handle == nullptr) return false;
  const std::size_t written =
      std::fwrite(bytes.data(), 1, bytes.size(), handle);
  std::fclose(handle);
  return written == bytes.size();
}

// `layoutc --dump <file.layout>`：把二进制布局按人看得懂的形式打出来。
//
// 为什么需要它：「编译之后界面不对」有两种完全不同的原因——XML 读错了，
// 或者读端按错的偏移解析。前者看编译报错，后者只能看产物里到底写了什么。
// 有了 dump，「产物里有没有那条属性」就是一句 grep 能回答的事。
bool dumpLayout(const std::string& path) {
  std::string bytes;
  if (!readWholeFile(path, &bytes)) {
    std::fprintf(stderr, "cannot read %s\n", path.c_str());
    return false;
  }
  const auto* data = reinterpret_cast<const std::uint8_t*>(bytes.data());
  if (bytes.size() < 8 || std::memcmp(data, layoutc::kLayoutMagic, 8) != 0) {
    std::fprintf(stderr, "%s is not a compiled layout (bad magic)\n",
                 path.c_str());
    return false;
  }
  std::size_t at = 8;
  auto u32 = [&]() -> std::uint32_t {
    std::uint32_t value = 0;
    for (int i = 0; i < 4 && at < bytes.size(); ++i) {
      value |= static_cast<std::uint32_t>(data[at++]) << (i * 8);
    }
    return value;
  };
  auto text = [&]() -> std::string {
    const std::uint32_t length = u32();
    if (at + length > bytes.size()) return std::string();
    std::string value(reinterpret_cast<const char*>(data + at), length);
    at += length;
    return value;
  };

  const std::uint32_t count = u32();
  std::vector<std::string> pool;
  pool.reserve(count);
  for (std::uint32_t i = 0; i < count; ++i) pool.push_back(text());

  std::printf("strings %u\n", count);
  const std::uint32_t nodes = u32();
  std::printf("nodes %u\n", nodes);

  // 只打节点头与属性名 + 类型，不打值：值的可读形式与 XML 里的写法不必
  // 一致（`bold="true"` 存成 1），而 dump 的用途是「结构对不对」。
  int depth = 0;
  for (std::uint32_t i = 0; i < nodes && at + 4 <= bytes.size(); ++i) {
    const std::uint32_t kind = u32();
    const std::uint32_t textIndex = u32();
    const std::uint32_t attributes = u32();
    std::printf("%*s[%u] kind=%s text=%s\n", depth * 2, "", i,
                kind < pool.size() ? pool[kind].c_str() : "?",
                textIndex == layoutc::kNoIndex
                    ? "-"
                    : (textIndex < pool.size() ? pool[textIndex].c_str() : "?"));
    for (std::uint32_t a = 0; a < attributes; ++a) {
      const std::uint32_t name = u32();
      const auto type = static_cast<layoutc::ValueType>(data[at++]);
      switch (type) {
        case layoutc::ValueType::kString:
        case layoutc::ValueType::kStringList: {
          const std::uint32_t items = type == layoutc::ValueType::kString
                                          ? 1u
                                          : u32();
          std::printf("%*s  %s=", depth * 2, "",
                      name < pool.size() ? pool[name].c_str() : "?");
          for (std::uint32_t item = 0; item < items; ++item) {
            const std::uint32_t value = u32();
            std::printf("%s%s", item == 0 ? "" : ",",
                        value < pool.size() ? pool[value].c_str() : "?");
          }
          std::printf("\n");
          break;
        }
        case layoutc::ValueType::kInt:
        case layoutc::ValueType::kFloat:
          at += 8;
          std::printf("%*s  %s=<number>\n", depth * 2, "",
                      name < pool.size() ? pool[name].c_str() : "?");
          break;
        case layoutc::ValueType::kBool:
          ++at;
          std::printf("%*s  %s=<bool>\n", depth * 2, "",
                      name < pool.size() ? pool[name].c_str() : "?");
          break;
        case layoutc::ValueType::kSize: {
          const std::uint8_t form = data[at++];
          if (form == 0) {
            at += 8;
          } else {
            const std::uint32_t value = u32();
            std::printf("%*s  %s=%s\n", depth * 2, "",
                        name < pool.size() ? pool[name].c_str() : "?",
                        value < pool.size() ? pool[value].c_str() : "?");
            break;
          }
          std::printf("%*s  %s=<number>\n", depth * 2, "",
                      name < pool.size() ? pool[name].c_str() : "?");
          break;
        }
      }
    }
    const std::uint32_t children = u32();
    if (children > 0) {
      // dump 只做「结构对不对」，不重建深度：把 children 打出来足够与 XML
      // 对照。真正的嵌套正确性由运行期往返用例守着。
      std::printf("%*s  children=%u\n", depth * 2, "", children);
    }
  }
  return true;
}

void usage() {
  std::fprintf(stderr,
               "usage:\n"
               "  layoutc <layout.xml> <layout.bin>   编译一份布局\n"
               "  layoutc --dump <layout.bin>         打印布局内容（排错用）\n"
               "  layoutc --tags                      列出认得的标签与属性\n");
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    usage();
    return 2;
  }
  const std::string first = argv[1];

  if (first == "--dump") {
    if (argc < 3) {
      usage();
      return 2;
    }
    return dumpLayout(argv[2]) ? 0 : 1;
  }

  if (first == "--tags") {
    std::printf("tags: %s\n", layoutc::tagNames().c_str());
    std::printf("attributes: %s\n", layoutc::attributeNames().c_str());
    return 0;
  }

  if (argc < 3) {
    usage();
    return 2;
  }

  std::string source;
  if (!readWholeFile(first, &source)) {
    std::fprintf(stderr, "cannot read %s\n", first.c_str());
    return 2;
  }

  std::vector<std::uint8_t> bytes;
  std::string error;
  if (!layoutc::compileLayout(source, first, &bytes, &error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }
  if (!writeWholeFile(argv[2], bytes)) {
    std::fprintf(stderr, "cannot write %s\n", argv[2]);
    return 2;
  }
  std::printf("%s -> %s (%u bytes)\n", first.c_str(), argv[2],
              static_cast<unsigned>(bytes.size()));
  return 0;
}
