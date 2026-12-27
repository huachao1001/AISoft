// 原生子进程：管道、Job Object、隐藏消息窗口与事件派发。
//
// codex app-server 是 JSON-RPC 2.0 双工协议：请求要写 stdin，通知和增量输出
// 要从 stdout 即时到达。这里用 CreateProcessW 直接接管三条标准流，读线程只
// 生产原始事件，脚本回调统一投递到创建进程的那条消息循环线程执行，避免后台
// 线程碰 VM。每个创建进程的线程懒建一个 HWND_MESSAGE 窗口；工作线程
// PostMessage，主消息循环派发到 WndProc，在那里构造 Value 并调用脚本回调。
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#if defined(_WIN32)
#include <windows.h>
#pragma comment(lib, "user32.lib")
#endif

#include "process_state.h"

#include "aipy/fsutil.h"
#include "aipy/value.h"
#include "aipy/vm.h"

#include <algorithm>
#include <atomic>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace aipy {
namespace process {

#if defined(_WIN32)
constexpr UINT kProcessEventMessage = WM_APP + 0x51;
constexpr wchar_t kDispatcherClass[] = L"AiPyProcessEventWindow";
std::atomic<UINT_PTR> g_nextDispatchId{1};

struct ProcessEvent {
  std::string kind;
  std::string text;
  int code = 0;
};

struct Dispatcher;

struct ProcessImpl {
  std::atomic<bool> started{false};
  std::atomic<bool> exited{false};
  std::atomic<bool> closing{false};
  std::atomic<int> exitCode{0};
  std::atomic<DWORD> pidValue{0};
  HANDLE processHandle = nullptr;
  HANDLE jobHandle = nullptr;
  HANDLE stdinWrite = nullptr;
  HANDLE stdoutRead = nullptr;
  HANDLE stderrRead = nullptr;
  HANDLE stdoutThread = nullptr;
  HANDLE stderrThread = nullptr;
  HANDLE waitThread = nullptr;
  std::mutex stdinMutex;
  std::mutex eventMutex;
  std::mutex timerMutex;
  std::mutex shutdownMutex;
  std::deque<ProcessEvent> events;
  std::atomic<bool> dispatchPending{false};
  UINT_PTR dispatchId = 0;
  Dispatcher* dispatcher = nullptr;
  aipy::Value callback;
  const aipy::vm::Program* program = nullptr;
  std::string startError;
  bool shutDown = false;
  std::vector<std::thread> timerThreads;
};
#endif

#if defined(_WIN32)

std::wstring utf8ToWide(const std::string& text) {
  return aipy::fsutil::toNativePath(text);
}

bool fileExists(const std::wstring& path) {
  if (path.empty()) return false;
  const DWORD attrs = GetFileAttributesW(path.c_str());
  return attrs != INVALID_FILE_ATTRIBUTES &&
         (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool endsWithIgnoreCase(const std::wstring& text, const std::wstring& suffix) {
  if (text.size() < suffix.size()) return false;
  const size_t offset = text.size() - suffix.size();
  return _wcsicmp(text.c_str() + offset, suffix.c_str()) == 0;
}

std::wstring searchPathExact(const std::wstring& name) {
  std::vector<wchar_t> buffer(32768, L'\0');
  const DWORD length = SearchPathW(nullptr, name.c_str(), nullptr,
                                   static_cast<DWORD>(buffer.size()),
                                   buffer.data(), nullptr);
  if (length == 0 || length >= buffer.size()) return std::wstring();
  return std::wstring(buffer.data(), length);
}

bool hasPathSeparator(const std::wstring& text) {
  return text.find_first_of(L"\\/") != std::wstring::npos;
}

bool hasExtension(const std::wstring& text) {
  const size_t slash = text.find_last_of(L"\\/");
  const size_t dot = text.find_last_of(L'.');
  return dot != std::wstring::npos &&
         (slash == std::wstring::npos || dot > slash);
}

std::wstring resolveExecutable(const std::wstring& command) {
  if (command.empty()) return std::wstring();
  if (hasPathSeparator(command)) {
    if (hasExtension(command)) {
      return fileExists(command) ? command : std::wstring();
    }
    const wchar_t* suffixes[] = {L".cmd", L".exe", L".bat"};
    for (const wchar_t* suffix : suffixes) {
      const std::wstring candidate = command + suffix;
      if (fileExists(candidate)) return candidate;
    }
    return fileExists(command) ? command : std::wstring();
  }
  const wchar_t* suffixes[] = {L".cmd", L".exe", L".bat"};
  for (const wchar_t* suffix : suffixes) {
    const std::wstring candidate = searchPathExact(command + suffix);
    if (!candidate.empty() && fileExists(candidate)) return candidate;
  }
  return std::wstring();
}

std::wstring resolveCommandInterpreter() {
  std::vector<wchar_t> buffer(32768, L'\0');
  const DWORD length = GetEnvironmentVariableW(L"ComSpec", buffer.data(),
                                               static_cast<DWORD>(buffer.size()));
  if (length > 0 && length < buffer.size()) {
    const std::wstring value(buffer.data(), length);
    if (fileExists(value)) return value;
  }
  const std::wstring found = searchPathExact(L"cmd.exe");
  return found.empty() ? std::wstring(L"cmd.exe") : found;
}

std::wstring quoteArg(const std::wstring& arg) {
  std::wstring out;
  out.push_back(L'"');
  size_t backslashes = 0;
  for (wchar_t ch : arg) {
    if (ch == L'\\') {
      ++backslashes;
    } else if (ch == L'"') {
      out.append(backslashes * 2 + 1, L'\\');
      out.push_back(L'"');
      backslashes = 0;
    } else {
      if (backslashes > 0) {
        out.append(backslashes, L'\\');
        backslashes = 0;
      }
      out.push_back(ch);
    }
  }
  if (backslashes > 0) out.append(backslashes * 2, L'\\');
  out.push_back(L'"');
  return out;
}

struct CaseInsensitiveLess {
  bool operator()(const std::wstring& left, const std::wstring& right) const {
    return _wcsicmp(left.c_str(), right.c_str()) < 0;
  }
};

std::vector<wchar_t> buildEnvironmentBlock(
    const std::vector<std::pair<std::string, std::string>>& overrides) {
  std::map<std::wstring, std::wstring, CaseInsensitiveLess> env;
  LPWCH block = GetEnvironmentStringsW();
  if (block != nullptr) {
    const wchar_t* cursor = block;
    while (*cursor != L'\0') {
      std::wstring entry(cursor);
      cursor += entry.size() + 1;
      const size_t equals = entry.find(L'=', 1);
      if (equals == std::wstring::npos) continue;
      env[entry.substr(0, equals)] = entry.substr(equals + 1);
    }
    FreeEnvironmentStringsW(block);
  }
  for (const auto& pair : overrides) {
    const std::wstring key = utf8ToWide(pair.first);
    if (key.empty()) continue;
    env[key] = utf8ToWide(pair.second);
  }
  std::vector<wchar_t> result;
  for (const auto& pair : env) {
    result.insert(result.end(), pair.first.begin(), pair.first.end());
    result.push_back(L'=');
    result.insert(result.end(), pair.second.begin(), pair.second.end());
    result.push_back(L'\0');
  }
  result.push_back(L'\0');
  return result;
}

std::string normalizeUtf8Line(const std::string& bytes) {
  if (bytes.empty()) return std::string();
  int width = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(),
                                  static_cast<int>(bytes.size()), nullptr, 0);
  UINT flags = MB_ERR_INVALID_CHARS;
  if (width <= 0) {
    flags = 0;
    width = MultiByteToWideChar(CP_UTF8, 0, bytes.data(),
                                static_cast<int>(bytes.size()), nullptr, 0);
  }
  if (width <= 0) return std::string();
  std::wstring wide(static_cast<size_t>(width), L'\0');
  MultiByteToWideChar(CP_UTF8, flags, bytes.data(),
                      static_cast<int>(bytes.size()), &wide[0], width);
  return aipy::fsutil::toNativeUtf8(wide);
}

bool runQuiet(const std::wstring& app, std::wstring command) {
  if (app.empty() || command.empty()) return false;
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  if (CreateProcessW(app.c_str(), command.data(), nullptr, nullptr, FALSE,
                     CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi) == 0) {
    return false;
  }
  WaitForSingleObject(pi.hProcess, 3000);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return true;
}

bool killProcessTree(ProcessImpl* impl) {
  if (impl == nullptr) return false;
  if (impl->exited.load()) return false;
  if (impl->jobHandle != nullptr) {
    if (TerminateJobObject(impl->jobHandle, 1) != 0) return true;
  }
  const DWORD pid = impl->pidValue.load();
  if (pid != 0) {
    const std::wstring taskkill = searchPathExact(L"taskkill.exe");
    const std::wstring command =
        L"\"" + taskkill + L"\" /PID " + std::to_wstring(pid) + L" /T /F";
    if (!taskkill.empty() && runQuiet(taskkill, command)) return true;
  }
  return impl->processHandle != nullptr &&
         TerminateProcess(impl->processHandle, 1) != 0;
}

void enqueueEvent(ProcessImpl* impl, const std::string& kind,
                  const std::string& text, int code);

struct Dispatcher {
  HWND handle = nullptr;
  std::mutex mutex;
  std::unordered_map<UINT_PTR, std::weak_ptr<ProcessState>> states;

  static LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wparam,
                                     LPARAM lparam) {
    if (message == kProcessEventMessage) {
      auto* dispatcher = reinterpret_cast<Dispatcher*>(
          GetWindowLongPtrW(hwnd, GWLP_USERDATA));
      if (dispatcher != nullptr) {
        dispatcher->dispatch(static_cast<UINT_PTR>(wparam));
      }
      return 0;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
  }

  bool create() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &Dispatcher::windowProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kDispatcherClass;
    if (RegisterClassExW(&wc) == 0 &&
        GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
      return false;
    }
    handle = CreateWindowExW(0, kDispatcherClass, L"", 0, 0, 0, 0, 0,
                             HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr),
                             nullptr);
    if (handle == nullptr) return false;
    SetWindowLongPtrW(handle, GWLP_USERDATA,
                      reinterpret_cast<LONG_PTR>(this));
    return true;
  }

