#include "chat_preview.h"

#include <initializer_list>
#include <map>
#include <string>
#include <utility>

namespace agentclient {
namespace {

using aipy::Value;

Value dict(std::initializer_list<std::pair<const char*, Value>> fields) {
  Value::List keys, values;
  for (const auto& field : fields) {
    keys.emplace_back(field.first);
    values.push_back(field.second);
  }
  return Value::dict(keys, values);
}

Value lookup(const Value& object, const std::string& key) {
  const auto index = object.isDict() ? object.dictIndex(Value(key)) : -1;
  return index < 0 ? Value() : object.dictValues()[static_cast<std::size_t>(index)];
}

bool sameValue(const Value& left, const Value& right) {
  // 宿主对象按真实指针比较；容器递归比较，避免重复设置相同的图片映射。
  if (left.type() != right.type()) return false;
  switch (left.type()) {
    case Value::Type::kNone:
    case Value::Type::kEllipsis:
      return true;
    case Value::Type::kBool:
      return left.toBool() == right.toBool();
    case Value::Type::kInt:
      return left.toInt() == right.toInt();
    case Value::Type::kFloat:
      return left.toFloat() == right.toFloat();
    case Value::Type::kString:
    case Value::Type::kBytes:
      return left.asString() == right.asString();
    case Value::Type::kList:
    case Value::Type::kTuple:
    case Value::Type::kSet: {
      const auto& a = left.asList();
      const auto& b = right.asList();
      if (a.size() != b.size()) return false;
      for (std::size_t i = 0; i < a.size(); ++i) {
        if (!sameValue(a[i], b[i])) return false;
      }
      return true;
    }
    case Value::Type::kDict: {
      const auto& keys = left.dictKeys();
      const auto& values = left.dictValues();
      if (keys.size() != right.dictKeys().size()) return false;
      for (std::size_t i = 0; i < keys.size(); ++i) {
        const auto index = right.dictIndex(keys[i]);
        if (index < 0) return false;
        if (!sameValue(values[i],
                       right.dictValues()[static_cast<std::size_t>(index)])) {
          return false;
        }
      }
      return true;
    }
    case Value::Type::kHost:
      return left.asHost() == right.asHost();
    case Value::Type::kObject:
      return left.asObject() == right.asObject();
    default:
      return left.identity() == right.identity();
  }
}

constexpr auto kText = "#202124";
constexpr auto kHint = "#898F94";

const Value& blockStyle(const std::string& role) {
  static const std::map<std::string, Value> styles = {
      {"user", dict({{"markdown", "block"}, {"align", "right"}, {"width", "fit"},
                     {"max_width_percent", 70}, {"bg", "#F1F2F3"}, {"border_radius", 20},
                     {"pad_x", 16}, {"pad_y", 9}, {"margin_top", 0}, {"margin_bottom", 24}})},
      {"attachments", dict({{"markdown", true}, {"align", "right"}, {"width", "fit"},
                            {"max_width_percent", 70}, {"pad_x", 0}, {"pad_y", 0},
                            {"margin_top", 0}, {"margin_bottom", 6}})},
      {"output", dict({{"markdown", false}, {"trailing_link", true}, {"font_size", 14},
                       {"bold", true}, {"color", kText}, {"border_color", "#E6E9ED"},
                       {"border_width", 1}, {"border_radius", 16}, {"pad_x", 16},
                       {"pad_y", 14}, {"margin_top", 0}, {"margin_bottom", 17}})},
      {"fold", dict({{"markdown", true}, {"single_line", true},
                     {"font_size", 13}, {"color", kHint},
                     {"pad_x", 0}, {"pad_y", 0}, {"margin_top", 0}, {"margin_bottom", 14}})},
      {"trace", dict({{"markdown", true}, {"single_line", false},
                      {"font_size", 13}, {"color", kHint},
                      {"pad_x", 0}, {"pad_y", 0}, {"margin_top", 0}, {"margin_bottom", 14}})},
      {"compact", dict({{"markdown", true}, {"single_line", true},
                        {"font_size", 13}, {"color", kHint},
                        {"pad_x", 0}, {"pad_y", 0}, {"margin_top", 0}, {"margin_bottom", 14}})},
      {"status", dict({{"markdown", false}, {"font_size", 12},
                       {"color", "#2E7CF6"}, {"pad_x", 0},
                       {"pad_y", 0}, {"margin_top", 0}, {"margin_bottom", 2}})},
      {"detail", dict({{"markdown", false}, {"font_size", 11},
                       {"color", kHint}, {"pad_x", 0},
                       {"pad_y", 0}, {"margin_top", 0}, {"margin_bottom", 2}})},
      {"entry", dict({{"markdown", true}, {"single_line", true}, {"font_size", 13},
                      {"color", kHint}, {"pad_x", 7}, {"pad_y", 0},
                      {"margin_top", 0}, {"margin_bottom", 3}})},
      {"entries", dict({{"markdown", "block"}, {"pad_x", 7},
                        {"pad_y", 0}, {"margin_top", 0}, {"margin_bottom", 16}})},
      {"assistant", dict({{"markdown", "block"}, {"pad_x", 0},
                          {"pad_y", 0}, {"margin_top", 0}, {"margin_bottom", 17}})},
  };
  const auto found = styles.find(role);
  return found == styles.end() ? styles.at("assistant") : found->second;
}

std::string foldTitle(const Value::List& row) {
  const auto icon = row[2].toString();
  const auto url = row[3].toString();
  const auto leading = icon.empty() ? std::string() : "![ ](icon:" + icon + ")  ";
  const auto title = row[1].toString();
  if (url.empty()) return leading + title;
  // 箭头紧跟在标题文字后面，文字与箭头都指向同一个折叠链接。
  // 右、下方向使用同一套 Chevron SVG，展开时切换为旋转后的资源。
  const char* arrow = row[4].toBool() ? "down" : "right";
  const char* alt = row[4].toBool() ? "⌄" : "›";
  return "[" + leading + "⟦" + title + "⟧](" + url + ") "
         "[![" + std::string(alt) + "](" + "icon:" + arrow + ")](" + url + ")";
}

}  // namespace

ChatPreview::ChatPreview() {
  setStyle(dict({
      {"link_underline", false},
      {"body", kText}, {"strong", kText}, {"link", kHint},
      {"link_hover", kText}, {"inline_code", kText},
      {"code_text", kText}, {"code_bg", "#E9EAEB"}, {"code_border", "#D5D9DE"},
      {"inline_code_bg", "#E9EAEB"},
      {"inline_code_border", "#D5D9DE"}, {"inline_code_border_width", 1},
      {"inline_code_radius", 5}, {"quote_bar", "#E7E9EB"}, {"quote_bar_width", 1},
      {"quote_indent", 17}, {"quote_text", kHint}, {"quote_bottom_gap", 0},
      {"custom_formats", Value::list({
          dict({{"scope", "inline"}, {"regex", "⟦(.+?)⟧"}, {"group", 1}, {"color", kHint}}),
          dict({{"scope", "inline"}, {"regex", "⟪(.+?)⟫"}, {"group", 1}, {"color", kText}})})}}));
}

void ChatPreview::present(const Value& parts, const Value& actions,
                          const Value& images, const Value& sources) {
  // 事件目标字典必须始终指向当前会话的步骤对象，点击展开时才不会改到旧会话；
  // 这里只复制引用，不触发重排，性能开销可以忽略。
  actions_ = actions;
  images_ = images;
  if (sources.isDict()) {
    auto resources = sources.dictValues();
    const auto& names = sources.dictKeys();
    for (std::size_t i = 0; i < names.size(); ++i) {
      if (images.dictIndex(names[i]) < 0) continue;
      resources[i] = dict({{"image", resources[i]}, {"width", 109}, {"height", 80},
                           {"margin_y", 3}, {"border_radius", 10}, {"border_color", "#DDE0E3"}});
    }
    Value next = Value::dict(names, resources);
    // 图片映射未变化时保留原属性，避免重设 image_sources 触发缓存刷新。
    if (!sameValue(imageSources_, next)) {
      imageSources_ = next;
      setProperty("image_sources", std::move(next));
    }
  }
  if (parts.isNone()) return;
  std::vector<FormattedBlock> blocks;
  blocks.reserve(parts.asList().size());
  for (const auto& part : parts.asList()) {
    if (!part.isList() || part.asList().size() < 2) continue;
    const auto& row = part.asList();
    const auto blockRole = row[0].toString();
    auto body = row[1].toString();
    if (blockRole == "fold" && row.size() == 5) {
      body = foldTitle(row);
    } else if (blockRole == "output" && row.size() == 3) {
      body += "\n[打开](" + row[2].toString() + ")";
    }
    blocks.push_back({blockStyle(blockRole), std::move(body)});
  }
  setFormattedBlocks(std::move(blocks));
}

bool ChatPreview::canSelectLinkText(const std::string& url) const {
  // 活动标题、工具和命令的展开开关按按钮交互。文件链接与普通正文仍可以拖选。
  const auto action = lookup(actions_, url);
  return !action.isDict() || lookup(action, "kind").toString() == "file";
}

void ChatPreview::activateLink(const std::string& url) {
  if (!onLink) return;
  // 仅接受本轮明确登记的图片和活动，普通 Markdown 链接交给宿主做路径校验。
  const auto image = lookup(images_, url);
  const auto action = lookup(actions_, url);
  if (!image.isNone()) {
    onLink(Value::list({"image", image}));
  } else if (!action.isDict()) {
    onLink(Value::list({"link", url}));
  } else if (lookup(action, "kind").toString() == "file") {
    onLink(Value::list({"file", lookup(action, "path")}));
  } else {
    const char* key = "expanded";
    if (url.find("/command/") != std::string::npos) {
      key = "command_expanded";
    } else if (url.find("/tool/") != std::string::npos) {
      key = url.size() >= 7 && url.compare(url.size() - 7, 7, "/output") == 0
                ? "output_expanded" : "tool_expanded";
    }
    aipy::setItem(action, Value(key), Value(!lookup(action, key).toBool()));
    onLink(Value::list({"toggle", action}));
  }
}

}  // namespace agentclient
