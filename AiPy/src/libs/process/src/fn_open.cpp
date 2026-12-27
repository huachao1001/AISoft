// `process.open(command, args, cwd, env, on_event)` —— 启动带双向管道的子进程。
//
// 参数全部位置式，与 AiPy 语言一致：
//   command  : 可执行文件或 PATH 中的裸名（.cmd/.bat 自动经 cmd.exe 启动）
//   args     : 字符串列表，按 Windows 命令行规则逐个加引号
//   cwd      : 工作目录，空串表示继承当前目录
//   env      : 附加/覆盖的环境变量字典（不删除继承的变量）
//   on_event : 事件回调，参数是 {"event": "stdout"/"stderr"/"exit", ...}
//
// 回调在创建进程的 UI 消息线程执行，这里不轮询。进程对象方法用于写 stdin、
// 关闭 stdin、查询状态和终止进程树。
#include "process_state.h"

#include "aipy/pylib.h"
#include "aipy/value.h"

#include <memory>
#include <new>
#include <string>
#include <utility>
#include <vector>

namespace {

struct ProcessBox {
  std::shared_ptr<aipy::process::ProcessState> state;
};

aipy::process::ProcessState* stateOf(const aipy::Value& self) {
  const aipy::ObjectData* data = self.asObject();
  if (data == nullptr || data->host == nullptr) return nullptr;
  auto* box = static_cast<ProcessBox*>(data->host);
  return box->state.get();
}

aipy::Value writeMethod(const aipy::Value& self, const aipy::Value* args,
                        int count) {
  auto* state = stateOf(self);
  if (state == nullptr || count < 1) return aipy::Value(false);
  return aipy::Value(state->write(args[0].toString()));
}

aipy::Value closeStdinMethod(const aipy::Value& self, const aipy::Value*,
                             int) {
  auto* state = stateOf(self);
  if (state != nullptr) state->closeStdin();
  return aipy::Value();
}

aipy::Value terminateMethod(const aipy::Value& self, const aipy::Value*,
                            int) {
  auto* state = stateOf(self);
  if (state == nullptr) return aipy::Value(false);
  return aipy::Value(state->terminate());
}

aipy::Value terminateAfterMethod(const aipy::Value& self,
                                 const aipy::Value* args, int count) {
  auto* state = stateOf(self);
  if (state == nullptr || count < 1) return aipy::Value(false);
  return aipy::Value(state->terminateAfter(static_cast<int>(args[0].toInt())));
}

aipy::Value isAliveMethod(const aipy::Value& self, const aipy::Value*, int) {
  auto* state = stateOf(self);
  if (state == nullptr) return aipy::Value(false);
  return aipy::Value(state->isAlive());
}

aipy::Value pidMethod(const aipy::Value& self, const aipy::Value*, int) {
  auto* state = stateOf(self);
  if (state == nullptr) return aipy::Value(0LL);
  return aipy::Value(state->pid());
}

aipy::Value exitCodeMethod(const aipy::Value& self, const aipy::Value*, int) {
  auto* state = stateOf(self);
  if (state == nullptr) return aipy::Value();
  return state->exitCode();
}

aipy::Value errorMethod(const aipy::Value& self, const aipy::Value*, int) {
  auto* state = stateOf(self);
  if (state == nullptr) return aipy::Value(std::string());
  return aipy::Value(state->error());
}

aipy::Value drainMethod(const aipy::Value&, const aipy::Value*, int) {
  // 原生事件由消息窗口实时派发，无需队列排空；保留该方法只为脚本层
  // 与 CPython 测试桩的 proc.drain() 接口一致。
  return aipy::Value();
}

const aipy::MethodEntry kProcessMethods[] = {
    {"write", &writeMethod},
    {"close_stdin", &closeStdinMethod},
    {"terminate", &terminateMethod},
    {"terminate_after", &terminateAfterMethod},
    {"is_alive", &isAliveMethod},
    {"pid", &pidMethod},
    {"exit_code", &exitCodeMethod},
    {"error", &errorMethod},
    {"drain", &drainMethod},
    {nullptr, nullptr},
};

const aipy::MethodTable kProcessTable = {kProcessMethods};

void destroyProcess(void* host) { delete static_cast<ProcessBox*>(host); }

aipy::Value openImpl(const aipy::Value* args, int count) {
  const std::string command = count >= 1 ? args[0].toString() : "";
  std::vector<std::string> argv;
  if (count >= 2 && (args[1].isList() || args[1].isTuple())) {
    for (const aipy::Value& item : args[1].asList()) {
      argv.push_back(item.toString());
    }
  }
  const std::string cwd = count >= 3 ? args[2].toString() : "";
  std::vector<std::pair<std::string, std::string>> env;
  if (count >= 4 && args[3].isDict()) {
    const aipy::List& keys = args[3].dictKeys();
    const aipy::List& values = args[3].dictValues();
    for (size_t i = 0; i < keys.size() && i < values.size(); ++i) {
      env.push_back({keys[i].toString(), values[i].toString()});
    }
  }
  aipy::Value callback;
  if (count >= 5 && aipy::isCallableValue(args[4])) callback = args[4];

  auto state = std::make_shared<aipy::process::ProcessState>();
  state->start(command, argv, cwd, env, callback);
  auto* box = new (std::nothrow) ProcessBox{state};
  if (box == nullptr) return aipy::Value();
  return aipy::Value::object(box, &kProcessTable, &destroyProcess);
}

}  // namespace

AIPY_PYLIB_FUNCTION(process, open, openImpl);
