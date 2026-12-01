// `host::Env`：从 C++ 反向调用脚本。
//
// ── 判据是「C++ 调出来的结果与脚本里调出来的完全相同」──
//
// 所以每个用例都是成对的：同一份脚本既在脚本里自己调一遍（把结果打进
// 全局变量），再由 C++ 侧经 `Env` 调一遍，断言两者一致。只验「C++ 能调通」
// 是不够的——一个「参数顺序反了但恰好还能跑」的实现也能通过。
//
// ── 为什么用真字节码而不是在 C++ 里手搓 Value ──
//
// 类、实例、绑定方法、描述符这些值只有编译器与 VM 一起才造得出来。手搓
// 等于把语言语义在测试里重写一遍，而重写的那份一定比实现更宽容。
#include "aipy/bytecode.h"
#include "aipy/host.h"
#include "aipy/vm.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {

int failures = 0;

void check(bool ok, const char* what, const std::string& detail = std::string()) {
  if (ok) {
    std::printf("  ok   %s\n", what);
  } else {
    std::printf("  FAIL %s  %s\n", what, detail.c_str());
    ++failures;
  }
}

std::vector<std::uint8_t> readFile(const char* path) {
  std::FILE* file = std::fopen(path, "rb");
  if (file == nullptr) return {};
  std::fseek(file, 0, SEEK_END);
  const long size = std::ftell(file);
  std::fseek(file, 0, SEEK_SET);
  if (size <= 0) {
    std::fclose(file);
    return {};
  }
  std::vector<std::uint8_t> data(static_cast<std::size_t>(size));
  const std::size_t read = std::fread(data.data(), 1, data.size(), file);
  std::fclose(file);
  if (read != data.size()) return {};
  return data;
}

// 跑一遍脚本，把 Program 留下来给 Env 用。
struct Session {
  aipy::vm::Program program;
  bool ready = false;
  std::string error;
};

bool loadAndRun(Session* session, const char* path) {
  const std::vector<std::uint8_t> data = readFile(path);
  if (data.empty()) {
    session->error = std::string("读不到 ") + path;
    return false;
  }
  aipy::bytecode::Result loaded = aipy::bytecode::load(data);
  if (loaded.failed) {
    session->error = loaded.error;
    return false;
  }
  session->program = std::move(loaded.program);
  aipy::vm::Machine machine;
  const aipy::vm::Result result = machine.run(session->program);
  if (result.failed) {
    session->error = result.error;
    return false;
  }
  session->ready = true;
  return true;
}

// 读一个全局变量当成字符串（脚本自己算出来的那份答案）。
std::string globalText(const aipy::host::Env& env, const std::string& name) {
  const aipy::host::Outcome out = env.getGlobal(name);
  return out.ok() ? out.value.toString() : std::string("<missing>");
}

