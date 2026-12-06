// 打包器：把「安装器 + 清单 + 压缩后的载荷」合成一个成品安装包。
//
// 用法：
//   aiinstaller_pack --root <文件根目录> --out <产物.exe>
//                    [--manifest <setup.ini>] [--installer <setup.exe>]
//                    [--icon <icon.ico>] [--verbose]
//
// ── 它是一个独立工具，不认识任何具体应用 ──
//
// 两个缺省值就是为了「拷到任何地方都能用」：
//
//   --installer  省掉时取**本程序同目录**的 AiSetup.exe。发布形态是两个 exe
//                放在一起，于是拿到 dist 就能打包，不必知道安装器在哪。
//   --manifest   省掉时取 `<root>\setup.ini`：软件包里的清单按惯例就叫这个名字。
//
// 只写 `aiinstaller_pack --root D:\张三的软件 --out 张三Setup.exe` 就能出包。
//
// ── 顺序 ──
//
// 1. 读清单，列出要打包的文件并量出大小
// 2. 逐文件压缩（每块独立，安装时内存里只有一个文件）
// 3. 复制安装器，改资源（图标 + 版本），再**读回**
// 4. 把清单指定的图标加进产物资源区（`ui.icon()` 只从那里取）
// 5. 在资源区之前插入 [清单][压缩块…][AISETUP1]
//
// 第 3 步之后必须重新读回文件：`UpdateResource` 会重排 PE 映像，后面算插
// 入点要以新文件为准。
#include <windows.h>

#include <cstdio>
#include <cstring>
#include <io.h>
#include <string>
#include <vector>

#include "AiInstaller/archive.h"
#include "AiInstaller/manifest.h"

namespace {

// ── 输出 ──
//
// 不能用 fwprintf 写中文：程序跑在默认 C locale 下，宽字符转字节时会因为
// 目标 locale 表达不了中文而整体失败。自己转 UTF-8 再写；接控制台时走
// WriteConsoleW，避免中文乱码。
std::string toUtf8(const std::wstring& text) {
  if (text.empty()) return {};
  const int size = ::WideCharToMultiByte(CP_UTF8, 0, text.data(),
                                         static_cast<int>(text.size()), nullptr, 0,
                                         nullptr, nullptr);
  if (size <= 0) return {};
  std::string out(static_cast<size_t>(size), '\0');
  ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                        out.data(), size, nullptr, nullptr);
  return out;
}

std::wstring toWide(const std::string& text) {
  if (text.empty()) return {};
  const int size = ::MultiByteToWideChar(CP_UTF8, 0, text.data(),
                                         static_cast<int>(text.size()), nullptr, 0);
  if (size <= 0) return {};
  std::wstring out(static_cast<size_t>(size), L'\0');
  ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                        out.data(), size);
  return out;
}

void writeToStream(FILE* stream, const std::wstring& text) {
  if (stream == stderr) ::fflush(stdout);
  const HANDLE handle = reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(stream)));
  DWORD mode = 0;
  if (handle != INVALID_HANDLE_VALUE && ::GetConsoleMode(handle, &mode)) {
    DWORD written = 0;
    ::WriteConsoleW(handle, text.c_str(), static_cast<DWORD>(text.size()), &written,
                    nullptr);
  } else {
    const std::string bytes = toUtf8(text);
    ::fwrite(bytes.data(), 1, bytes.size(), stream);
  }
  ::fflush(stream);
}

void writeOut(const std::wstring& text) { writeToStream(stdout, text); }
void writeError(const std::wstring& text) { writeToStream(stderr, text + L"\n"); }

// ── 命令行 ──

// 路径拼接与「本程序在哪」都放在命令行解析之前：给 `--installer` 兜底要用。
std::wstring joinPath(const std::wstring& dir, const std::wstring& name) {
  if (dir.empty()) return name;
  if (dir.back() == L'\\' || dir.back() == L'/') return dir + name;
  return dir + L"\\" + name;
}

// 本程序自己所在目录。用来给 `--installer` 兜底：发布形态下两个 exe 是
// 并排放的，`aiinstaller_pack` 能找到旁边的 `AiSetup.exe`。
std::wstring moduleDir() {
  wchar_t path[MAX_PATH] = {};
  const DWORD size = ::GetModuleFileNameW(nullptr, path, MAX_PATH);
  if (size == 0 || size >= MAX_PATH) return {};
  std::wstring full(path, size);
  const size_t slash = full.find_last_of(L"\\/");
  return slash == std::wstring::npos ? std::wstring() : full.substr(0, slash);
}