  static Dispatcher* forCurrentThread() {
    thread_local Dispatcher* current = nullptr;
    if (current != nullptr) return current;
    auto* dispatcher = new Dispatcher();
    if (!dispatcher->create()) {
      delete dispatcher;
      return nullptr;
    }
    current = dispatcher;
    return current;
  }

  void registerState(UINT_PTR id, const std::weak_ptr<ProcessState>& state) {
    std::lock_guard<std::mutex> lock(mutex);
    states[id] = state;
  }

  void unregisterState(UINT_PTR id) {
    std::lock_guard<std::mutex> lock(mutex);
    states.erase(id);
  }

  bool post(UINT_PTR id) {
    if (handle == nullptr) return false;
    return PostMessageW(handle, kProcessEventMessage,
                        static_cast<WPARAM>(id), 0) != 0;
  }

  void dispatch(UINT_PTR id) {
    std::shared_ptr<ProcessState> state;
    {
      std::lock_guard<std::mutex> lock(mutex);
      auto it = states.find(id);
      if (it == states.end()) return;
      state = it->second.lock();
      if (!state) {
        states.erase(it);
        return;
      }
    }
    state->dispatchEvents();
  }
};

void enqueueEvent(ProcessImpl* impl, const std::string& kind,
                  const std::string& text, int code) {
  if (impl == nullptr || impl->closing.load()) return;
  bool shouldPost = false;
  {
    std::lock_guard<std::mutex> lock(impl->eventMutex);
    if (impl->closing.load()) return;
    impl->events.push_back(ProcessEvent{kind, text, code});
    if (!impl->dispatchPending.exchange(true)) shouldPost = true;
  }
  if (shouldPost && impl->dispatcher != nullptr) {
    impl->dispatcher->post(impl->dispatchId);
  }
}

