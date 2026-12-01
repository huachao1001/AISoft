// `host::Env`：从 C++ 反向调用脚本的实现。
//
// ── 全部语义都复用 VM，这里一行「另一份实现」都没有 ──
//
// 这是本文件最重要的约束。反向调用最容易出的错是「C++ 侧自己判断类型、
// 自己找成员」，于是 `super()` 跳过的基类、classmethod 绑的是谁、pylib
// 对象的属性表长什么样——这些规则一旦有两份，就会在某个分支上分叉，而
// 症状是「脚本里能调、C++ 里调不到」。
//
// 所以这里每一步都转手给 VM 的同一条代码路径：
//
//   属性读       `detail::instanceAttrOf` / `descriptorValue` / `findProperty`
//   方法调用     `detail::callMethod` / `Machine::callValue`
//   实例化       `makeInstance` + `Machine::callValue`（跑 `__init__`）
//   绑定方法     `detail::bindMethod`
//
// 唯一的「新代码」是**编排**：按名字找类、把参数装成 `std::vector`、把
// 失败翻译成 `Outcome`。那正是这一层该干的事。
//
// ── 为什么每次都建一份新的 Machine ──
//
// `Machine` 只有静态的全局槽表，本身没有状态（帧栈是 `run` 的局部量）。
// 所以「新建一个」等于「不携带任何上下文」，与 `Machine::callValue` 的
// 注释所说「两者都建独立帧，都不碰调用方的栈」一致。这也让「在扩展函数
// 里反向调用脚本」天然安全：外层正在跑的帧在另一个容器里。
#include "aipy/host.h"

#include "vm/internal.h"

#include <string>
#include <vector>

