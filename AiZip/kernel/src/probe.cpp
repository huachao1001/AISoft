// 内核探针：命令行驱动压缩 / 解压 / 列表，用于端到端校验。
//
// 不是发布产物，而是「内核真的能用」的可执行判据：界面还没写的时候，
// 唯一能证明 7-Zip 接对了的方式就是拿真实文件压一遍、解一遍、比对内容。
#include "aizip_kernel.h"

#include <stdio.h>
#include <windows.h>

#include <string>
#include <vector>

namespace {

// 输出统一走「宽字符 → UTF-8 → 标准输出」。直接 wprintf 到重定向管道会按
// 当前区域设置转换，中文变成问号，出错原因也就看不见了。
void WriteLine(const std::wstring& text) {
  const int need = ::WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
  if (need <= 1) {
    ::fwrite("\n", 1, 1, stdout);
    return;
  }
  std::string bytes(static_cast<size_t>(need), '\0');
  ::WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, bytes.data(), need, nullptr, nullptr);
  bytes.pop_back();  // 去掉结尾的 '\0'
  bytes.push_back('\n');
  ::fwrite(bytes.data(), 1, bytes.size(), stdout);
  ::fflush(stdout);
}

void Print(const wchar_t* text) { WriteLine(text); }

void PrintError(const wchar_t* context) {
  WriteLine(std::wstring(context) + L": " + aizip_error());
}

// 从 aizip_* 的 (done, total, current) 三件套打印一行进度。
void PrintProgress(unsigned long long done, unsigned long long total, const wchar_t* current) {
  wchar_t buffer[512] = {};
  if (total > 0) {
    ::swprintf_s(buffer, L"  %llu / %llu (%d%%)", done, total,
                 static_cast<int>(done * 100 / total));
  } else {
    ::swprintf_s(buffer, L"  %llu", done);
  }
  std::wstring line = buffer;
  if (current != nullptr) line += std::wstring(L"  ") + current;
  WriteLine(line);
}

int ListCommand(const std::wstring& archivePath) {
  void* archive = nullptr;
  if (!aizip_open(archivePath.c_str(), L"", &archive)) {
    PrintError(L"open");
    return 1;
  }
  const wchar_t* format = L"";
  aizip_format_name(archive, &format);
  wchar_t header[128] = {};
  ::swprintf_s(header, L"format: %ls, entries: %d", format, aizip_entry_count(archive));
  WriteLine(header);

  for (int i = 0; i < aizip_entry_count(archive); ++i) {
    const wchar_t* path = L"";
    aizip_entry_path(archive, i, &path);
    unsigned long long size = 0;
    aizip_entry_size(archive, i, &size);
    long long mtime = 0;
    const bool hasMtime = aizip_entry_mtime(archive, i, &mtime) != 0;
    wchar_t line[1024] = {};
    ::swprintf_s(line, L"  %llu bytes%s", size, hasMtime ? L"" : L" (no mtime)");
    WriteLine(std::wstring(L"  ") + path +
              (aizip_entry_is_dir(archive, i) ? L"/" : L"") + line);
  }
  aizip_close(archive);
  return 0;
}

int ExtractCommand(const std::wstring& archivePath, const std::wstring& targetDir,
                   const std::wstring& password) {
  void* archive = nullptr;
  if (!aizip_open(archivePath.c_str(), password.c_str(), &archive)) {
    PrintError(L"open");
    return 1;
  }

  void* session = nullptr;
  if (!aizip_extract_begin(archive, targetDir.c_str(), nullptr, 0, password.c_str(), &session)) {
    PrintError(L"extract_begin");
    aizip_close(archive);
    return 1;
  }

  for (;;) {
    unsigned long long done = 0;
    unsigned long long total = 0;
    const wchar_t* current = nullptr;
    const int status = aizip_extract_step(session, &done, &total, &current);
    if (status == 1) {
      PrintProgress(done, total, current);
      continue;
    }
    if (status == 0) {
      Print(L"extract: ok");
    } else if (status == -2) {
      Print(L"extract: canceled");
    } else {
      PrintError(L"extract");
    }
    aizip_extract_end(session);
    aizip_close(archive);
    return status == 0 ? 0 : 1;
  }
}

int CompressCommand(const std::vector<std::wstring>& sources, const std::wstring& archivePath,
                    const std::wstring& format, int level, const std::wstring& password,
                    unsigned long long volumeBytes) {
  std::vector<const wchar_t*> pointers;
  pointers.reserve(sources.size());
  for (const std::wstring& source : sources) pointers.push_back(source.c_str());

  void* session = nullptr;
  if (!aizip_compress_begin(pointers.data(), static_cast<int>(pointers.size()), archivePath.c_str(),
                            password.c_str(), &session)) {
    PrintError(L"compress_begin");
    return 1;
  }

  aizip_compress_set_level(session, level);
  aizip_compress_set_solid(session, 1);
  if (!format.empty()) aizip_compress_set_format(session, format.c_str());
  if (volumeBytes > 0) aizip_compress_set_volume(session, volumeBytes);

  for (;;) {
    unsigned long long done = 0;
    unsigned long long total = 0;
    const wchar_t* current = nullptr;
    const int status = aizip_compress_step(session, &done, &total, &current);
    if (status == 1) {
      PrintProgress(done, total, current);
      continue;
    }
    if (status == 0) {
      Print(L"compress: ok");
    } else if (status == -2) {
      Print(L"compress: canceled");
    } else {
      PrintError(L"compress");
    }
    aizip_compress_end(session);
    return status == 0 ? 0 : 1;
  }
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  ::SetConsoleOutputCP(CP_UTF8);
  if (argc < 2) {
    Print(L"usage:");
    Print(L"  probe list <archive>");
    Print(L"  probe extract <archive> <targetDir> [password]");
    Print(L"  probe compress <format> <level> <archive> <source...>");
    return 2;
  }

  const std::wstring command = argv[1];
  if (command == L"list" && argc >= 3) return ListCommand(argv[2]);
  if (command == L"extract" && argc >= 4) {
    return ExtractCommand(argv[2], argv[3], argc >= 5 ? argv[4] : L"");
  }
  if (command == L"compress" && argc >= 6) {
    // 用法：compress <format> <level> <archive> <source...>
    //       [--password <pw>] [--volume <bytes>]
    // 口令与分卷放末尾，因为来源可以任意多个。
    std::vector<std::wstring> sources;
    std::wstring password;
    unsigned long long volumeBytes = 0;
    for (int i = 5; i < argc; ++i) {
      const std::wstring arg = argv[i];
      if (arg == L"--password" && i + 1 < argc) {
        password = argv[++i];
      } else if (arg == L"--volume" && i + 1 < argc) {
        volumeBytes = ::_wcstoui64(argv[++i], nullptr, 10);
      } else {
        sources.push_back(arg);
      }
    }
    return CompressCommand(sources, argv[4], argv[2], _wtoi(argv[3]), password, volumeBytes);
  }

  Print(L"bad arguments");
  return 2;
}