struct Options {
  std::wstring installer;
  std::wstring manifest;
  std::wstring root;
  std::wstring out;
  std::wstring icon;
  bool verbose = false;
};

bool takeValue(const std::vector<std::wstring>& args, size_t& i,
               const std::wstring& name, std::wstring& target) {
  const std::wstring& arg = args[i];
  if (arg == name) {
    if (i + 1 >= args.size()) {
      writeError(L"参数缺少取值：" + name);
      return false;
    }
    target = args[++i];
    return true;
  }
  const std::wstring prefix = name + L"=";
  if (arg.rfind(prefix, 0) == 0) {
    target = arg.substr(prefix.size());
    return true;
  }
  return false;
}

bool parseOptions(const std::vector<std::wstring>& args, Options& out) {
  for (size_t i = 1; i < args.size(); ++i) {
    const std::wstring& arg = args[i];
    if (arg == L"--verbose") {
      out.verbose = true;
      continue;
    }
    if (takeValue(args, i, L"--installer", out.installer)) continue;
    if (takeValue(args, i, L"--manifest", out.manifest)) continue;
    if (takeValue(args, i, L"--root", out.root)) continue;
    if (takeValue(args, i, L"--out", out.out)) continue;
    if (takeValue(args, i, L"--icon", out.icon)) continue;
    writeError(L"未知参数：" + arg +
               L"\n\n用法：\n  aiinstaller_pack --root <软件包目录> --out <产物.exe>"
               L"\n                 [--manifest <setup.ini>] [--installer <setup.exe>]"
               L"\n                 [--icon <icon.ico>] [--verbose]"
               L"\n\n  --manifest  默认 <root>\\setup.ini"
               L"\n  --installer 默认本程序同目录的 AiSetup.exe");
    return false;
  }
  if (out.root.empty() || out.out.empty()) {
    writeError(L"缺少必需参数：--root --out\n"
               L"  --root  软件包目录（里面的 setup.ini 与文件就是要装的东西）\n"
               L"  --out   产物路径");
    return false;
  }

  // 缺省值只在这里补，两个都能省：这就是「独立工具」的全部要求——拿到
  // dist 目录、知道软件在哪，就能出包。
  if (out.manifest.empty()) out.manifest = joinPath(out.root, L"setup.ini");
  if (out.installer.empty()) out.installer = joinPath(moduleDir(), L"AiSetup.exe");
  return true;
}

// ── 文件读写 ──

bool readWholeFile(const std::wstring& path, std::vector<uint8_t>& out) {
  HANDLE handle = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER size{};
  if (!::GetFileSizeEx(handle, &size)) {
    ::CloseHandle(handle);
    return false;
  }
  out.resize(static_cast<size_t>(size.QuadPart));
  size_t offset = 0;
  while (offset < out.size()) {
    DWORD got = 0;
    const DWORD want = static_cast<DWORD>(out.size() - offset);
    if (!::ReadFile(handle, out.data() + offset, want, &got, nullptr) || got == 0) {
      ::CloseHandle(handle);
      return false;
    }
    offset += got;
  }
  ::CloseHandle(handle);
  return true;
}

bool writeWholeFile(const std::wstring& path, const std::vector<uint8_t>& data) {
  HANDLE handle = ::CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE) return false;
  size_t offset = 0;
  while (offset < data.size()) {
    DWORD put = 0;
    const DWORD want = static_cast<DWORD>(data.size() - offset);
    if (!::WriteFile(handle, data.data() + offset, want, &put, nullptr) || put == 0) {
      ::CloseHandle(handle);
      return false;
    }
    offset += put;
  }
  ::CloseHandle(handle);
  return true;
}

bool fileSize(const std::wstring& path, uint64_t& out) {
  WIN32_FILE_ATTRIBUTE_DATA info{};
  if (!::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info)) return false;
  out = (static_cast<uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
  return true;
}

uint16_t readU16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

// ── 图标改写（PE 资源段）──

struct IconImage {
  uint8_t width = 0;
  uint8_t height = 0;
  uint8_t colorCount = 0;
  uint16_t planes = 0;
  uint16_t bitCount = 0;
  std::vector<uint8_t> data;
};

