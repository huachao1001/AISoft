#pragma once

#include "aipy/ui/ui.h"

#include <map>
#include <string>
#include <vector>

namespace agentclient {

// Codev 文件树：复用 AiPy TreeView 的折叠、滚动与选中，只定制行内容。
class FileTreeView final : public aipy::ui::TreeView {
 public:
  FileTreeView();

  void setStatuses(const aipy::Value& value);
  bool setProperty(const std::string& name, const aipy::Value& value) override;
  aipy::Value getProperty(const std::string& name) const override;
  bool dispatchRightClick(int windowX, int windowY) override;

 protected:
  aipy::ui::ViewPtr createRowView(int index) override;
  void bindRowView(const aipy::ui::ViewPtr& view, int index,
                   const aipy::Value& item) override;

 private:
  aipy::ui::IconPtr iconFor(const std::string& label, bool dir) const;

  std::vector<std::string> statuses_;
  aipy::ui::IconPtr iconFile_;
  mutable std::map<std::string, aipy::ui::IconPtr> typeIcons_;
};

}  // namespace agentclient