void readPipeLines(ProcessImpl* impl, HANDLE pipe, const char* kind) {
  std::string pending;
  char buffer[8192];
  for (;;) {
    DWORD read = 0;
    if (ReadFile(pipe, buffer, static_cast<DWORD>(sizeof(buffer)), &read,
                 nullptr) == 0 ||
        read == 0) {
      break;
    }
    pending.append(buffer, read);
    size_t start = 0;
    for (;;) {
      const size_t newline = pending.find('\n', start);
      if (newline == std::string::npos) break;
      std::string line = pending.substr(start, newline - start);
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (!line.empty()) {
        enqueueEvent(impl, kind, normalizeUtf8Line(line), 0);
      }
      start = newline + 1;
    }
    if (start > 0) pending.erase(0, start);
  }
  if (!pending.empty()) {
    if (pending.back() == '\r') pending.pop_back();
    if (!pending.empty()) {
      enqueueEvent(impl, kind, normalizeUtf8Line(pending), 0);
    }
  }
  CloseHandle(pipe);
}

DWORD WINAPI stdoutThreadProc(LPVOID param) {
  auto* impl = static_cast<ProcessImpl*>(param);
  readPipeLines(impl, impl->stdoutRead, "stdout");
  return 0;
}

DWORD WINAPI stderrThreadProc(LPVOID param) {
  auto* impl = static_cast<ProcessImpl*>(param);
  readPipeLines(impl, impl->stderrRead, "stderr");
  return 0;
}