bool parseIco(const std::vector<uint8_t>& ico, std::vector<IconImage>& out) {
  if (ico.size() < 6) return false;
  if (readU16(ico.data()) != 0) return false;
  if (readU16(ico.data() + 2) != 1) return false;
  const uint16_t count = readU16(ico.data() + 4);
  if (count == 0 || ico.size() < 6 + static_cast<size_t>(count) * 16) return false;
  for (uint16_t i = 0; i < count; ++i) {
    const uint8_t* entry = ico.data() + 6 + static_cast<size_t>(i) * 16;
    IconImage image;
    image.width = entry[0];
    image.height = entry[1];
    image.colorCount = entry[2];
    image.planes = readU16(entry + 4);
    image.bitCount = readU16(entry + 6);
    const uint32_t bytes = AiInstaller::readU32(entry + 8);
    const uint32_t offset = AiInstaller::readU32(entry + 12);
    if (offset > ico.size() || bytes > ico.size() - offset) return false;
    image.data.assign(ico.begin() + offset, ico.begin() + offset + bytes);
    out.push_back(std::move(image));
  }
  return true;
}

BOOL CALLBACK enumResName(HMODULE module, LPCWSTR type, LPWSTR name, LONG_PTR param) {
  (void)module;
  (void)type;
  auto* names = reinterpret_cast<std::vector<std::wstring>*>(param);
  if (reinterpret_cast<ULONG_PTR>(name) >> 16) names->push_back(name);
  return TRUE;
}

bool applyIcon(const std::wstring& exePath, const std::wstring& iconPath) {
  std::vector<uint8_t> ico;
  if (!readWholeFile(iconPath, ico)) {
    writeError(L"读不出图标：" + iconPath);
    return false;
  }
  std::vector<IconImage> images;
  if (!parseIco(ico, images)) {
    writeError(L"图标文件格式不对（需要 .ico）：" + iconPath);
    return false;
  }

  std::vector<std::wstring> oldGroups;
  HMODULE module = ::LoadLibraryExW(exePath.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE);
  if (module) {
    ::EnumResourceNamesW(module, RT_GROUP_ICON, &enumResName,
                         reinterpret_cast<LONG_PTR>(&oldGroups));
    ::FreeLibrary(module);
  }

  HANDLE update = ::BeginUpdateResourceW(exePath.c_str(), FALSE);
  if (!update) {
    writeError(L"无法打开资源句柄：" + exePath);
    return false;
  }
  const WORD lang = MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL);
  for (const std::wstring& name : oldGroups) {
    ::UpdateResourceW(update, RT_GROUP_ICON, name.c_str(), lang, nullptr, 0);
  }
  for (size_t i = 0; i < images.size(); ++i) {
    const WORD id = static_cast<WORD>(i + 1);
    ::UpdateResourceW(update, RT_ICON, MAKEINTRESOURCEW(id), lang,
                      const_cast<uint8_t*>(images[i].data.data()),
                      static_cast<DWORD>(images[i].data.size()));
  }

  std::vector<uint8_t> group(6, 0);
  group[2] = 1;
  group[4] = static_cast<uint8_t>(images.size() & 0xFF);
  group[5] = static_cast<uint8_t>((images.size() >> 8) & 0xFF);
  for (size_t i = 0; i < images.size(); ++i) {
    const IconImage& image = images[i];
    const WORD id = static_cast<WORD>(i + 1);
    group.push_back(image.width);
    group.push_back(image.height);
    group.push_back(image.colorCount);
    group.push_back(0);
    group.push_back(static_cast<uint8_t>(image.planes & 0xFF));
    group.push_back(static_cast<uint8_t>((image.planes >> 8) & 0xFF));
    group.push_back(static_cast<uint8_t>(image.bitCount & 0xFF));
    group.push_back(static_cast<uint8_t>((image.bitCount >> 8) & 0xFF));
    const uint32_t bytes = static_cast<uint32_t>(image.data.size());
    AiInstaller::appendU32(group, bytes);
    group.push_back(static_cast<uint8_t>(id & 0xFF));
    group.push_back(static_cast<uint8_t>((id >> 8) & 0xFF));
  }
  const bool ok = ::UpdateResourceW(update, RT_GROUP_ICON, MAKEINTRESOURCEW(1), lang,
                                    const_cast<uint8_t*>(group.data()),
                                    static_cast<DWORD>(group.size())) != FALSE;
  if (!::EndUpdateResourceW(update, FALSE)) {
    writeError(L"提交图标资源失败：" + exePath);
    return false;
  }
  return ok;
}

