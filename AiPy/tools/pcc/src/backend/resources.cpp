// `.res` 的写出。格式说明见头文件。
#include "pcc/backend/resources.h"

#include "pcc/backend/fsutil.h"

namespace pcc {
namespace {

// ── 资源类型号（WinUser.h 的 RT_*，这里不引 windows.h）──
constexpr std::uint32_t kRtIcon = 3;
constexpr std::uint32_t kRtGroupIcon = 14;
constexpr std::uint32_t kRtVersion = 16;

void putU8(std::vector<std::uint8_t>* out, std::uint32_t value) {
  out->push_back(static_cast<std::uint8_t>(value & 0xFF));
}

void putU16(std::vector<std::uint8_t>* out, std::uint32_t value) {
  putU8(out, value & 0xFF);
  putU8(out, (value >> 8) & 0xFF);
}

void putU32(std::vector<std::uint8_t>* out, std::uint32_t value) {
  putU16(out, value & 0xFFFF);
  putU16(out, (value >> 16) & 0xFFFF);
}

// 补到 4 字节边界。`.res` 里每条数据之后都要对齐。
void align4(std::vector<std::uint8_t>* out) {
  while (out->size() % 4 != 0) out->push_back(0);
}

void putWide(std::vector<std::uint8_t>* out, const std::wstring& text) {
  for (const wchar_t ch : text) putU16(out, static_cast<std::uint16_t>(ch));
}

// ── 版本信息 ──
//
// VS_VERSIONINFO 是自底向上拼的：每层的 wLength 要含全部子块，而子块长度
// 只有拼完才知道。所以先拼子块、再拼父块，最后把真实长度回填。
//
// 三个长度字段的含义不能混：
//   wLength       本块总字节数（**16 位**，含头、键、值、全部子块）
//   wValueLength  文本类型是字符数（含结尾 0），二进制类型是字节数
//   wType         1 = 文本，0 = 二进制
struct Block {
  std::wstring key;
  std::vector<std::uint8_t> value;
  std::uint16_t valueLength = 0;
  std::uint16_t type = 1;
  std::vector<std::uint8_t> children;
};

std::vector<std::uint8_t> encodeBlock(const Block& block) {
  std::vector<std::uint8_t> out;
  const std::size_t lengthAt = out.size();
  putU16(&out, 0);  // wLength 占位（下面回填）
  putU16(&out, block.valueLength);
  putU16(&out, block.type);
  putWide(&out, block.key);
  putU16(&out, 0);  // 键的结尾 0
  align4(&out);
  if (!block.value.empty()) {
    out.insert(out.end(), block.value.begin(), block.value.end());
    align4(&out);
  }
  out.insert(out.end(), block.children.begin(), block.children.end());
  // wLength 是 16 位：写两字节，不能拿 patchU32 —— 那会盖掉 valueLength
  // 与 type（症状是属性对话框显示空版本号）。
  const std::uint16_t length = static_cast<std::uint16_t>(out.size());
  out[lengthAt] = static_cast<std::uint8_t>(length & 0xFF);
  out[lengthAt + 1] = static_cast<std::uint8_t>((length >> 8) & 0xFF);
  return out;
}

Block textBlock(const std::wstring& key, const std::wstring& value) {
  Block block;
  block.key = key;
  putWide(&block.value, value);
  putU16(&block.value, 0);
  block.valueLength = static_cast<std::uint16_t>(value.size() + 1);
  block.type = 1;
  return block;
}

// "1.2.3.4" → 两个 DWORD（MS 存前两段、LS 存后两段）。
bool parseVersion(const std::string& text, std::uint32_t* ms,
                  std::uint32_t* ls) {
  std::uint32_t parts[4] = {0, 0, 0, 0};
  int index = 0;
  std::uint32_t current = 0;
  bool hasDigit = false;
  for (std::size_t i = 0; i <= text.size(); ++i) {
    const char ch = i < text.size() ? text[i] : '.';
    if (ch >= '0' && ch <= '9') {
      current = current * 10 + static_cast<std::uint32_t>(ch - '0');
      hasDigit = true;
      continue;
    }
    if (ch != '.') return false;
    if (!hasDigit) return false;
    if (index >= 4) return false;
    parts[index++] = current;
    current = 0;
    hasDigit = false;
  }
  // 少于四段就报错，不猜——「1.2」到底指 1.2.0.0 还是 1.0.2.0 没有答案。
  if (index != 4) return false;
  *ms = (parts[0] << 16) | (parts[1] & 0xFFFF);
  *ls = (parts[2] << 16) | (parts[3] & 0xFFFF);
  return true;
}

std::vector<std::uint8_t> makeVersionData(const std::string& version,
                                          const std::wstring& description) {
  std::uint32_t ms = 0;
  std::uint32_t ls = 0;
  parseVersion(version, &ms, &ls);

  Block fixed;
  putU32(&fixed.value, 0xFEEF04BD);  // dwSignature
  putU32(&fixed.value, 0x00010000);  // dwStrucVersion
  putU32(&fixed.value, ms);          // dwFileVersionMS
  putU32(&fixed.value, ls);          // dwFileVersionLS
  putU32(&fixed.value, ms);          // dwProductVersionMS
  putU32(&fixed.value, ls);          // dwProductVersionLS
  putU32(&fixed.value, 0x3F);        // dwFileFlagsMask
  putU32(&fixed.value, 0);           // dwFileFlags
  putU32(&fixed.value, 0x40004);     // dwFileOS = VOS_NT_WINDOWS32
  putU32(&fixed.value, 0x1);         // dwFileType = VFT_APP
  putU32(&fixed.value, 0);           // dwFileSubtype
  putU32(&fixed.value, 0);           // dwFileDateMS
  putU32(&fixed.value, 0);           // dwFileDateLS
  fixed.key = L"VS_VERSION_INFO";
  fixed.type = 0;  // 二进制
  fixed.valueLength = static_cast<std::uint16_t>(fixed.value.size());

  // 语言 0x0409（英语-美国）、代码页 0x04B0（Unicode）。键名是这两者的
  // 十六进制拼接，必须与 Translation 的值一致，否则属性对话框读不到。
  Block strings;
  strings.key = L"040904B0";
  strings.type = 1;
  const std::vector<std::uint8_t> a = encodeBlock(textBlock(L"FileDescription",
                                                            description));
  const std::vector<std::uint8_t> b =
      encodeBlock(textBlock(L"ProductName", description));
  const std::vector<std::uint8_t> c =
      encodeBlock(textBlock(L"FileVersion", utf8ToWide(version)));
  strings.children.insert(strings.children.end(), a.begin(), a.end());
  strings.children.insert(strings.children.end(), b.begin(), b.end());
  strings.children.insert(strings.children.end(), c.begin(), c.end());
  const std::vector<std::uint8_t> stringFileInfo =
      encodeBlock(Block{L"StringFileInfo", {}, 0, 1,
                        encodeBlock(strings)});

  Block translation;
  translation.key = L"Translation";
  translation.type = 0;  // 二进制
  putU16(&translation.value, 0x0409);
  putU16(&translation.value, 0x04B0);
  translation.valueLength = 4;
  const std::vector<std::uint8_t> varFileInfo =
      encodeBlock(Block{L"VarFileInfo", {}, 0, 1,
                        encodeBlock(translation)});

  fixed.children.insert(fixed.children.end(), stringFileInfo.begin(),
                        stringFileInfo.end());
  fixed.children.insert(fixed.children.end(), varFileInfo.begin(),
                        varFileInfo.end());
  return encodeBlock(fixed);
}

// ── 图标 ──
//
// `.ico` 文件 = ICONDIR（头 6 字节）+ n × ICONDIRENTRY（每个 16 字节）+
// n 张位图。资源里要拆成两层：每张位图进一个 RT_ICON，再用 RT_GROUP_ICON
// 说明「这个图标由哪几张、按什么顺序组成」。
struct IconEntry {
  std::uint8_t width = 0;
  std::uint8_t height = 0;
  std::uint8_t colorCount = 0;
  std::uint16_t planes = 1;
  std::uint16_t bitCount = 32;
  std::uint32_t bytes = 0;
  std::uint32_t offset = 0;
};

std::uint16_t readU16At(const std::vector<std::uint8_t>& d, std::size_t at) {
  return static_cast<std::uint16_t>(d[at] | (d[at + 1] << 8));
}

std::uint32_t readU32At(const std::vector<std::uint8_t>& d, std::size_t at) {
  return static_cast<std::uint32_t>(d[at]) |
         (static_cast<std::uint32_t>(d[at + 1]) << 8) |
         (static_cast<std::uint32_t>(d[at + 2]) << 16) |
         (static_cast<std::uint32_t>(d[at + 3]) << 24);
}

// 一个待写出的资源：类型、编号、数据。
struct Item {
  std::uint32_t type = 0;
  std::uint32_t id = 0;
  std::vector<std::uint8_t> data;
};

// 按 `.res` 的格式落地。
//
// ── 格式是**扁平条目序列**，不是目录树 ──
//
// 一开始按「32 字节空头 + 两层目录表」写，`CVTRES` 直接报 CVT1107
// 「文件无效或损坏」——那个结构是 PE 里 `.rsrc` 节的形态，不是 `.res`
// 源文件的形态。两者长得像、层级完全不同。
//
// 真正的 `.res` 是：
//
//   [条目 0]          头 32 字节（全 0，但类型与名字两格是 0xFFFF）
//   [条目 1]          头 32 字节 + 数据 + 4 字节对齐
//   ...
//
// 每条头 32 字节，字段顺序固定：
//
//   u32 DataSize       本条目数据字节数（不含头，也不含对齐填充）
//   u32 HeaderSize     恒为 32
//   u32 Type           资源类型：0x0000FFFF | (类型 << 16)
//   u32 Name           资源名：  0x0000FFFF | (编号 << 16)
//   u32 DataVersion
//   u32 MemoryFlags
//   u16 LanguageId
//   u16 Version
//   u32 Characteristics
//
// **两个容易写反的地方**（都靠与 `rc.exe` 的输出逐字节比对定下来）：
//
//   * 数字型标记 0xFFFF 在**低** 16 位，值在**高** 16 位。写成
//     `type | 0xFFFF0000` 会把 3 变成 0x0003FFFF，看起来只差字节序，
//     实际 CVTRES 读出来的是「类型 = 0x0003、名字 = 0xFFFF」，于是它去找
//     一个不存在的字符串偏移，报 CVT1103「无法读取文件」。
//   * 首条空条目的 Type / Name 也是 0xFFFF，不是 0。写 0 会让它被当成
//     「类型 0、名字 0 的资源」，而 CVTRES 期待那里是序列起点标记。
bool writeResFile(const std::string& path, const std::vector<Item>& items,
                  std::string* error) {
  std::vector<std::uint8_t> out;

  auto putHeader = [&out](std::uint32_t dataSize, std::uint32_t type,
                          std::uint32_t id, std::uint32_t memoryFlags,
                          std::uint16_t language) {
    putU32(&out, dataSize);
    putU32(&out, 32);  // HeaderSize 恒为 32
    // 数字型：低 16 位标记 0xFFFF，高 16 位才是值。
    putU32(&out, 0x0000FFFFu | (type << 16));
    putU32(&out, 0x0000FFFFu | (id << 16));
    putU32(&out, 0);            // DataVersion
    putU32(&out, memoryFlags);  // MemoryFlags
    putU16(&out, language);     // LanguageId
    putU16(&out, 0);            // Version
    putU32(&out, 0);            // Characteristics
  };

  // 首条空条目：只有 Type / Name 是 0xFFFF，其余全 0。
  putU32(&out, 0);         // DataSize
  putU32(&out, 32);        // HeaderSize
  putU32(&out, 0x0000FFFFu);  // Type
  putU32(&out, 0x0000FFFFu);  // Name
  putU32(&out, 0);
  putU32(&out, 0);
  putU16(&out, 0);
  putU16(&out, 0);
  putU32(&out, 0);

  for (const Item& item : items) {
    // MemoryFlags 与 LanguageId 的实际取值（与 `rc.exe` 逐字节对齐）：
    //   图标类型        0x04091030
    //   版本信息等其他  0x04091010
    // 低 16 位是 MOVEABLE|PURE 之类的加载语义，高 16 位里含语言 0x0409。
    // 另外 LanguageId 那一格也写 0x0409——两处都要，`rc.exe` 就是这么写的
    // （CVTRES 只读 LanguageId 那一格；低 16 位那半份不影响解析，但少写就
    // 与 rc 的输出不一致，而「产物比对」这项能力依赖逐字节相同）。
    const bool isIconType = item.type == kRtIcon || item.type == kRtGroupIcon;
    putHeader(static_cast<std::uint32_t>(item.data.size()), item.type, item.id,
              isIconType ? 0x04091030u : 0x04091010u, 0x0409);
    out.insert(out.end(), item.data.begin(), item.data.end());
    align4(&out);
  }

  if (!writeFileBytes(path, out)) {
    *error = "cannot write " + path;
    return false;
  }
  return true;
}

}  // namespace

bool writeResourceScript(const std::string& path, const std::string& iconPath,
                         const std::string& version,
                         const std::string& description, std::string* error) {
  std::vector<Item> items;

  if (!iconPath.empty()) {
    std::vector<std::uint8_t> ico;
    if (!readFileBytes(iconPath, &ico)) {
      *error = "cannot read icon " + iconPath;
      return false;
    }
    if (ico.size() < 6 || readU16At(ico, 2) != 1) {
      *error = iconPath + " is not an .ico file";
      return false;
    }
    const std::uint16_t count = readU16At(ico, 4);
    if (count == 0 || ico.size() < 6 + static_cast<std::size_t>(count) * 16) {
      *error = iconPath + " has a truncated icon directory";
      return false;
    }

    std::vector<IconEntry> entries(count);
    for (std::uint16_t i = 0; i < count; ++i) {
      const std::size_t at = 6 + static_cast<std::size_t>(i) * 16;
      IconEntry& entry = entries[i];
      entry.width = ico[at];
      entry.height = ico[at + 1];
      entry.colorCount = ico[at + 2];
      entry.planes = readU16At(ico, at + 4);
      entry.bitCount = readU16At(ico, at + 6);
      entry.bytes = readU32At(ico, at + 8);
      entry.offset = readU32At(ico, at + 12);
      if (static_cast<std::uint64_t>(entry.offset) + entry.bytes > ico.size()) {
        *error = iconPath + " has an out-of-range icon image";
        return false;
      }
      Item image;
      image.type = kRtIcon;
      // RT_ICON 的编号从 1 开始，与 GRPICONDIRENTRY 里的 id 对应。
      image.id = static_cast<std::uint32_t>(i) + 1;
      image.data.assign(ico.begin() + entry.offset,
                        ico.begin() + entry.offset + entry.bytes);
      items.push_back(image);
    }

    // GRPICONDIR：与 `.ico` 的头同构，只是每项 14 字节（少了 imageOffset，
    // 换成 2 字节的资源 id）。
    std::vector<std::uint8_t> group;
    putU16(&group, 0);      // reserved
    putU16(&group, 1);      // type = icon
    putU16(&group, count);  // count
    for (std::uint16_t i = 0; i < count; ++i) {
      const IconEntry& entry = entries[i];
      putU8(&group, entry.width);
      putU8(&group, entry.height);
      putU8(&group, entry.colorCount);
      putU8(&group, 0);
      putU16(&group, entry.planes);
      putU16(&group, entry.bitCount);
      putU32(&group, entry.bytes);
      putU16(&group, static_cast<std::uint32_t>(i) + 1);
    }
    Item main;
    main.type = kRtGroupIcon;
    main.id = 1;  // 1 是「主图标」，Windows 取它当 exe 的脸
    main.data = group;
    items.push_back(main);
  }

  if (!version.empty()) {
    Item info;
    info.type = kRtVersion;
    info.id = 1;
    info.data = makeVersionData(version, utf8ToWide(description));
    items.push_back(info);
  }

  if (items.empty()) {
    *error = "no icon and no version to embed";
    return false;
  }
  return writeResFile(path, items, error);
}

}  // namespace pcc