DWORD WINAPI waitThreadProc(LPVOID param) {
  auto* impl = static_cast<ProcessImpl*>(param);
  WaitForSingleObject(impl->processHandle, INFINITE);
  DWORD code = 0;
  GetExitCodeProcess(impl->processHandle, &code);
  // 先等两个读线程把 EOF 之前的最后一行清完，再发 exit。否则事件顺序会变成
  // exit 在前、最后一段 stdout delta 在后，界面会把已经收尾的运行又改回流式。
  WaitForSingleObject(impl->stdoutThread, INFINITE);
  WaitForSingleObject(impl->stderrThread, INFINITE);
  impl->exitCode.store(static_cast<int>(code));
  impl->exited.store(true);
  enqueueEvent(impl, "exit", std::string(), static_cast<int>(code));
  return 0;
}

void closeIfValid(HANDLE& handle) {
  if (handle != nullptr) {
    CloseHandle(handle);
    handle = nullptr;
  }
}

#endif  // _WIN32

ProcessState::ProcessState() : impl_(std::make_shared<ProcessImpl>()) {}

ProcessState::~ProcessState() { shutdown(); }

bool ProcessState::start(
    const std::string& command, const std::vector<std::string>& args,
    const std::string& cwd,
    const std::vector<std::pair<std::string, std::string>>& env,
    const Value& callback) {
#if defined(_WIN32)
  ProcessImpl& impl = *impl_;
  impl.callback = callback;
  impl.program = vm::currentProgram();
  impl.dispatcher = Dispatcher::forCurrentThread();
  if (impl.dispatcher == nullptr) {
    impl.startError = "无法创建进程事件消息窗口";
    return false;
  }
  impl.dispatchId = static_cast<UINT_PTR>(
      g_nextDispatchId.fetch_add(1, std::memory_order_relaxed));

  const std::wstring resolved = resolveExecutable(utf8ToWide(command));
  if (resolved.empty()) {
    impl.startError = "找不到可执行文件：" + command;
    return false;
  }

  const bool isBatch = endsWithIgnoreCase(resolved, L".cmd") ||
                       endsWithIgnoreCase(resolved, L".bat");
  std::wstring application;
  std::wstring commandLine;
  if (isBatch) {
    application = resolveCommandInterpreter();
    std::wstring inner = L"\"" + resolved + L"\"";
    for (const std::string& arg : args) {
      inner += L" ";
      inner += quoteArg(utf8ToWide(arg));
    }
    commandLine = L"\"" + application + L"\" /d /s /c \"" + inner + L"\"";
  } else {
    application = resolved;
    commandLine = L"\"" + application + L"\"";
    for (const std::string& arg : args) {
      commandLine += L" ";
      commandLine += quoteArg(utf8ToWide(arg));
    }
  }

  SECURITY_ATTRIBUTES sa{};
  sa.nLength = sizeof(sa);
  sa.bInheritHandle = TRUE;
  HANDLE stdinRead = nullptr;
  HANDLE stdinWrite = nullptr;
  HANDLE stdoutRead = nullptr;
  HANDLE stdoutWrite = nullptr;
  HANDLE stderrRead = nullptr;
  HANDLE stderrWrite = nullptr;
  auto closePipes = [&]() {
    closeIfValid(stdinRead);
    closeIfValid(stdinWrite);
    closeIfValid(stdoutRead);
    closeIfValid(stdoutWrite);
    closeIfValid(stderrRead);
    closeIfValid(stderrWrite);
  };
  if (CreatePipe(&stdinRead, &stdinWrite, &sa, 0) == 0 ||
      CreatePipe(&stdoutRead, &stdoutWrite, &sa, 0) == 0 ||
      CreatePipe(&stderrRead, &stderrWrite, &sa, 0) == 0) {
    impl.startError = "无法创建子进程管道";
    closePipes();
    return false;
  }
  SetHandleInformation(stdinWrite, HANDLE_FLAG_INHERIT, 0);
  SetHandleInformation(stdoutRead, HANDLE_FLAG_INHERIT, 0);
  SetHandleInformation(stderrRead, HANDLE_FLAG_INHERIT, 0);

  SIZE_T attributeSize = 0;
  InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeSize);
  std::vector<unsigned char> attributeBuffer(attributeSize);
  auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(
      attributeBuffer.data());
  if (!InitializeProcThreadAttributeList(attributes, 1, 0, &attributeSize)) {
    impl.startError = "无法初始化进程继承句柄表";
    closePipes();
    return false;
  }
  HANDLE inherited[3] = {stdinRead, stdoutWrite, stderrWrite};
  if (!UpdateProcThreadAttribute(
          attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited,
          sizeof(inherited), nullptr, nullptr)) {
    DeleteProcThreadAttributeList(attributes);
    impl.startError = "无法设置子进程继承句柄";
    closePipes();
    return false;
  }

  std::vector<wchar_t> environment = buildEnvironmentBlock(env);
  const std::wstring workDir = utf8ToWide(cwd);

  STARTUPINFOEXW startup{};
  startup.StartupInfo.cb = sizeof(startup);
  startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  startup.StartupInfo.hStdInput = stdinRead;
  startup.StartupInfo.hStdOutput = stdoutWrite;
  startup.StartupInfo.hStdError = stderrWrite;
  startup.lpAttributeList = attributes;

  PROCESS_INFORMATION info{};
  const DWORD flags = CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP |
                      EXTENDED_STARTUPINFO_PRESENT |
                      CREATE_UNICODE_ENVIRONMENT;
  const BOOL created = CreateProcessW(
      application.c_str(), commandLine.data(), nullptr, nullptr, TRUE, flags,
      environment.empty() ? nullptr : environment.data(),
      workDir.empty() ? nullptr : workDir.c_str(),
      reinterpret_cast<LPSTARTUPINFOW>(&startup), &info);
  DeleteProcThreadAttributeList(attributes);
  if (created == 0) {
    impl.startError = "无法启动进程：" + command + " (错误 " +
                      std::to_string(static_cast<int>(GetLastError())) + ")";
    closePipes();
    return false;
  }

  CloseHandle(info.hThread);
  closeIfValid(stdinRead);
  closeIfValid(stdoutWrite);
  closeIfValid(stderrWrite);

  impl.processHandle = info.hProcess;
  impl.pidValue.store(info.dwProcessId);
  impl.stdinWrite = stdinWrite;
  impl.stdoutRead = stdoutRead;
  impl.stderrRead = stderrRead;
  stdinWrite = nullptr;
  stdoutRead = nullptr;
  stderrRead = nullptr;

  HANDLE job = CreateJobObjectW(nullptr, nullptr);
  if (job != nullptr) {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags =
        JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits,
                                sizeof(limits)) != 0 &&
        AssignProcessToJobObject(job, impl.processHandle) != 0) {
      impl.jobHandle = job;
    } else {
      CloseHandle(job);
    }
  }

  std::shared_ptr<ProcessState> self = shared_from_this();
  impl.dispatcher->registerState(impl.dispatchId, self);
  impl.started.store(true);

  impl.stdoutThread =
      CreateThread(nullptr, 0, &stdoutThreadProc, &impl, 0, nullptr);
  impl.stderrThread =
      CreateThread(nullptr, 0, &stderrThreadProc, &impl, 0, nullptr);
  if (impl.stdoutThread == nullptr || impl.stderrThread == nullptr) {
    impl.started.store(false);
    impl.closing.store(true);
    killProcessTree(&impl);
    closeIfValid(impl.stdoutThread);
    closeIfValid(impl.stderrThread);
    closeIfValid(impl.processHandle);
    closeIfValid(impl.jobHandle);
    impl.dispatcher->unregisterState(impl.dispatchId);
    impl.dispatcher = nullptr;
    closeStdin();
    impl.startError = "无法创建进程输出读取线程";
    return false;
  }
  impl.waitThread =
      CreateThread(nullptr, 0, &waitThreadProc, &impl, 0, nullptr);
  if (impl.waitThread == nullptr) {
    impl.started.store(false);
    impl.closing.store(true);
    killProcessTree(&impl);
    WaitForSingleObject(impl.stdoutThread, INFINITE);
    WaitForSingleObject(impl.stderrThread, INFINITE);
    closeIfValid(impl.stdoutThread);
    closeIfValid(impl.stderrThread);
    closeIfValid(impl.processHandle);
    closeIfValid(impl.jobHandle);
    impl.dispatcher->unregisterState(impl.dispatchId);
    impl.dispatcher = nullptr;
    closeStdin();
    impl.startError = "无法创建进程退出等待线程";
    return false;
  }
  return true;
