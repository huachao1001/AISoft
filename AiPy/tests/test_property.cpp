// `kObject` 的属性机制（`MethodTable::properties`）。
//
// ── 为什么放在 test_value.cpp 之外 ──
//
// `test_value.cpp` 的判据是「对着 CPython 的可观察行为」。属性表不是
// Python 语义——它是**宿主对象把字段暴露给脚本**的那条通道，CPython 里
// 没有对应物（那边的 `p.properties` 就是一个普通 dict）。
//
// 所以这里的判据只能是「四种失败说四种话」那条设计：脚本看见的报错必须
// 能指出改哪一个字。混进 test_value 会让「这里红了是语义偏了还是报错文案
// 变了」分不清。
//
// ── 为什么需要它 ──
//
// 属性表是 ui 库的地基：`view.dragable = True` 能成立，全靠这一层转发。
// 它退化的方式极轻——`set` 被静默忽略，脚本以为改了界面、实际什么都没
// 发生。那种 bug 在 ui 的测试里表现为「某个效果没出现」，很难定位到这里。
#include "aipy/value.h"

#include "test_framework.h"

#include <string>

namespace aipy {
namespace {

// 一个最小的可读写宿主对象：一个 int 字段。
struct Counter {
  long long value = 0;
};

Counter* counterOf(const Value& self) {
  const ObjectData* data = self.asObject();
  if (data == nullptr) return nullptr;
  return static_cast<Counter*>(data->host);
}

Value readValue(const Value& self) {
  Counter* counter = counterOf(self);
  return Value(counter == nullptr ? 0LL : counter->value);
}

void writeValue(const Value& self, const Value& value) {
  Counter* counter = counterOf(self);
  if (counter != nullptr) counter->value = value.toInt();
}

Value readOnlyThing(const Value& self) {
  (void)self;
  return Value(std::string("const"));
}

void writeOnlyThing(const Value& self, const Value& value) {
  Counter* counter = counterOf(self);
  if (counter != nullptr) counter->value = value.toInt();
}

void destroyCounter(void* host) { delete static_cast<Counter*>(host); }

const PropertyEntry kCounterProperties[] = {
    // 可读可写
    {"value", &readValue, &writeValue},
    // 只读：get 有、set 是 nullptr
    {"read_only", &readOnlyThing, nullptr},
    // 只写：get 是 nullptr
    {"write_only", nullptr, &writeOnlyThing},
    {nullptr, nullptr, nullptr},
};

// 一个「名字是方法」的入口，用来验证读属性时给出的提示。
Value counterBump(const Value& self, const Value*, int) {
  Counter* counter = counterOf(self);
  if (counter != nullptr) ++counter->value;
  return Value();
}

const MethodEntry kCounterMethods[] = {
    {"bump", &counterBump},
    {nullptr, nullptr},
};

const MethodTable kCounterTable = {kCounterMethods, kCounterProperties};

Value makeCounter(long long initial) {
  auto* counter = new Counter();
  counter->value = initial;
  return Value::object(counter, &kCounterTable, &destroyCounter);
}

// ── findProperty ──

TEST(py_object_find_property_finds_every_kind) {
  const PropertyEntry* entry = findProperty(&kCounterTable, "value");
  CHECK(entry != nullptr);
  CHECK(entry->get != nullptr);
  CHECK(entry->set != nullptr);
}

TEST(py_object_find_property_returns_null_for_unknown) {
  CHECK(findProperty(&kCounterTable, "nope") == nullptr);
  // 方法名不是属性：它们在两张表里，不能互相兜底。
  CHECK(findProperty(&kCounterTable, "bump") == nullptr);
}

TEST(py_object_find_property_tolerates_no_table) {
  // 绝大多数 kObject（文件句柄、锁）没有属性表，这是正常形状。
  CHECK(findProperty(nullptr, "value") == nullptr);
  const MethodTable noProperties = {kCounterMethods, nullptr};
  CHECK(findProperty(&noProperties, "value") == nullptr);
}

TEST(py_object_find_property_rejects_empty_name) {
  CHECK(findProperty(&kCounterTable, std::string()) == nullptr);
}

// ── get / set 直接调（绕过 VM，验证表本身可用）──

TEST(py_object_property_get_and_set_round_trip) {
  const Value object = makeCounter(7);
  const PropertyEntry* entry = findProperty(&kCounterTable, "value");
  CHECK(entry != nullptr);
  CHECK_EQ(entry->get(object).toInt(), 7LL);

  entry->set(object, Value(42LL));
  CHECK_EQ(entry->get(object).toInt(), 42LL);
}

TEST(py_object_write_only_has_no_getter) {
  // 这一条是「不做静默存储」的判据：只写属性必须**没有** get，于是 VM
  // 读它时能报出「只写属性」。如果哪天为了省事给读写都挂上，这里会红。
  const PropertyEntry* entry = findProperty(&kCounterTable, "write_only");
  CHECK(entry != nullptr);
  CHECK(entry->get == nullptr);
  CHECK(entry->set != nullptr);
}

TEST(py_object_read_only_has_no_setter) {
  const PropertyEntry* entry = findProperty(&kCounterTable, "read_only");
  CHECK(entry != nullptr);
  CHECK(entry->get != nullptr);
  CHECK(entry->set == nullptr);
  CHECK(entry->get(makeCounter(0)).toString() == "const");
}

// ── 表结构本身（`{kLockMethods}` 这种聚合初始化必须继续可用）──

TEST(py_object_method_table_defaults_to_no_properties) {
  // threading.Lock 之类只有方法：`{kMethods}` 少写一个字段必须仍然合法。
  // 这条锁住的是「pages 全部要改」的那类退化——加了 properties 之后
  // 忘了给默认值，所有老库都会编译失败。
  const MethodTable methodsOnly = {kCounterMethods};
  CHECK(methodsOnly.methods == kCounterMethods);
  CHECK(methodsOnly.properties == nullptr);
}

}  // namespace
}  // namespace aipy