namespace aipy {
namespace host {

namespace {

// `Program::globalNames` 里这个名字的槽号；没有返回 -1。
int globalSlotOf(const vm::Program& program, const std::string& name) {
  for (std::size_t i = 0; i < program.globalNames.size(); ++i) {
    if (program.globalNames[i] == name) return static_cast<int>(i);
  }
  return -1;
}

// 把脚本层的一次异常翻译成 Outcome。
//
// `Machine::callValue` 已经分好了三种情形（未捕获异常 / VM 内部错误 /
// 成功），而 `Result::exception` 非 None 表示前者。这里只做一次搬运——
// 不重新判断，因为「这算不算异常」在 VM 那一侧才是权威。
Outcome failedWith(const vm::Result& result) {
  Outcome out;
  out.failed = true;
  const std::string type = resultExceptionType(result);
  out.type = type.empty() ? std::string("RuntimeError") : type;
  out.message = result.error;
  if (out.message.empty() && !result.exception.isNone()) {
    out.message = exceptionMessage(result.exception);
  }
  return out;
}

Outcome lookupFailure(const std::string& type, const std::string& message) {
  Outcome out;
  out.failed = true;
  out.type = type;
  out.message = message;
  return out;
}

}  // namespace

Env::Env(const vm::Program& program) : program_(&program) {}

// ── 名字 → 值 ──

Outcome Env::getGlobal(const std::string& name) const {
  if (program_ == nullptr) {
    return lookupFailure("RuntimeError", "host::Env 没有绑定 Program");
  }
  const int slot = globalSlotOf(*program_, name);
  if (slot < 0) {
    return lookupFailure("LookupError",
                         "'" + name + "' 不是这个程序里的全局变量");
  }
  const std::vector<Value>& globals = vm::Machine::globals();
  if (slot >= static_cast<int>(globals.size())) {
    // 模块级代码还没跑过（或者槽刚分配）：值是 None，与 CPython 的
    // 「变量已声明但还没赋值」不同——这里没有 unbound 状态，报 None 更
    // 诚实，因为读它的人马上会发现值不对。
    Outcome out;
    out.value = Value();
    return out;
  }
  Outcome out;
  out.value = globals[static_cast<std::size_t>(slot)];
  // `del x` 之后槽里是 kDeleted 哨兵。对外给 None 而不是把哨兵漏出去：
  // 那个类型是 VM 的内部状态，宿主拿它做不了任何事。
  if (out.value.isDeleted()) out.value = Value();
  return out;
}

Outcome Env::setGlobal(const std::string& name, const Value& value) const {
  if (program_ == nullptr) {
    return lookupFailure("RuntimeError", "host::Env 没有绑定 Program");
  }
  const int slot = globalSlotOf(*program_, name);
  if (slot < 0) {
    // 不静默新建：拼错的名字会造出一个新槽，而脚本读的是原来那个——
    // 症状是「写了但读不到」，根因却在名字上。
    return lookupFailure("LookupError",
                         "'" + name + "' 不是这个程序里的全局变量");
  }
  std::vector<Value> globals = vm::Machine::globals();
  if (slot >= static_cast<int>(globals.size())) {
    globals.resize(static_cast<std::size_t>(slot) + 1);
  }
  globals[static_cast<std::size_t>(slot)] = value;
  vm::Machine::setGlobals(std::move(globals));
  Outcome out;
  out.value = value;
  return out;
}

Outcome Env::findClass(const std::string& name) const {
  if (program_ == nullptr) {
    return lookupFailure("RuntimeError", "host::Env 没有绑定 Program");
  }
  // 1. 全局槽：`class Window:` 在模块级执行时存进同名槽。
  Outcome stored = getGlobal(name);
  if (stored.ok()) {
    if (isClass(stored.value)) return stored;
    // 槽里有东西但不是类：继续找函数表，两类来源都要试完再报错。
  }
  // 2. 函数表：顶层 `def make():` 不占全局槽（它在函数表里），而脚本里
  //    写 `make(...)` 是编译期解析成 CALL + 函数号的。反向调用没有编译期，
  //    所以按名字找一遍。
  for (std::size_t i = 0; i < program_->functions.size(); ++i) {
    if (program_->functions[i].name == name) {
      Outcome out;
      out.value = makeFunction(static_cast<int>(i));
      return out;
    }
  }
  return lookupFailure("LookupError",
                       "'" + name + "' 不是这个程序里的类或函数");
}

// ── 对象操作 ──

Outcome Env::newObject(const std::string& className,
                       const std::vector<Value>& args) const {
  if (program_ == nullptr) {
    return lookupFailure("RuntimeError", "host::Env 没有绑定 Program");
  }
  Outcome found = findClass(className);
  if (!found.ok()) return found;
  if (!isClass(found.value)) {
    return lookupFailure("TypeError",
                         "'" + className + "' 不是类，不能实例化");
  }
  const Value cls = found.value;
  const Value instance = makeInstance(cls);

  // `__init__` 沿 MRO 找（classLookupRaw 与 VM 的 kInstantiate 用的是同一个）。
  const Value init = vm::detail::classLookupRaw(cls, "__init__");
  if (!isFunction(init)) {
    // 没有 __init__：与 CPython 一致，带实参时报 TypeError。
    if (!args.empty()) {
      return lookupFailure("TypeError",
                           className + "() takes no arguments");
    }
    Outcome out;
    out.value = instance;
    return out;
  }
  // 绑成方法值再调：`callCallable` 见到 `isBoundMethod` 会**自己**把 self
  // 补成第一个位置实参。所以这里只传脚本给的那几个参数——既传实例又靠
  // 绑定补一次，self 就会传两遍，症状是「__init__ 参数个数不对」。
  const Value bound = vm::detail::bindMethod(init, instance);

  vm::Machine machine;
  const vm::Result result = machine.callValue(*program_, bound, args);
  if (result.failed) {
    if (!result.error.empty() || !result.exception.isNone()) {
      return failedWith(result);
    }
    return lookupFailure("RuntimeError", className + "() 调用失败");
  }
  // CPython 里 `A()` 的结果永远是实例，`__init__` 的返回值被丢弃。
  Outcome out;
  out.value = instance;
  return out;
}

Outcome Env::getAttr(const Value& target, const std::string& name) const {
  if (program_ == nullptr) {
    return lookupFailure("RuntimeError", "host::Env 没有绑定 Program");
  }
  // 脚本实例：完整的属性语义（字段优先、再沿 MRO、函数成员绑成方法值）。
  if (isInstance(target)) {
    std::string error;
    const Value member = vm::detail::instanceAttrOf(target, name, &error);
    if (!error.empty()) return lookupFailure("AttributeError", error);
    Outcome out;
    out.value = member;
    return out;
  }
  // 类对象：描述符语义要生效（`A.cm` 绑的是 A）。
  //
  // 这里不能用 `instanceAttrOf`：它第一句就要求「是实例」，类对象过不去
  // （症状是 `callMethod(Point, "origin")` 报 "not an instance"）。类的
  // 属性读走 `classLookup` + `descriptorValue`，正是 VM 的 kGetAttr 在
  // 「目标是类」那一支做的事情，receiver 传类本身、asInstance 为假。
  if (isClass(target)) {
    Value member;
    if (!vm::detail::classLookup(target, name, &member)) {
      return lookupFailure("AttributeError",
                           "'" + name + "' 不是这个类的成员");
    }
    Outcome out;
    out.value = vm::detail::descriptorValue(member, target, false);
    return out;
  }
  // pylib 对象：属性表由库提供，VM 只按名字转发。
  if (target.type() == Value::Type::kObject) {
    const ObjectData* data = target.asObject();
    const PropertyEntry* property =
        data == nullptr ? nullptr : findProperty(data->table, name);
    if (property == nullptr) {
      return lookupFailure("AttributeError",
                           "'" + name + "' 不是这个对象的属性");
    }
    if (property->get == nullptr) {
      return lookupFailure("AttributeError", "'" + name + "' 是只写属性");
    }
    Outcome out;
    out.value = property->get(target);
    return out;
  }
  return lookupFailure("AttributeError",
                       "'" + typeName(target) + "' 没有属性 '" + name + "'");
}

Outcome Env::setAttr(const Value& target, const std::string& name,
                     const Value& value) const {
  if (program_ == nullptr) {
    return lookupFailure("RuntimeError", "host::Env 没有绑定 Program");
  }
  if (isInstance(target)) {
    vm::detail::instanceSetAttr(target, name, value);
    Outcome out;
    out.value = value;
    return out;
  }
  if (isClass(target)) {
    List& keys = const_cast<List&>(classMemberKeys(target));
    List& values = const_cast<List&>(classMemberValues(target));
    for (std::size_t i = 0; i < keys.size(); ++i) {
      if (keys[i].asString() == name) {
        values[i] = value;
        Outcome out;
        out.value = value;
        return out;
      }
    }
    keys.push_back(Value(name));
    values.push_back(value);
    Outcome out;
    out.value = value;
    return out;
  }
  if (target.type() == Value::Type::kObject) {
    const ObjectData* data = target.asObject();
    const PropertyEntry* property =
        data == nullptr ? nullptr : findProperty(data->table, name);
    if (property == nullptr) {
      return lookupFailure("AttributeError",
                           "'" + name + "' 不是这个对象的属性，不能赋值");
    }
    if (property->set == nullptr) {
      return lookupFailure("AttributeError", "'" + name + "' 是只读属性");
    }
    property->set(target, value);
    Outcome out;
    out.value = value;
    return out;
  }
  return lookupFailure("AttributeError",
                       "'" + typeName(target) + "' 没有属性 '" + name + "'");
}

Outcome Env::call(const Value& callable,
                  const std::vector<Value>& args) const {
  if (program_ == nullptr) {
    return lookupFailure("RuntimeError", "host::Env 没有绑定 Program");
  }
  vm::Machine machine;
  const vm::Result result = machine.callValue(*program_, callable, args);
  if (result.failed) {
    if (!result.error.empty() || !result.exception.isNone()) {
      return failedWith(result);
    }
    return lookupFailure("TypeError", "'" + typeName(callable) +
                                           "' object is not callable");
  }
  Outcome out;
  out.value = result.value;
  return out;
}

Outcome Env::callMethod(const Value& target, const std::string& name,
                        const std::vector<Value>& args) const {
  if (program_ == nullptr) {
    return lookupFailure("RuntimeError", "host::Env 没有绑定 Program");
  }
  // 容器 / 字符串的方法（`items.append(x)`）走语言的方法表：`detail::callMethod`
  // 就是 VM 的 kCallMethod 在处理非实例分支时用的那一个。扩展里常常要
  // 「往脚本传进来的列表里塞一个值」，而那条路必须与脚本里写的完全一致。
  if (!isInstance(target) && !isClass(target) &&
      target.type() != Value::Type::kObject) {
    std::string error;
    const Value produced =
        vm::detail::callMethod(target, name, args.empty() ? nullptr : args.data(),
                               static_cast<int>(args.size()), &error);
    if (!error.empty()) return lookupFailure("TypeError", error);
    // 语言层的方法失败走「待处理异常」旁路（比如 `list.pop()` 在下标越界
    // 时）。这里接手把它变成 Outcome，否则它会留在线程局部里、被下一次
    // 无关的调用取走——症状是「报错指向别的行」。
    std::string type;
    std::string message;
    if (takePendingException(&type, &message)) {
      return lookupFailure(type, message);
    }
    Outcome out;
    out.value = produced;
    return out;
  }

  // 其余三类（实例 / 类 / pylib 对象）都先读属性，再按值调用。这条与
  // `env.call(env.getAttr(...))` 同构，但省掉一次宿主侧的中间值；更重要的是
  // 「读不到属性」与「不是可调用」在 CPython 里是两个不同的异常，这里也
  // 分开报。
  Outcome member = getAttr(target, name);
  if (!member.ok()) return member;
  const Value& found = member.value;
  if (!isCallableValue(found)) {
    return lookupFailure("TypeError",
                         "'" + name + "' 不是方法（" + typeName(found) + "）");
  }
  return call(found, args);
}

// ── 便捷包装 ──

std::string Env::textOf(const Value& target, const std::string& name,
                        const std::string& fallback) const {
  Outcome out = getAttr(target, name);
  if (!out.ok()) return fallback;
  return out.value.toString();
}

long long Env::intOf(const Value& target, const std::string& name,
                     long long fallback) const {
  Outcome out = getAttr(target, name);
  if (!out.ok()) return fallback;
  return out.value.toInt();
}

bool Env::boolOf(const Value& target, const std::string& name,
                 bool fallback) const {
  Outcome out = getAttr(target, name);
  if (!out.ok()) return fallback;
  return out.value.toBool();
}

}  // namespace host
}  // namespace aipy