#else
  (void)command;
  (void)args;
  (void)cwd;
  (void)env;
  (void)callback;
  impl_->startError = "process 模块目前只实现了 Windows 平台";
  return false;
#endif
}

bool ProcessState::write(const std::string& text) {
#if defined(_WIN32)
  ProcessImpl& impl = *impl_;
  std::lock_guard<std::mutex> lock(impl.stdinMutex);
  if (impl.stdinWrite == nullptr) return false;
  size_t offset = 0;
  while (offset < text.size()) {
    const DWORD chunk = static_cast<DWORD>(
        (std::min)(text.size() - offset, static_cast<size_t>(64 * 1024)));
    DWORD written = 0;
    if (WriteFile(impl.stdinWrite, text.data() + offset, chunk, &written,
                  nullptr) == 0 ||
        written == 0) {
      return false;
    }
    offset += written;
  }
  return true;
#else
  (void)text;
  return false;
#endif
}

void ProcessState::closeStdin() {
#if defined(_WIN32)
  ProcessImpl& impl = *impl_;
  std::lock_guard<std::mutex> lock(impl.stdinMutex);
  closeIfValid(impl.stdinWrite);
#endif
}

bool ProcessState::terminate() {
#if defined(_WIN32)
  return killProcessTree(impl_.get());
#else
  return false;
#endif
}

