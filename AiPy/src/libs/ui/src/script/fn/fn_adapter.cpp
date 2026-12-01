// `ui.Adapter`：C++ 定义的适配器基类，脚本可以继承它。
//
// ── 它解决什么 ──
//
// 给列表挂数据源原本有五条路，全部是「逐个属性赋一个函数」：
//
//     lst.count_source = self.count
//     lst.item_source  = self.title
//     lst.row_factory  = self.make_row
//     lst.on_bind      = self.bind_row
//     lst.on_recycle   = self.recycle_row
//
// 五条赋值看起来像适配器，实际是五根独立的线。少写一条不会有任何报错，
// 症状是「列表空白」或「项视图永远不回收」——而两个症状都不指向「漏了第
// 四行」。Android 里这五件事是 `RecyclerView.Adapter` 的一个类，写不写
// 由编译器盯着。这个类补的就是那一层。
//
// ── 为什么在 C++ 定义，不在脚本里定义 ──
//
// 脚本定义的基类只能由**写了它的那个脚本**提供，而适配器基类是库的一部分：
// 每个用列表的脚本都该能 import 到它，不该各自抄一份。所以它是 pylib 导出
// 的一个类值——`ui.Adapter` 本身就是一个类对象。
//
// 为此语言层补了「原生函数值」（`makeNativeFunction`）：类的成员表只装
// 函数值，而脚本函数值必须先有字节码。原生函数值让 C++ 的一段代码也成为
// 函数值，于是继承、绑定、调用全部走脚本方法那条现成的路。
//
// ── 子类可以不覆写任何方法 ──
//
// 五个方法都有合理的默认实现：零条数据、无非就是空列表；绑定时把 `item`
// 当文本写进项视图。所以 `class Mine(ui.Adapter):` 之后可以只覆写
// `get_count` 与 `get_item`，其余保持默认——这与 Android 里
// `onCreateViewHolder` 有默认实现是同一件事。
#include "aipy/pylib.h"
#include "aipy/ui/ui.h"

#include <string>
#include <vector>

namespace {

using aipy::Value;

// 适配器类值本身缓存一份：每次 `ui.Adapter` 都新建一个类对象的话，两个
// 子类的「同一个基类」在 `isinstance` 与 MRO 里就成了两个不同的类。
//
// 生命周期：进程级单例。Value 的堆载荷是引用计数的，静态变量持有一份引用
// 不会泄漏到「进程退出时 GIL 已关」那种场景——这里没有 GIL，引用计数归零
// 会走 HeapData 的析构，而它只释放内存。
const Value& adapterClass() {
  static const Value cached = [] {
    // 五个方法。签名统一是 `(self, args...)`：脚本侧的形参形状与它们一致
    // ——`def get_count(self)`、`def get_item(self, index)`。
    //
    // 默认实现都从 `self` 上读属性，因为它们要被**子类**覆写；基类的版本
    // 只提供「不覆写也能跑」的兜底。取值走 `self.<名字>` 而不是 C++ 成员：
    // 子类是脚本类，它的状态全在实例字段里。
    auto getCount = [](const Value& self, const Value*, int) -> Value {
      // 默认零条。不猜「items 有多长」：适配器与 `items` 是两条路，
      // 猜错的表现是「设了 items 却显示适配器的 0 条」。
      if (!aipy::isInstance(self)) return Value(0LL);
      return Value(0LL);
    };
    auto getItem = [](const Value& self, const Value* args, int count) -> Value {
      (void)self;
      (void)args;
      (void)count;
      return Value();
    };
    auto createView = [](const Value& self, const Value* args, int count) -> Value {
      (void)self;
      int index = 0;
      if (count >= 1 && args != nullptr) index = static_cast<int>(args[0].toInt());
      if (index < 0) index = 0;
      aipy::ui::ViewPtr view = aipy::ui::createView("label");
      if (!view) return Value();
      return aipy::ui::wrapView(view);
    };
    auto bindView = [](const Value& self, const Value* args, int count) -> Value {
      (void)self;
      if (count < 3 || args == nullptr) return Value();
      aipy::ui::ViewPtr view = aipy::ui::unwrapView(args[0]);
      if (!view) return Value();
      const Value& item = args[2];
      view->text = item.isNone() ? std::string() : item.toString();
      return Value();
    };
    auto recycleView = [](const Value& self, const Value*, int) -> Value {
      (void)self;
      // 默认什么也不做：项视图的状态清理由使用者决定（取消一个还没回来的
      // 异步图标之类的）。基类里假装做点什么只会掩盖「子类没覆写」。
      return Value();
    };

    aipy::List keys;
    aipy::List values;
    auto add = [&keys, &values](const char* name, aipy::ObjectMethod fn) {
      keys.push_back(Value(name));
      values.push_back(
          aipy::makeNativeFunction(fn, std::string("Adapter.") + name));
    };
    add("get_count", getCount);
    add("get_item", getItem);
    add("create_view", createView);
    add("bind_view", bindView);
    add("recycle_view", recycleView);

    aipy::List bases;  // 没有基类：适配器是根
    return aipy::makeClass("Adapter", std::move(bases), std::move(keys),
                           std::move(values));
  }();
  return cached;
}

// `ui.adapter()` —— 把 `ui.Adapter` 这个类值交出去。
//
// 写成函数而不是模块级常量，是因为本语言没有「模块对象」（见 AGENTS.md
// 「本地模块」一节：`import sys` 只登记名字，不构造模块）。`sys.argv()`
// 同样因为这个原因是个函数。
Value adapterImpl(const Value*, int) { return adapterClass(); }

}  // namespace

AIPY_PYLIB_FUNCTION(ui, adapter, adapterImpl);
