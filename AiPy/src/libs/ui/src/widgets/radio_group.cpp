// `RadioGroup`：一组单选钮的互斥。
//
// 互斥走 `OptionView::groupSync` 而不是复用 `onChange`：脚本也可以挂
// `on_change`，两者写同一个槽会互相覆盖，结果取决于谁后赋值。
#include "aipy/ui/ui.h"

#include <algorithm>

namespace aipy {
namespace ui {

// ── RadioGroup ──

RadioGroup::RadioGroup() {
  orientation = Orientation::kVertical;
  gap = 6;
}

void RadioGroup::add(const ViewPtr& child) {
  View::add(child);
  // 只认单选项：混进别的控件不该改变「一组里只有一个选中」的语义。
  auto* option = dynamic_cast<OptionView*>(child.get());
  if (option == nullptr) return;
  option->radio = true;
  option->groupSync = [this, option](const Value& on) {
    if (!on.toBool()) return;
    for (const ViewPtr& peer : children_) {
      auto* other = dynamic_cast<OptionView*>(peer.get());
      if (other == nullptr || other == option) continue;
      other->notifyOnToggle = false;
      other->checked = false;
      other->notifyOnToggle = true;
    }
    // ── 用户点一下也要让组的 `on_change` 响 ──
    //
    // 鼠标点击走的是 `OptionView::toggle` → 这里（`groupSync`），而不是
    // `setCheckedIndex` → `syncFrom`。早先只有 `syncFrom` 会调组级
    // `onChange`，于是「脚本设 checked_index」能触发、**用户点一下却不触发**
    // ——症状是「选了格式，输出路径的扩展名没变」，而框里的单选圈明明已经
    // 换过去了。脚本侧完全看不出差别，因为它读到的 checked_index 是对的。
    //
    // 组级回调必须放在兄弟清空之后：回调里读 `checked_index` 时状态得是定的。
    if (onChange) onChange(Value(static_cast<long long>(checkedIndex())));
  };
  ensureInitialChoice();
}

int RadioGroup::checkedIndex() const {
  int index = 0;
  for (const ViewPtr& child : children_) {
    auto* option = dynamic_cast<OptionView*>(child.get());
    if (option == nullptr) continue;
    if (option->checked) return index;
    ++index;
  }
  return -1;
}

void RadioGroup::syncFrom(int index) {
  // 回调里可能再次调用 setCheckedIndex：嵌套时只同步外观，通知留给最外层，
  // 否则回调 → 同步 → 回调 会一直递归下去。
  const bool nested = syncing_;
  syncing_ = true;
  int at = 0;
  OptionView* chosen = nullptr;
  for (const ViewPtr& child : children_) {
    auto* option = dynamic_cast<OptionView*>(child.get());
    if (option == nullptr) continue;
    const bool want = at == index;
    if (option->checked != want) {
      option->notifyOnToggle = false;
      option->checked = want;
      option->notifyOnToggle = true;
      if (want) chosen = option;
    }
    ++at;
  }
  syncing_ = false;
  if (nested) return;
  invalidate();
  // 新选中的那个要通知脚本：`radios.checked_index = 2` 与用户手点一下
  // 在脚本看来是同一件事。放在循环外只发一次，顺序也就确定了——循环里发
  // 会在「先清旧的」那一步先触发一次「没选中」。
  if (chosen != nullptr && chosen->notifyOnToggle && chosen->onChange) {
    chosen->onChange(Value(true));
  }
  // 组级回调放在子项之后：它读 `checked_index` 时状态已经定了，而子项那条
  // 回调里改选中态（`r2.checked = True`）也会先反映到下标上。
  if (onChange) onChange(Value(static_cast<long long>(index)));
}

void RadioGroup::setCheckedIndex(int index) {
  if (index < 0) return;
  if (checkedIndex() == index) return;
  syncFrom(index);
}

void RadioGroup::ensureInitialChoice() {
  if (initialChoiceDone_) return;
  for (const ViewPtr& child : children_) {
    auto* option = dynamic_cast<OptionView*>(child.get());
    if (option == nullptr) continue;
    initialChoiceDone_ = true;
    if (checkedIndex() < 0) syncFrom(0);
    return;
  }
}

bool RadioGroup::setProperty(const std::string& name, const Value& value) {
  if (name == "row_gap") {
    // `row_gap` 是旧名字（RadioGroup 先有它、GroupView 后加 gap）。映射过去
    // 而不是各存一份：两个字段同时存在时，谁生效取决于绘制读哪个，而那
    // 正是「设了没生效」的来源。
    gap = std::max(0, static_cast<int>(value.toInt()));
    requestLayout();
    return true;
  }
  if (name == "checked_index") {
    setCheckedIndex(static_cast<int>(value.toInt()));
    return true;
  }
  return GroupView::setProperty(name, value);
}

Value RadioGroup::getProperty(const std::string& name) const {
  if (name == "checked_index") {
    return Value(static_cast<long long>(checkedIndex()));
  }
  if (name == "row_gap") return Value(static_cast<long long>(gap));
  return GroupView::getProperty(name);
}


}  // namespace ui
}  // namespace aipy