bool ProcessState::terminateAfter(int milliseconds) {
#if defined(_WIN32)
  ProcessImpl& impl = *impl_;
  if (!impl.started.load() || impl.exited.load()) return false;
  if (milliseconds < 0) milliseconds = 0;
  ProcessImpl* raw = &impl;
  std::thread timer([raw, milliseconds]() {
    if (WaitForSingleObject(raw->processHandle,
                            static_cast<DWORD>(milliseconds)) ==
        WAIT_TIMEOUT) {
      if (!raw->exited.load()) killProcessTree(raw);
    }
  });
  std::lock_guard<std::mutex> lock(impl.timerMutex);
  impl.timerThreads.push_back(std::move(timer));
  return true;
#else
  (void)milliseconds;
  return false;
#endif
}

bool ProcessState::isAlive() const {
#if defined(_WIN32)
  const ProcessImpl& impl = *impl_;
  if (!impl.started.load() || impl.exited.load()) return false;
  if (impl.processHandle == nullptr) return false;
  return WaitForSingleObject(impl.processHandle, 0) == WAIT_TIMEOUT;
#else
  return false;
#endif
}

long long ProcessState::pid() const {
#if defined(_WIN32)
  return static_cast<long long>(impl_->pidValue.load());
#else
  return 0;
#endif
}

