// Desktop-to-desktop attachment snapshots. Only the sender resolves original
// paths. At the receiver, create new files under a private per-request folder.
#include "aipy/pylib.h"
#include <windows.h>
#include <wincrypt.h>
#include <algorithm>
#include <filesystem>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#pragma comment(lib, "Crypt32.lib")
#pragma comment(lib, "Ole32.lib")

namespace {
using aipy::Value;
namespace fs = std::filesystem;
constexpr DWORD kLimit = 1536 * 1024;
struct Budget {
  DWORD bytes = kLimit;
  int entries = 128;
};

void check(bool valid) {
  if (!valid) throw std::runtime_error("invalid attachment");
}

std::string text(const Value& value) {
  check(value.type() == Value::Type::kString);
  return value.asString();
}

fs::path component(const std::string& name) {
  check(!name.empty() && name.size() <= 240 && name != "." && name != ".." &&
        name.find_first_of("\\/:*?\"<>|") == std::string::npos &&
        name.back() != '.' && name.back() != ' ');
  for (unsigned char ch : name) check(ch >= 32);
  auto path = fs::u8path(name);
  check(path.filename() == path && !path.has_root_path());
  auto device = path.wstring();
  device.resize(std::min(device.size(), device.find_first_of(L". ")));
  CharUpperBuffW(device.data(), static_cast<DWORD>(device.size()));
  check(device != L"NUL" && device != L"CON" && device != L"AUX" && device != L"PRN" &&
        device != L"CONIN$" && device != L"CONOUT$" &&
        !(device.size() == 4 && (device.substr(0, 3) == L"COM" || device.substr(0, 3) == L"LPT") &&
          std::wstring_view(L"0123456789\u00b9\u00b2\u00b3").find(device[3]) != std::wstring_view::npos));
  return path;
}

std::string readFile(const fs::path& path, Budget& budget) {
  auto h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                       FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
  check(h != INVALID_HANDLE_VALUE);
  BY_HANDLE_FILE_INFORMATION info{};
  const bool ok = GetFileInformationByHandle(h, &info) && GetFileType(h) == FILE_TYPE_DISK &&
      !(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) &&
      !info.nFileSizeHigh && info.nFileSizeLow <= budget.bytes;
  std::vector<BYTE> data(ok ? info.nFileSizeLow : 0);
  DWORD got = 0;
  bool read = ok && (data.empty() || ReadFile(h, data.data(), info.nFileSizeLow, &got, nullptr));
  CloseHandle(h);
  check(read && got == data.size());
  if (!got) return {};
  budget.bytes -= got;
  DWORD chars = 0;
  DWORD flags = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
  check(CryptBinaryToStringA(data.data(), got, flags, nullptr, &chars) != FALSE);
  std::string result(chars, '\0');
  check(CryptBinaryToStringA(data.data(), got, flags, result.data(), &chars) != FALSE);
  result.resize(chars);
  return result;
}

// [name, base64] for a file, [name, children] for a directory. Never follow
// directory junctions, nor silently truncate an oversized directory.
Value pack(const fs::path& path, Budget& budget, int depth) {
  check(depth <= 12 && --budget.entries >= 0);
  auto name = path.filename().u8string();
  component(name);
  const auto flags = GetFileAttributesW(path.c_str());
  check(flags != INVALID_FILE_ATTRIBUTES && !(flags & FILE_ATTRIBUTE_REPARSE_POINT));
  if (!(flags & FILE_ATTRIBUTE_DIRECTORY))
    return Value::list({Value(name), Value(readFile(path, budget))});
  Value::List children;
  for (const auto& item : fs::directory_iterator(path)) {
    const auto attr = GetFileAttributesW(item.path().c_str());
    check(attr != INVALID_FILE_ATTRIBUTES);
    if ((attr & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        item.path().filename().wstring().front() == L'.') continue;
    children.push_back(pack(item.path(), budget, depth + 1));
  }
  return Value::list({Value(name), Value::list(std::move(children))});
}

Value sendFiles(const Value* args, int count) try {
  check(count == 1 && args[0].isList() && args[0].asList().size() <= 32);
  Value::List result;
  Budget budget;
  for (const auto& item : args[0].asList()) {
    auto path = fs::u8path(text(item));
    check(path.is_absolute() && path.has_filename());
    result.push_back(pack(path, budget, 0));
  }
  return Value::list(std::move(result));
} catch (...) { return {}; }

void writeFile(const fs::path& target, const std::string& content, Budget& budget) {
  check(content.size() <= (kLimit * 4 / 3 + 4) && content.size() % 4 == 0 &&
        content.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=") == std::string::npos);
  DWORD size = static_cast<DWORD>(content.size());
  std::vector<BYTE> bytes(size / 4 * 3);
  DWORD len = static_cast<DWORD>(bytes.size());
  if (size) check(CryptStringToBinaryA(content.data(), size, CRYPT_STRING_BASE64,
                                      bytes.data(), &len, nullptr, nullptr) != FALSE);
  check(len <= budget.bytes);
  budget.bytes -= len;
  auto h = CreateFileW(target.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                       FILE_ATTRIBUTE_TEMPORARY, nullptr);
  check(h != INVALID_HANDLE_VALUE);
  DWORD written = 0;
  bool ok = !len || WriteFile(h, bytes.data(), len, &written, nullptr);
  CloseHandle(h);
  check(ok && written == len);
}

fs::path unpack(const fs::path& parent, const Value& node, Budget& budget, int depth) {
  check(depth <= 12 && --budget.entries >= 0 && node.isList() && node.asList().size() == 2);
  auto dest = parent / component(text(node.asList()[0]));
  const auto& payload = node.asList()[1];
  if (payload.isList()) {
    check(fs::create_directory(dest));
    for (const auto& child : payload.asList()) unpack(dest, child, budget, depth + 1);
  } else {
    writeFile(dest, text(payload), budget);
  }
  return dest;
}

// Only these internally generated roots can be released. Never use a
// requester-supplied path as a cleanup target.
struct TempFiles {
  std::map<std::string, fs::path> roots;
  void release(const std::string& key) {
    auto it = roots.find(key);
    if (it == roots.end()) return;
    std::error_code ec;
    fs::remove_all(it->second, ec);
    if (!ec) roots.erase(it);
  }
  ~TempFiles() {
    for (const auto& item : roots) {
      std::error_code ec;
      fs::remove_all(item.second, ec);
    }
  }
};
TempFiles folders;

Value receiveFiles(const Value* args, int count) {
  std::string key;
  try {
    check(count == 1 && args[0].isList() && !args[0].asList().empty() &&
          args[0].asList().size() <= 32 && folders.roots.size() < 65);
    GUID id{};
    wchar_t guid[40]{};
    check(SUCCEEDED(CoCreateGuid(&id)) && StringFromGUID2(id, guid, 40) > 0);
    key = fs::path(guid).u8string();
    auto base = fs::temp_directory_path() / (L"Codev-attachments-" + std::wstring(guid));
    check(fs::create_directory(base));
    folders.roots.emplace(key, base);
    Value::List result;
    Budget budget;
    for (const auto& item : args[0].asList()) {
      auto parent = base / std::to_wstring(result.size());
      check(fs::create_directory(parent));
      result.emplace_back(unpack(parent, item, budget, 0).u8string());
    }
    return Value::list({Value(key), Value::list(std::move(result))});
  } catch (...) {
    folders.release(key);
    return {};
  }
}

Value releaseFiles(const Value* args, int count) {
  if (count == 1 && args[0].type() == Value::Type::kString) folders.release(args[0].asString());
  return {};
}
}  // namespace
AIPY_PYLIB_FUNCTION(agentui, pack_attachments, sendFiles);
AIPY_PYLIB_FUNCTION(agentui, stage_attachments, receiveFiles);
AIPY_PYLIB_FUNCTION(agentui, release_attachments, releaseFiles);
