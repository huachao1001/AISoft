#include "chat_preview.h"

#include <initializer_list>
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

constexpr auto kText = "#202124";
constexpr auto kHint = "#898F94";

Value blockStyle(const std::string& role) {
  if (role == "user") {
    return dict({{"markdown", "block"}, {"align", "right"}, {"width", "fit"},
                 {"max_width_percent", 70}, {"bg", "#F1F2F3"}, {"border_radius", 20},
                 {"pad_x", 16}, {"pad_y", 9}, {"margin_top", 0}, {"margin_bottom", 24}});
  }
  if (role == "attachments") {
    return dict({{"markdown", true}, {"align", "right"}, {"width", "fit"},
                 {"max_width_percent", 70}, {"pad_x", 0}, {"pad_y", 0},
                 {"margin_top", 0}, {"margin_bottom", 6}});
  }
  if (role == "output") {
    return dict({{"markdown", false}, {"trailing_link", true}, {"font_size", 14},
                 {"bold", true}, {"color", kText}, {"border_color", "#E6E9ED"},
                 {"border_width", 1}, {"border_radius", 16}, {"pad_x", 16},
                 {"pad_y", 14}, {"margin_top", 0}, {"margin_bottom", 17}});
  }
  if (role == "fold" || role == "trace") {
    return dict({{"markdown", true}, {"trailing_link", role == "fold"},
                 {"font_size", 13}, {"color", kHint},
                 {"pad_x", 0}, {"pad_y", 0}, {"margin_top", 0}, {"margin_bottom", 14}});
  }
  if (role == "compact") {
    return dict({{"markdown", true}, {"width", "fit"}, {"font_size", 12},
                 {"color", kHint}, {"bg", "#F1F2F3"}, {"border_radius", 16},
                 {"pad_x", 12}, {"pad_y", 6}, {"margin_top", 2},
                 {"margin_bottom", 14}});
  }
  if (role == "status" || role == "detail") {
    return dict({{"markdown", false}, {"font_size", role == "status" ? 12 : 11},
                 {"color", role == "status" ? "#2E7CF6" : kHint}, {"pad_x", 0},
                 {"pad_y", 0}, {"margin_top", 0}, {"margin_bottom", 2}});
  }
  if (role == "entry") {
    return dict({{"markdown", true}, {"trailing_link", true}, {"font_size", 13},
                 {"color", kHint}, {"pad_x", 7}, {"pad_y", 0},
                 {"margin_top", 0}, {"margin_bottom", 3}});
  }
  return dict({{"markdown", "block"}, {"pad_x", role == "entries" ? 7 : 0},
               {"pad_y", 0}, {"margin_top", 0}, {"margin_bottom", role == "entries" ? 16 : 17}});
}

std::string foldTitle(const Value::List& row) {
  const auto icon = row[2].toString();
  const auto url = row[3].toString();
  const auto leading = icon.empty() ? std::string() : "![ ](icon:" + icon + ")  ";
  const auto title = row[1].toString();
  if (url.empty()) return leading + title;
  // 标题保持整行可点击，箭头单独占最后一行。MarkdownPreview 的
  // trailing_link 会把最后一个链接贴到块的右边，而不是接在截断文本后面。
  // 右、下方向使用同一套 Chevron SVG，展开时切换为旋转后的资源。
  const char* arrow = row[4].toBool() ? "down" : "right";
  const char* alt = row[4].toBool() ? "⌄" : "›";
  return "[" + leading + "⟦" + title + "⟧](" + url + ")\n"
         "[![" + std::string(alt) + "](" + "icon:" + arrow + ")](" + url + ")";
}

}  // namespace

ChatPreview::ChatPreview() {
  setStyle(dict({
      {"link_underline", false}, {"font_family", "Microsoft YaHei UI"},
      {"body", kText}, {"strong", kText}, {"link", kHint},
      {"link_hover", kText}, {"inline_code", kText},
      {"code_text", kText}, {"code_bg", "#E9EAEB"}, {"code_border", "#D5D9DE"},
      {"inline_code_font", "Consolas"}, {"inline_code_bg", "#E9EAEB"},
      {"inline_code_border", "#D5D9DE"}, {"inline_code_border_width", 1},
      {"inline_code_radius", 5}, {"quote_bar", "#E7E9EB"}, {"quote_bar_width", 1},
      {"quote_indent", 17}, {"quote_text", kHint}, {"quote_bottom_gap", 0},
      {"custom_formats", Value::list({
          dict({{"scope", "inline"}, {"regex", "⟦(.+?)⟧"}, {"group", 1}, {"color", kHint}}),
          dict({{"scope", "inline"}, {"regex", "⟪(.+?)⟫"}, {"group", 1}, {"color", kText}})})}}));
}

void ChatPreview::present(const Value& parts, const Value& actions,
                          const Value& images, const Value& sources) {
  // 即使文本相同也要更新事件目标，切换会话时不能继续修改上个会话的字典。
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
    setProperty("image_sources", Value::dict(names, resources));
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