Value ProcessState::exitCode() const {
#if defined(_WIN32)
  if (!impl_->exited.load()) return Value();
  return Value(static_cast<long long>(impl_->exitCode.load()));
#else
  return Value();
#endif
}

std::string ProcessState::error() const { return impl_->startError; }

void ProcessState::dispatchEvents() {
#if defined(_WIN32)
  ProcessImpl& impl = *impl_;
  for (int budget = 0; budget < 128; ++budget) {
    ProcessEvent event;
    {
      std::lock_guard<std::mutex> lock(impl.eventMutex);
      if (impl.events.empty()) {
        impl.dispatchPending.store(false);
        return;
      }
      event = std::move(impl.events.front());
      impl.events.pop_front();
    }

    const vm::Program* program = impl.program;
    if (program == nullptr || !isCallableValue(impl.callback)) continue;
    Value::List keys;
    Value::List values;
    keys.push_back(Value("event"));
    values.push_back(Value(event.kind));
    keys.push_back(Value("text"));
    values.push_back(Value(event.text));
    keys.push_back(Value("code"));
    values.push_back(Value(static_cast<long long>(event.code)));
    keys.push_back(Value("pid"));
    values.push_back(Value(static_cast<long long>(impl.pidValue.load())));
    const Value payload = Value::dict(keys, values);
    const vm::Result result =
        vm::Machine().callValue(*program, impl.callback, {payload});
    if (result.failed) {
      diagnose("process: callback failed: " + result.error);
    }
  }
  bool repost = false;
  {
    std::lock_guard<std::mutex> lock(impl.eventMutex);
    if (!impl.events.empty() && !impl.closing.load()) {
      repost = true;
    } else {
      impl.dispatchPending.store(false);
    }
  }
  if (repost && impl.dispatcher != nullptr) {
    impl.dispatcher->post(impl.dispatchId);
  }
#endif
}

void ProcessState::shutdown() {
#if defined(_WIN32)
  ProcessImpl& impl = *impl_;
  std::lock_guard<std::mutex> lock(impl.shutdownMutex);
  if (impl.shutDown) return;
  impl.shutDown = true;
  impl.closing.store(true);
  closeStdin();
  if (impl.started.load()) {
    if (!impl.exited.load()) killProcessTree(&impl);
    if (impl.waitThread != nullptr) {
      WaitForSingleObject(impl.waitThread, INFINITE);
    } else {
      if (impl.stdoutThread != nullptr) {
        WaitForSingleObject(impl.stdoutThread, INFINITE);
      }
      if (impl.stderrThread != nullptr) {
        WaitForSingleObject(impl.stderrThread, INFINITE);
      }
    }
  }
  std::vector<std::thread> timers;
  {
    std::lock_guard<std::mutex> timerLock(impl.timerMutex);
    timers.swap(impl.timerThreads);
  }
  for (std::thread& timer : timers) {
    if (timer.joinable()) timer.join();
  }
  if (impl.dispatcher != nullptr) {
    impl.dispatcher->unregisterState(impl.dispatchId);
    impl.dispatcher = nullptr;
  }
  closeIfValid(impl.stdinWrite);
  closeIfValid(impl.stdoutThread);
  closeIfValid(impl.stderrThread);
  closeIfValid(impl.waitThread);
  closeIfValid(impl.processHandle);
  closeIfValid(impl.jobHandle);
  impl.callback = Value();
  impl.program = nullptr;
#endif
}

}  // namespace process
}  // namespace aipy
