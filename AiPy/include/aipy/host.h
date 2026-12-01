// 从 C++ 反向调用脚本：JNI 的 `JNIEnv` 那一侧。
//
// ── 这个头解决什么 ──
//
// VM 正方向是「脚本调用 C++ 扩展」（`kCallExt` → 函数指针）。反向的那半
// 一直缺着：pylib 收下脚本传来的回调之后，只能把它原样存进 `Value`，等到
// 某个时机再调——而「调」这件事以前只有 `Machine::callValue` 一个入口，
// 它要求调用方**自己**握着 `Program`，还得自己把实参拼成 `std::vector`。
//
// 那对 `ui` 这类库是不够的。界面要做的事情是：
//
// ```cpp
// aipy::host::Env env;                       // 围着当前 Program
// Value window = env.newObject("Window", {Value(960), Value(720)});
// env.setAttr(window, "title", Value("控件总览"));
// Value ok = env.callMethod(window, "show", {});
// ```
//
// 也就是说需要「按名字找个类、造个实例、读它的属性、调它的方法」这一整套。
// 这正是 JNI 里 `FindClass` / `NewObject` / `CallObjectMethod` 的位置。
//
// ── 为什么不是给 Machine 加几个成员 ──
//
// `Machine` 的职责是**跑一个函数**，它不留「当前程序」这个概念：`run` /
// `callFunction` / `callValue` 都把 `Program` 当参数收。而反向调用天然要
// 跨越很多次调用（建对象一次、设属性一次、调方法一次），每次都传 `Program`
// 等于让调用方自己维护一份上下文——那正是这个类存在的理由。
//
// ── 与 CPython C API 的关系 ──
//
// 形状对齐（这是刻意选的）：`PyObject_CallMethod` / `PyObject_SetAttr` /
// `PyObject_GetAttr` 在脚本作者脑子里的模型就是「我有个对象，按名字操作
// 它」。这里 `Value` 就是 `PyObject*`，`Env` 就是那个「知道解释器在哪」的
// 句柄。唯一差别是本项目没有 GIL：`Env` 是**非线程安全**的，跨线程调用要
// 自己加锁或另建一个（见头文件末尾）。
//
// ── 错误怎么报 ──
//
// 每次调用返回 `Outcome`：`ok()` 为假时 `type` 是异常类名（`TypeError` 等）、
// `message` 是消息。为什么不抛 C++ 异常：执行循环明确不用异常（见 vm.h
// 头部），而这一层的失败在 pylib 里几乎总是「记一笔诊断然后返回 None」，
// 抛出来反而要在每个调用点加 try/catch。
//
// 为什么不复用 `vm::Result`：那个结构带着 `line` / `exception` / `yielded`，
// 都是「跑完一整个脚本」才有的概念；一次属性读只关心「成功没有、值是什么」。
#pragma once

#include "aipy/value.h"
#include "aipy/vm.h"

#include <cstdint>
#include <string>
#include <vector>

namespace aipy {
namespace host {

// 一次反向调用的结果。`value` 在失败时是 None。
struct Outcome {
  Value value;
  bool failed = false;
  std::string type;     // 异常类名，如 "TypeError"
  std::string message;  // 人读的消息

  bool ok() const { return !failed; }
};

// 围着某一个 `Program` 的调用环境。
//
// 生命周期：`Program` 必须活得比 `Env` 长。构造时只存一个指针，因为
// `Program` 通常由 launcher 持有到进程结束——多存一份副本等于把整份字节码
// 复制一次。要跨线程持有，就用 `shared_ptr<const Program>` 的宿主自己保证。
//
// **不持有帧栈**：每次调用都建一份独立的帧（与 `Machine::callValue` 同一条
// 路径），所以从扩展函数里调用脚本函数是安全的——外层正在跑的那一帧在
// 另一个 `frames` 容器里，互不干扰。
class Env {
 public:
  // `program` 不能为空。为空时所有调用都失败（返回带 message 的 Outcome），
  // 而不是崩——扩展可能在没有脚本的环境里被调到（比如宿主的单测）。
  explicit Env(const vm::Program& program);
  Env() = default;

  const vm::Program* program() const { return program_; }
  bool valid() const { return program_ != nullptr; }