// ── 版本资源 ──

class VersionBlob {
 public:
  void begin(const std::wstring& fileVersion, const std::wstring& productVersion) {
    putWord(0);
    putWord(52);
    putWord(0);
    putString(L"VS_VERSION_INFO");
    align();
    putDword(0xFEEF04BD);
    putDword(0x00010000);
    putVersion(fileVersion);
    putVersion(productVersion);
    putDword(0x3F);
    putDword(0);
    putDword(0x40004);
    putDword(1);
    putDword(0);
    putDword(0);
    putDword(0);
    align();
  }
  void beginStringFileInfo() {
    stringInfoOffset_ = bytes_.size();
    putWord(0);
    putWord(0);
    putWord(1);
    putString(L"StringFileInfo");
    align();
  }
  void beginLanguageBlock(const std::wstring& lang) {
    langOffset_ = bytes_.size();
    putWord(0);
    putWord(0);
    putWord(1);
    putString(lang);
    align();
  }
  void addString(const std::wstring& key, const std::wstring& value) {
    if (value.empty()) return;
    const size_t start = bytes_.size();
    putWord(0);
    putWord(static_cast<WORD>(value.size() + 1));
    putWord(1);
    putString(key);
    align();
    for (const wchar_t c : value) putWord(static_cast<WORD>(c));
    putWord(0);
    align();
    patchLength(start, bytes_.size() - start);
  }
  void endLanguageBlock() {
    if (langOffset_) patchLength(langOffset_, bytes_.size() - langOffset_);
  }
  void endStringFileInfo() {
    if (stringInfoOffset_) patchLength(stringInfoOffset_, bytes_.size() - stringInfoOffset_);
  }
  std::vector<uint8_t> finish() {
    patchLength(0, bytes_.size());
    return bytes_;
  }

 private:
  void putWord(uint16_t value) {
    bytes_.push_back(static_cast<uint8_t>(value & 0xFF));
    bytes_.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
  }
  void putDword(uint32_t value) {
    for (int i = 0; i < 4; ++i) bytes_.push_back(static_cast<uint8_t>((value >> (i * 8)) & 0xFF));
  }
  void putString(const std::wstring& text) {
    for (const wchar_t c : text) putWord(static_cast<uint16_t>(c));
    putWord(0);
  }
  void align() {
    while (bytes_.size() % 4) bytes_.push_back(0);
  }
  void putVersion(const std::wstring& text) {
    unsigned parts[4] = {0, 0, 0, 0};
    size_t index = 0;
    unsigned value = 0;
    bool any = false;
    for (const wchar_t c : text) {
      if (c >= L'0' && c <= L'9') {
        value = value * 10 + static_cast<unsigned>(c - L'0');
        any = true;
      } else if (c == L'.' && index < 3) {
        parts[index++] = value;
        value = 0;
        any = false;
      }
    }
    if (any && index < 4) parts[index] = value;
    for (const unsigned part : parts) putWord(static_cast<uint16_t>(part));
  }
  void patchLength(size_t offset, size_t length) {
    const uint16_t value = static_cast<uint16_t>(length);
    bytes_[offset] = static_cast<uint8_t>(value & 0xFF);
    bytes_[offset + 1] = static_cast<uint8_t>((value >> 8) & 0xFF);
  }

  std::vector<uint8_t> bytes_;
  size_t stringInfoOffset_ = 0;
  size_t langOffset_ = 0;
};

BOOL CALLBACK enumResLang(HMODULE module, LPCWSTR type, LPCWSTR name, WORD lang,
                          LONG_PTR param) {
  (void)module;
  (void)type;
  (void)name;
  reinterpret_cast<std::vector<WORD>*>(param)->push_back(lang);
  return TRUE;
}

