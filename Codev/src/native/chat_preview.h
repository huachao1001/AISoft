#pragma once

#include "aipy/ui/ui.h"

namespace agentclient {

// 整个会话共用一份排版和选区。消息类型、活动状态和本地附件只存在于客户端。
class ChatPreview final : public aipy::ui::MarkdownPreview {
 public:
  ChatPreview();
  void present(const aipy::Value& parts, const aipy::Value& actions,
               const aipy::Value& images, const aipy::Value& sources);

 private:
  void activateLink(const std::string& url) override;
  bool canSelectLinkText(const std::string& url) const override;
  aipy::Value actions_;
  aipy::Value images_;
  aipy::Value imageSources_;
};

}  // namespace agentclient