// ── 用例：创建对象、调方法、读属性 ──
//
// 脚本里同时做了两件事：定义 `Point` / `Box` 两个类，以及自己算一遍答案
// 存进 `script_answer`。C++ 侧用 Env 再算一遍，两者必须相同。
void testObjectModel(const char* dir) {
  std::printf("── 创建对象与调用方法 ──\n");
  Session session;
  if (!loadAndRun(&session, (std::string(dir) + "/host_api.bc").c_str())) {
    check(false, "加载并执行 host_api.bc", session.error);
    return;
  }
  const aipy::host::Env env(session.program);

  // 1. 造实例：`Point(3, 4)`
  aipy::host::Outcome point = env.newObject("Point", {aipy::Value(3), aipy::Value(4)});
  check(point.ok(), "newObject(Point, 3, 4)", point.message);
  if (!point.ok()) return;

  // 2. 读属性：`p.x`
  const aipy::host::Outcome x = env.getAttr(point.value, "x");
  check(x.ok() && x.value.toInt() == 3, "getAttr(p, x) == 3",
        x.ok() ? x.value.toString() : x.message);

  // 3. 调方法：`p.norm()` 应当等于 25
  const aipy::host::Outcome norm = env.callMethod(point.value, "norm");
  check(norm.ok() && norm.value.toInt() == 25, "callMethod(p, norm) == 25",
        norm.ok() ? norm.value.toString() : norm.message);

  // 4. 与脚本自己算的那份一致
  check(norm.ok() && norm.value.toString() == globalText(env, "script_norm"),
        "C++ 调出来的 == 脚本里调出来的",
        "cpp=" + (norm.ok() ? norm.value.toString() : norm.message) +
            " script=" + globalText(env, "script_norm"));

  // 5. 带参方法：`p.scaled(3)` == 75
  const aipy::host::Outcome scaled =
      env.callMethod(point.value, "scaled", {aipy::Value(3)});
  check(scaled.ok() && scaled.value.toInt() == 75,
        "callMethod(p, scaled, 3) == 75",
        scaled.ok() ? scaled.value.toString() : scaled.message);

  // 6. 写属性：`p.x = 10` 之后 norm 应当变
  const aipy::host::Outcome set = env.setAttr(point.value, "x", aipy::Value(10));
  check(set.ok(), "setAttr(p, x, 10)", set.message);
  const aipy::host::Outcome norm2 = env.callMethod(point.value, "norm");
  check(norm2.ok() && norm2.value.toInt() == 116, "写了属性之后 norm == 116",
        norm2.ok() ? norm2.value.toString() : norm2.message);

  // 7. 回调：取一个绑定方法值，存起来稍后调（这是 pylib 最常用的形态）
  aipy::host::Outcome handler = env.getAttr(point.value, "report");
  check(handler.ok() && !handler.value.isNone(), "getAttr(p, report) 拿到回调",
        handler.message);
  if (handler.ok()) {
    const aipy::host::Outcome called = env.call(handler.value);
    check(called.ok(), "稍后 call 那个回调", called.message);
  }

  // 8. 类的方法（classmethod / staticmethod 的描述符语义）
  const aipy::host::Outcome cls = env.findClass("Point");
  check(cls.ok(), "findClass(Point)", cls.message);
  if (cls.ok()) {
    const aipy::host::Outcome made = env.callMethod(cls.value, "origin");
    check(made.ok(), "callMethod(Point, origin)（classmethod）", made.message);
    if (made.ok()) {
      const aipy::host::Outcome ids = env.getAttr(made.value, "total");
      check(ids.ok(), "读 classmethod 造出来的实例", ids.message);
    }
  }
}

// ── 用例：容器与字符串的方法 ──
//
// 扩展里最常见的动作之一是「往脚本传进来的列表里塞值」。那条必须走语言的
// 方法表（与脚本里 `items.append(x)` 完全同一条），否则容器的引用语义、
// 返回值约定、异常都会分叉。
void testContainerMethods(const char* dir) {
  std::printf("── 容器与字符串的方法 ──\n");
  Session session;
  if (!loadAndRun(&session, (std::string(dir) + "/host_api.bc").c_str())) {
    check(false, "加载 host_api.bc", session.error);
    return;
  }
  const aipy::host::Env env(session.program);

  aipy::host::Outcome data = env.getGlobal("bag");
  check(data.ok() && data.value.isList(), "getGlobal(bag) 是个列表",
        data.message);
  if (!data.ok()) return;

  const aipy::host::Outcome appended =
      env.callMethod(data.value, "append", {aipy::Value("from c++")});
  check(appended.ok(), "list.append 从 C++ 调", appended.message);

  // 引用语义：改的是同一个容器，脚本那边看得见。
  aipy::host::Outcome refreshed = env.getGlobal("bag");
  check(refreshed.ok() && refreshed.value.asList().size() == 2,
        "append 之后脚本里的 bag 变成 2 个元素",
        refreshed.ok() ? std::to_string(refreshed.value.asList().size()) : "");

  const aipy::host::Outcome text = env.getGlobal("word");
  if (text.ok()) {
    const aipy::host::Outcome upper = env.callMethod(text.value, "upper");
    check(upper.ok() && upper.value.toString() == "AIPY",
          "str.upper 从 C++ 调", upper.ok() ? upper.value.toString() : upper.message);
  }

  // 越界访问：AiPy 的 `list.pop` 越界**静默返回 None**（与 CPython 抛
  // IndexError 不同，见 value.cpp 的 popAt）。判据因此是「不崩、且拿到
  // None」，而不是「报错」——这条同时钉住了「反向调用沿用的是语言本身
  // 的失败约定，不是 CPython 的」。
  const aipy::host::Outcome bad =
      env.callMethod(data.value, "pop", {aipy::Value(99)});
  check(bad.ok() && bad.value.isNone(), "list.pop(99) 返回 None（AiPy 约定）",
        bad.type + ": " + bad.message);
  check(refreshed.ok() && refreshed.value.asList().size() == 2,
        "越界的 pop 没有改坏容器",
        refreshed.ok() ? std::to_string(refreshed.value.asList().size()) : "");
}

