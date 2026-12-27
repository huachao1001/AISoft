// 原生子进程状态的脚本侧包装。
//
// ProcessState 只暴露生命周期、stdin 写入和进程查询；平台细节（管道、Job、
// 隐藏消息窗口）都收在 process_win.cpp 的 ProcessImpl 里。这样 fn_open.cpp
// 不需要 include <windows.h>，也不会把 Win32 类型带进脚本绑定层。
#pragma once

#include "aipy/value.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace aipy {
namespace process {

struct ProcessImpl;

class ProcessState : public std::enable_shared_from_this<ProcessState> {
 public:
  ProcessState();
  ~ProcessState();

  ProcessState(const ProcessState&) = delete;
  ProcessState& operator=(const ProcessState&) = delete;

  bool start(const std::string& command,
             const std::vector<std::string>& args,
             const std::string& cwd,
             const std::vector<std::pair<std::string, std::string>>& env,
             const Value& callback);

  bool write(const std::string& text);
  void closeStdin();
  bool terminate();
  bool terminateAfter(int milliseconds);
  bool isAlive() const;
  long long pid() const;
  Value exitCode() const;
  std::string error() const;

  // 只由平台消息窗口在创建进程的那条线程上调用。
  void dispatchEvents();
  void shutdown();

 private:
  std::shared_ptr<ProcessImpl> impl_;
};

}  // namespace process
}  // namespace aipy