bool applyVersionInfo(const std::wstring& exePath, const AiInstaller::Manifest& manifest,
                      const std::wstring& originalName) {
  VersionBlob blob;
  blob.begin(manifest.version, manifest.version);
  blob.beginStringFileInfo();
  blob.beginLanguageBlock(L"080404B0");
  blob.addString(L"CompanyName", manifest.publisher.empty() ? manifest.displayName
                                                            : manifest.publisher);
  blob.addString(L"FileDescription", manifest.displayName + L" 安装程序");
  blob.addString(L"FileVersion", manifest.version);
  blob.addString(L"InternalName", originalName);
  blob.addString(L"OriginalFilename", originalName);
  blob.addString(L"ProductName", manifest.displayName);
  blob.addString(L"ProductVersion", manifest.version);
  blob.endLanguageBlock();
  blob.endStringFileInfo();

  const std::vector<uint8_t> data = blob.finish();
  HANDLE update = ::BeginUpdateResourceW(exePath.c_str(), FALSE);
  if (!update) return false;
  const WORD lang = MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL);
  std::vector<WORD> existingLangs;
  HMODULE module = ::LoadLibraryExW(exePath.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE);
  if (module) {
    ::EnumResourceLanguagesW(module, RT_VERSION, MAKEINTRESOURCEW(1), &enumResLang,
                             reinterpret_cast<LONG_PTR>(&existingLangs));
    ::FreeLibrary(module);
  }
  for (const WORD existing : existingLangs) {
    if (existing == lang) continue;
    ::UpdateResourceW(update, RT_VERSION, MAKEINTRESOURCEW(1), existing, nullptr, 0);
  }
  const bool ok = ::UpdateResourceW(update, RT_VERSION, MAKEINTRESOURCEW(1), lang,
                                    const_cast<uint8_t*>(data.data()),
                                    static_cast<DWORD>(data.size())) != FALSE;
  if (!::EndUpdateResourceW(update, FALSE)) return false;
  return ok;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  const std::vector<std::wstring> args(argv, argv + argc);
  Options options;
  if (!parseOptions(args, options)) return 2;

  // 1. 读源清单（只有 path，没有 offset/size）。
  std::vector<uint8_t> manifestBytes;
  if (!readWholeFile(options.manifest, manifestBytes)) {
    writeError(L"读不出清单：" + options.manifest);
    return 1;
  }
  AiInstaller::Manifest manifest;
  std::wstring error;
  const std::string manifestText(manifestBytes.begin(), manifestBytes.end());
  if (!AiInstaller::parseManifest(toWide(manifestText), manifest, error)) {
    writeError(L"清单无效：" + error);
    return 1;
  }
  if (manifest.files.empty()) {
    writeError(L"清单里没有任何文件");
    return 1;
  }

  // 2. 逐文件压缩。offset 相对载荷区起点，packed 是压缩后的字节数。
  std::vector<std::vector<uint8_t>> blocks;
  blocks.reserve(manifest.files.size());
  uint64_t offset = 0;
  for (AiInstaller::ManifestFile& file : manifest.files) {
    const std::wstring source = joinPath(options.root, file.path);
    std::vector<uint8_t> raw;
    if (!readWholeFile(source, raw)) {
      writeError(L"读不出待打包文件：" + source);
      return 1;
    }
    std::vector<uint8_t> packed;
    if (!AiInstaller::compressBuffer(raw.data(), raw.size(), packed)) {
      writeError(L"压缩失败：" + source);
      return 1;
    }
    file.offset = offset;
    file.size = raw.size();
    file.packedSize = packed.size();
    offset += packed.size();
    if (options.verbose) {
      writeOut(L"  " + file.path + L"  " + std::to_wstring(raw.size()) + L" → " +
               std::to_wstring(packed.size()) + L" 字节\n");
    }
    blocks.push_back(std::move(packed));
  }

  // 3. 复制安装器。原件永远不动。
  std::vector<uint8_t> image;
  if (!readWholeFile(options.installer, image)) {
    writeError(L"读不出安装器：" + options.installer);
    return 1;
  }

  // 4. 先定位追加区起点，并把它整段**存下来**。
  //
  // ── 为什么必须存下来再改资源 ──
  //
  // 实测 `UpdateResource` 会按节表重写整个 PE 映像，追加在映像之后的字节码
  // 与索引整段丢失（1235651 字节的文件变成 1206272，`AIPYAPP1` 索引也没了）。
  // 而改图标与版本信息又必须做，所以顺序是「剪下尾巴 → 改资源 → 接回尾巴」。
  uint64_t tailStart = 0;
  if (!AiInstaller::findBundleStart(image, &tailStart)) {
    writeError(L"安装器不是 AiPy 打包产物（找不到 AIPYAPP1 索引）");
    return 1;
  }
  const std::vector<uint8_t> tail(image.begin() + static_cast<std::ptrdiff_t>(tailStart),
                                  image.end());

  if (!writeWholeFile(options.out, image)) {
    writeError(L"写不出产物：" + options.out);
    return 1;
  }

  const bool wantIcon = !options.icon.empty();
  const size_t slash = options.out.find_last_of(L"\\/");
  const std::wstring originalName =
      slash == std::wstring::npos ? options.out : options.out.substr(slash + 1);
  bool resourcesChanged = false;
  if (wantIcon) {
    if (applyIcon(options.out, options.icon)) {
      resourcesChanged = true;
    } else {
      writeError(L"图标替换失败，继续生成安装包");
    }
  }
  if (applyVersionInfo(options.out, manifest, originalName)) {
    resourcesChanged = true;
  } else {
    writeError(L"版本信息写入失败，继续生成安装包");
  }

  // 5. 改完资源读回，再接回尾巴。没改过资源就不必重读——那样还能省一次
  //    整文件拷贝，顺便让「没有图标也没有版本信息」的产物与输入逐字节相同。
  if (resourcesChanged) {
    if (!readWholeFile(options.out, image)) {
      writeError(L"改完资源后读不回产物：" + options.out);
      return 1;
    }
  }
  image.insert(image.end(), tail.begin(), tail.end());

  // 6. 清单指定的图标进资源区——`ui.icon()` 只从那里取。这一步只动追加区，
  //    不碰 PE 节表，所以放在接回尾巴之后是安全的。
  std::string resourceError;
  if (!manifest.icon.empty()) {
    const std::wstring iconPath = joinPath(options.root, manifest.icon);
    std::vector<uint8_t> iconBytes;
    if (!readWholeFile(iconPath, iconBytes)) {
      writeError(L"读不出清单指定的图标：" + iconPath);
      return 1;
    }
    const size_t dot = manifest.icon.find_last_of(L'.');
    const std::wstring stem =
        dot == std::wstring::npos ? manifest.icon : manifest.icon.substr(0, dot);
    if (!AiInstaller::addResource(image, toUtf8(stem), iconBytes, resourceError)) {
      writeError(L"无法把图标写进资源区：" + toWide(resourceError));
      return 1;
    }
  }

  // 7. 资源区长度可能变了，重新定位插入点。
  uint64_t insertAt = 0;
  if (!AiInstaller::findBundleStart(image, &insertAt)) {
    writeError(L"资源区改写后不再是有效的 AiPy 产物");
    return 1;
  }

  const std::wstring formatted = AiInstaller::formatManifest(manifest);
  const std::string manifestUtf8 = toUtf8(formatted);

  std::vector<uint8_t> block(manifestUtf8.begin(), manifestUtf8.end());
  uint64_t payloadSize = 0;
  for (const auto& packed : blocks) {
    block.insert(block.end(), packed.begin(), packed.end());
    payloadSize += packed.size();
  }

  block.insert(block.end(), AiInstaller::kPackageMagic,
               AiInstaller::kPackageMagic + sizeof(AiInstaller::kPackageMagic));
  AiInstaller::appendU32(block, AiInstaller::kFormatVersion);
  AiInstaller::appendU32(block, static_cast<uint32_t>(manifestUtf8.size()));
  AiInstaller::appendU64(block, insertAt);
  AiInstaller::appendU64(block, manifestUtf8.size() + payloadSize);
  AiInstaller::appendU64(block, manifest.files.size());

  // 8. 插到资源区之前：字节码与索引一起后移，相对位置不变。
  image.insert(image.begin() + static_cast<std::ptrdiff_t>(insertAt), block.begin(),
               block.end());

  if (!writeWholeFile(options.out, image)) {
    writeError(L"写不出产物：" + options.out);
    return 1;
  }
  if (options.verbose) {
    writeOut(L"已生成 " + options.out + L"（" +
             std::to_wstring(static_cast<unsigned long long>(image.size())) +
             L" 字节，" + std::to_wstring(manifest.files.size()) + L" 个文件）\n");
  }
  return 0;
}