// ── 用例：pylib 对象（属性表 + 方法表）──
//
// `ui` 这类库的对象是 kObject：属性走 MethodTable::properties，方法走
// MethodTable::methods。反向调用必须两边都能穿过去——否则扩展没法读自己
// 造出来的控件状态。
//
// 这一组需要**真的链接一个 pylib**（`threading`），所以本用例在
// `aipy_host_pylib` 那个可执行文件里跑（见 CMake）。这里只留说明：
// 核心语义的判据在另外三组，它们不依赖任何库。
void testHostObjectUnavailable() {
  std::printf("── pylib 对象（跳过：本可执行文件不链 pylib）──\n");
}

// ── 用例：错误路径 ──
//
// 反向调用最容易静默出错的地方是「失败被咽掉」——所以在建对象、读属性、
// 调方法三条路上各验一次失败必须带类型与消息。
void testFailures(const char* dir) {
  std::printf("── 错误路径 ──\n");
  Session session;
  if (!loadAndRun(&session, (std::string(dir) + "/host_api.bc").c_str())) {
    check(false, "加载 host_api.bc", session.error);
    return;
  }
  const aipy::host::Env env(session.program);

  const aipy::host::Outcome missing = env.findClass("NoSuchClass");
  check(!missing.ok() && missing.type == "LookupError",
        "找不到的类报 LookupError", missing.type + ": " + missing.message);

  aipy::host::Outcome point = env.newObject("Point", {aipy::Value(1), aipy::Value(2)});
  if (!point.ok()) {
    check(false, "newObject(Point)", point.message);
    return;
  }
  const aipy::host::Outcome noAttr = env.getAttr(point.value, "nope");
  check(!noAttr.ok() && noAttr.type == "AttributeError",
        "读不存在的属性报 AttributeError", noAttr.type + ": " + noAttr.message);

  const aipy::host::Outcome notMethod = env.callMethod(point.value, "x");
  check(!notMethod.ok() && notMethod.type == "TypeError",
        "调一个非方法报 TypeError", notMethod.type + ": " + notMethod.message);

  // `__init__` 里抛的异常要原样传出来（类型 + 消息都不能丢）
  const aipy::host::Outcome bad = env.newObject("Strict", {aipy::Value(0)});
  check(!bad.ok() && bad.type == "ValueError",
        "构造失败报 ValueError", bad.type + ": " + bad.message);
  check(!bad.ok() && bad.message.find("必须为正") != std::string::npos,
        "构造失败的消消息原样传出来", bad.message);

  // 全局槽：不存在与写不存在两种都要报
  const aipy::host::Outcome noGlobal = env.setGlobal("no_such_global", aipy::Value(1));
  check(!noGlobal.ok() && noGlobal.type == "LookupError",
        "写不存在的全局报 LookupError", noGlobal.type);

  // 写全局真的能生效（热加载式的用法）
  const aipy::host::Outcome wrote = env.setGlobal("script_marker", aipy::Value("c++"));
  check(wrote.ok(), "setGlobal(script_marker)", wrote.message);
  check(globalText(env, "script_marker") == "c++", "写进去的值读得回来",
        globalText(env, "script_marker"));
}