  // ── 名字 → 值 ──

  // 按类名找类对象。找不到时 `failed` 为真（CPython 是 ImportError /
  // NameError；这里统一报 LookupError，因为「这个名字不在全局里」是唯一
  // 的实际情况）。
  //
  // 查找顺序：先全局槽（`Program::globalNames`），再函数表（顶层 def 造出
  // 来的函数值）。两条都要——一个模块级 `class Window:` 落在全局槽里，而
  // 一个顶层 `def make():` 只在函数表里。
  Outcome findClass(const std::string& name) const;

  // 读模块级全局变量。不存在时报 LookupError。
  Outcome getGlobal(const std::string& name) const;

  // 写模块级全局变量。不存在时报 LookupError（不静默新建：拼错的名字
  // 静默造一个新槽，症状是「写了但读不到」，而根因是名字错了）。
  Outcome setGlobal(const std::string& name, const Value& value) const;

  // ── 对象操作（对齐 JNI 那一组）──

  // `ClassName(args...)`：按名字找类、造实例、跑 `__init__`。
  //
  // `__init__` 里抛出的异常原样传出来（类型与消息都保留），实例本身不会
  // 漏出去——CPython 里构造失败也不返回半成品。
  Outcome newObject(const std::string& className,
                    const std::vector<Value>& args = {}) const;

  // `obj.name`。走完整的属性语义（实例字段优先、再沿 MRO、函数成员绑成
  // 方法值），所以 `env.getAttr(obj, "run")` 拿到的是**能直接 call 的**
  // 方法值——那是「拿到回调」这条用法的基础。
  Outcome getAttr(const Value& target, const std::string& name) const;

  // `obj.name = value`。脚本实例写进实例字段；类对象写进类成员表；
  // pylib 对象（`Value::kObject`）走它的 `MethodTable::properties`。
  Outcome setAttr(const Value& target, const std::string& name,
                  const Value& value) const;

  // `obj.name(args...)`。四类接收者都支持：
  //
  //   * 脚本实例 → 沿 MRO 找成员、绑 self、建帧执行；
  //   * 类对象   → `A.m()`（含 classmethod / staticmethod 的描述符语义）；
  //   * pylib 对象 → 按 `MethodTable` 转发（`view.add(child)` 走这条）；
  //   * 其它（list / dict / str）→ 走语言的方法表（`items.append(x)`）。
  //
  // 最后一条很重要：扩展里常常要「往脚本传进来的列表里塞一个值」，而那
  // 正是 `list.append`。没有它，每个库都要自己写一遍容器操作。
  Outcome callMethod(const Value& target, const std::string& name,
                     const std::vector<Value>& args = {}) const;

  // 调用一个**已经在手上的**可调用值：绑定方法、函数值、内建函数值。
  // `env.call(env.getAttr(obj, "run").value, {})` 与 `callMethod` 等价，
  // 但它可以用在「回调被存下来、稍后才调」的场合（那是更常见的用法）。
  Outcome call(const Value& callable,
               const std::vector<Value>& args = {}) const;

  // ── 便捷包装：让扩展的代码读起来像脚本 ──

  // 取一个属性并当成字符串；失败或类型不符时返回 `fallback`。
  //
  // 为什么提供它：扩展里最常写的是
  // `if (env.textOf(obj, "kind") == "list")`，而每次都 `Outcome o =
  // env.getAttr(...); if (!o.ok()) ...; o.value.toString()` 会把判断埋进
  // 三行样板里。失败时给 fallback 而不是报错，是因为「这个对象没有这个
  // 属性」在扩展里通常等价于「不是我要的类型」。
  std::string textOf(const Value& target, const std::string& name,
                     const std::string& fallback = std::string()) const;
  // 取一个属性并当成整数；失败时返回 `fallback`。
  long long intOf(const Value& target, const std::string& name,
                  long long fallback = 0) const;
  // 取一个属性并当成布尔；失败时返回 `fallback`。
  bool boolOf(const Value& target, const std::string& name,
              bool fallback = false) const;

 private:
  const vm::Program* program_ = nullptr;
};

}  // namespace host
}  // namespace aipy