// ── 用例：C++ 定义类，脚本继承它 ──
//
// 这是「反向调用」的另一半，也是最难的那半：不是 C++ 调脚本，而是**脚本
// 的类层次里伸进来一个 C++ 定义的基类**。
//
// 判据是双向的都成立：
//   * 覆写的方法由脚本执行（`greet` → "child"）；
//   * 没覆写的方法落回 C++（`describe` → "from host"）。
//
// 只验前者的实现会让「基类方法根本调不到」也通过——而那正是这条能力最
// 容易缺的一半。
void testNativeClass(const char* dir) {
  std::printf("── C++ 定义类，脚本继承 ──\n");
  Session session;
  if (!loadAndRun(&session, (std::string(dir) + "/host_api.bc").c_str())) {
    check(false, "加载并执行 host_api.bc", session.error);
    return;
  }
  const aipy::host::Env env(session.program);

  // 造一个原生方法，写进脚本声明的占位类 `HostBase` 的成员表。
  //
  // 为什么是「改建」而不是「替换全局槽」：`class HostChild(HostBase)` 在
  // 模块级执行时就把基类求值定死了，之后替换槽里的类不会改变 `HostChild`
  // 的 bases——症状是「子类调不到宿主补进来的方法」。改建成员表时类对象
  // 身份不变，MRO 自然看见新增的成员。
  auto describe = [](const aipy::Value& self, const aipy::Value*, int)
      -> aipy::Value {
    if (!aipy::isInstance(self)) return aipy::Value("bad receiver");
    return aipy::Value("from host");
  };

  const aipy::host::Outcome base = env.findClass("HostBase");
  check(base.ok() && aipy::isClass(base.value), "找到脚本声明的占位类 HostBase",
        base.message);
  if (!base.ok() || !aipy::isClass(base.value)) return;
  aipy::classSetMember(base.value, "describe",
                       aipy::makeNativeFunction(describe, "HostBase.describe"));

  // 调脚本的模块级函数：它实例化 `HostChild`（继承自 HostBase）。
  const aipy::host::Outcome made = env.call(env.findClass("make_hostchild").value);
  check(made.ok(), "调用脚本函数实例化子类", made.message);
  if (!made.ok()) return;
  check(made.value.toString() == "child|from host",
        "覆写走脚本、没覆写回到 C++", made.value.toString());

  // 直接经 Env 造那个子类实例，再分别调两边的方法。
  const aipy::host::Outcome child = env.newObject("HostChild");
  check(child.ok(), "newObject(HostChild)（基类方法来自 C++）", child.message);
  if (!child.ok()) return;
  const aipy::host::Outcome greet = env.callMethod(child.value, "greet");
  check(greet.ok() && greet.value.toString() == "child",
        "脚本覆写的方法", greet.ok() ? greet.value.toString() : greet.message);
  const aipy::host::Outcome back = env.callMethod(child.value, "describe");
  check(back.ok() && back.value.toString() == "from host",
        "C++ 注入的方法能被脚本实例调到",
        back.ok() ? back.value.toString() : back.message);

  // 继承链也要对：`isinstance(child, HostBase)` 在脚本侧成立。
  const aipy::host::Outcome isBase =
      env.call(env.findClass("hostchild_is_base").value);
  check(isBase.ok() && isBase.value.toBool(),
        "脚本里 isinstance(child, HostBase) 成立",
        isBase.ok() ? isBase.value.toString() : isBase.message);
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    std::printf("用法: test_host <bytecode 目录>\n");
    return 2;
  }
  const char* dir = argv[1];

  testObjectModel(dir);
  testContainerMethods(dir);
  testHostObjectUnavailable();
  testFailures(dir);
  testNativeClass(dir);

  if (failures != 0) {
    std::printf("\n%d 项失败\n", failures);
    return 1;
  }
  std::printf("\n从 C++ 反向调用的语义与脚本里一致。\n");
  return 0;
}
