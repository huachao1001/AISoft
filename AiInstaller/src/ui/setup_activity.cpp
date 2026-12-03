// 通用安装界面实现
//
// 界面只负责：把清单文案贴上去、收集目录与范围、展示进度与结果。
// 落盘、配置、命令、快捷方式、卸载全在 AiInstaller 的 install.cpp 里。
//
// 安装必须跑在工作线程上：runInstall() 会同步复制几十 MB 文件、等注册命令
// 返回，占满 UI 线程期间进度条一格都不会动，窗口也不响应重绘。这里用
// 「工作线程 + 互斥量快照 + 定时取走」的方式更新界面，与 AiZip 的进度
// 对话框同一套路子。
#include "ui/setup_activity.h"

#include "AiInstaller/package.h"
#include "AiUI/font.h"
#include "AiUI/platform.h"
#include "AiUI/widgets/button.h"
#include "AiUI/widgets/image_view.h"
#include "AiUI/widgets/option_view.h"

#include <string>

namespace AiInstaller {
namespace ui {
namespace {

// 刷新界面的节奏。进度回调可能一步一次，没必要每次都投递窗口消息。
constexpr int kRefreshMs = 60;

// 挽留页文案的兜底。清单的 [maintain] 没写就用这里——安装器不该因为应用
// 没定制文案就显示空白页，而「劝人先试试修复」这句话本来就该由通用件来说。
constexpr const wchar_t* kDefaultKeepTitle = L"其实不用卸载";
constexpr const wchar_t* kDefaultKeepMessage =
    L"程序有点不对劲时，先试试「修复」：它重写右键菜单与文件关联，"
    L"程序文件和你自己的设置都保留。";

}  // namespace

// 定义在头文件里前向声明过的具名类：安装界面需要在成员里持有它。
class TickView : public AiUI::View {
 public:
  explicit TickView(std::function<void()> tick) : tick_(std::move(tick)) {}
  void schedule(int ms) { postDelayed(ms); }
  // 取消已排队的回调。postDelayed 是 protected，只有 View 内部能调。
  void cancel() { postDelayed(0); }

 protected:
  void onDelayed() override {
    if (tick_) tick_();
  }

 private:
  std::function<void()> tick_;
};

void SetupActivity::setManifest(const Manifest& manifest) {
  manifest_ = manifest;

  AppInfo app;
  app.displayName = manifest.displayName;
  app.version = manifest.version;
  app.publisher = manifest.publisher;
  app.exeName = manifest.exeName;
  app.installSubdir = manifest.installSubdir;
  app.afterInstall = manifest.afterInstall;
  app_ = std::move(app);
}

void SetupActivity::setAutoRequest(const std::wstring& dir, Scope scope, RequestMode mode) {
  autoInstall_ = true;
  autoDir_ = dir;
  autoScope_ = scope;
  autoMode_ = mode;
}

void SetupActivity::setAutoUninstall(const std::wstring& installDir, const Manifest& manifest) {
  autoUninstall_ = true;
  uninstallDir_ = installDir;
  setManifest(manifest);
}

void SetupActivity::setMaintain(const std::wstring& installDir, const Manifest& manifest) {
  maintain_ = true;
  maintainDir_ = installDir;
  setManifest(manifest);
}

void SetupActivity::setAbortWith(const std::wstring& message) {
  abort_ = true;
  abortMessage_ = message;
}

void SetupActivity::onCreate() {
  // 维护通道的标题与说明单独一套：这一页要问的是「修复还是卸载」，
  // 贴着「安装爱压」的标题会让人以为点错了程序。
  const std::wstring headTitle =
      maintain_ && !manifest_.maintainTitle.empty()
          ? manifest_.maintainTitle
          : (manifest_.title.empty() ? manifest_.displayName : manifest_.title);
  const std::wstring headDescription =
      maintain_ ? manifest_.maintainDescription : manifest_.description;

  // 窗口标题同样要换：任务栏与 Alt+Tab 里显示的是它，写着「安装爱压」
  // 而窗口里在问「要不要卸载」会让人怀疑点错了文件。
  const std::wstring baseTitle = maintain_
                                     ? headTitle
                                     : (manifest_.windowTitle.empty() ? manifest_.displayName
                                                                      : manifest_.windowTitle);
  setTitle(baseTitle);

  if (auto* view = findView<AiUI::TextView>("title")) {
    view->setText(headTitle);
  }
  if (auto* view = findView<AiUI::TextView>("description")) {
    view->setText(headDescription);
    // 清单没写说明时把整行收起来，别留一条空白
    view->show(!headDescription.empty());
  }
  if (auto* button = findView<AiUI::Button>("btnInstall")) {
    button->setLabel(manifest_.installText);
  }
  if (auto* button = findView<AiUI::Button>("btnCancel")) {
    button->setLabel(manifest_.cancelText);
  }
  if (auto* button = findView<AiUI::Button>("btnBrowse")) {
    button->setLabel(manifest_.browseText);
  }

  // 清单里的 logo 由入口先解到临时文件再传进来：图片只能按路径解码，
  // 而解包要读安装包本身，那是入口的职责，界面不该自己去开文件。
  //
  // 维护通道没有 logo：卸载副本的载荷为空。这时用安装目录里主程序的系统
  // 图标，用户一眼认出是这个程序，比空白或安装器图标都好。
  if (auto* logo = findView<AiUI::ImageView>("logo")) {
    if (!logoPath_.empty()) {
      logo->loadFile(logoPath_);
      logo->show(logo->hasImage());
    } else if (installedIcon_.isValid()) {
      logo->setImage(installedIcon_);
      logo->show(true);
    } else {
      logo->show(false);
    }
  }

  scopeGroup_ = findView<AiUI::RadioGroup>("scopeGroup");
  dirBox_ = findView<AiUI::InputBox>("dir");
  hint_ = findView<AiUI::TextView>("hint");
  bar_ = findView<AiUI::ProgressBar>("bar");
  progressText_ = findView<AiUI::TextView>("progressText");
  runAfterBox_ = findView<AiUI::CheckBox>("runAfter");
  btnFinish_ = findView<AiUI::Button>("btnFinish");

  configPage_ = findView<AiUI::View>("configPage");
  progressPage_ = findView<AiUI::View>("progressPage");
  donePage_ = findView<AiUI::View>("donePage");
  maintainPage_ = findView<AiUI::View>("maintainPage");
  keepPage_ = findView<AiUI::View>("keepPage");

  setupMaintainPage();

  // 只支持当前用户的应用不该显示范围选项：选了也装不了
  if (auto* scopeRow = findView<AiUI::View>("scopeRow")) {
    scopeRow->show(manifest_.showScope);
  }
  if (auto* label = findView<AiUI::RadioButton>("scopeUser")) {
    label->setLabel(manifest_.currentUserText);
  }
  if (auto* label = findView<AiUI::RadioButton>("scopeAll")) {
    label->setLabel(manifest_.allUsersText);
  }

  if (scopeGroup_) {
    scopeGroup_->setOnChange([this](int index) {
      applyScope(index == 1 ? Scope::kAllUsers : Scope::kCurrentUser, true);
    });
    // 默认「所有用户」：装一次全机可用，省得每个账户再装一遍
    scopeGroup_->setCheckedIndex(manifest_.showScope ? 1 : 0);
  }

  // 提权重试时目录由命令行带来，不能被默认值覆盖，所以这里只刷提示、不重算目录
  applyScope(manifest_.showScope ? Scope::kAllUsers : Scope::kCurrentUser, !autoInstall_);

  // 已经装过就别再让人挑第二个位置。
  //
  // 同一个应用装两份会互相覆盖注册表项与快捷方式，卸载其中一份就把另一份的
  // 菜单也摘了，用户看到的是「装好的程序不见了」。所以这里不是再问一遍
  // 「装哪里」，而是直接指着原位置做覆盖升级。
  if (!autoUninstall_) {
    const InstalledInfo installed = queryInstalled(app_.displayName, selectedScope());
    if (installed.found) {
      // 范围也要回到登记它的那个根键：装成 HKCU 却按 HKLM 再装一遍，
      // 两边各留一条卸载项，卸载只清一边，另一条就永远留着。
      // 先切范围再填目录：切范围会触发 onChange 重算默认目录。
      if (scopeGroup_) scopeGroup_->setCheckedIndex(installed.scope == Scope::kAllUsers ? 1 : 0);

      if (autoInstall_) {
        // 静默安装与提权重试都没有「用户当场改主意」这回事：既然装过，
        // 目录与范围都回到原处，否则会变成「文件写到旧目录、卸载项登记到
        // 另一个根键」，卸载时只清一边。
        autoScope_ = installed.scope;
        autoDir_ = installed.dir;
      } else {
        if (dirBox_) {
          dirBox_->setText(installed.dir);
          dirBox_->setEnabled(false);
        }
        if (auto* browseButton = findView<AiUI::Button>("btnBrowse")) {
          browseButton->setEnabled(false);
        }
        if (scopeGroup_) scopeGroup_->setEnabled(false);
        if (hint_) {
          hint_->setText(L"检测到已经安装，点「安装」将覆盖升级到原目录。");
          hint_->show(true);
        }
      }
    }
  }

  if (auto* browseButton = findView<AiUI::Button>("btnBrowse")) {
    browseButton->setOnClick([this] { browse(); });
  }
  if (auto* installButton = findView<AiUI::Button>("btnInstall")) {
    installButton->setOnClick([this] { runInstall(); });
  }
  if (auto* cancel = findView<AiUI::Button>("btnCancel")) {
    cancel->setOnClick([this] { close(); });
  }
  if (btnFinish_) {
    btnFinish_->setLabel(L"完成");
    btnFinish_->setOnClick([this] { finish(); });
  }

  // 完成页的「立即打开」：清单给了 afterInstall 才有意义，否则整行收起
  if (runAfterBox_) {
    const bool canRun = !manifest_.afterInstall.empty();
    runAfterBox_->show(canRun);
    runAfterBox_->setLabel(manifest_.runAfterText);
    runAfterBox_->setChecked(manifest_.runAfterChecked, false);
  }

  showStage(maintain_ ? Stage::kMaintain : Stage::kConfig);

  // 不是安装包：直接告知并退出，别让用户对着一个空界面点
  if (abort_) {
    showMessage(abortMessage_, true);
    close();
    return;
  }

  // 静默卸载：没有人会来点按钮，直接删完退出
  if (autoUninstall_) {
    runUninstall();
    return;
  }

  // 卸载副本：先问「修复还是卸载」，不直接删
  if (maintain_) {
    job_ = Job::kInstall;
    return;
  }

  // 提权后的新进程：按带过来的选择直接执行，用户只需在 UAC 上点一次「是」。
  // 三种模式共用这条通道：只认 --elevated-retry 会把修复跑成一次重装。
  if (autoInstall_) {
    if (autoMode_ != RequestMode::kInstall) {
      maintain_ = true;
      maintainDir_ = autoDir_;
      if (autoMode_ == RequestMode::kRepair) {
        runRepair();
      } else {
        runUninstall();
      }
      return;
    }

    // 顺序要紧：先设范围再设目录。设范围会触发 onChange 重算默认目录，
    // 反过来会被覆盖，装到用户没指定的地方去。
    if (scopeGroup_) scopeGroup_->setCheckedIndex(autoScope_ == Scope::kAllUsers ? 1 : 0);
    // 一定为 true：静默安装不传目录，得按范围算出默认值，否则界面上是个
    // 空字符串，install() 会以「请填写安装目录」失败。
    applyScope(autoScope_, true);
    // 命令行明确带了目录时以它为准，覆盖刚算出的默认值
    if (!autoDir_.empty() && dirBox_) dirBox_->setText(autoDir_);
    runInstall();
  }
}

// 维护页与挽留页都在 onCreate 里装配：控件是布局生成的，装配代码跟着走。
//
// 文案留空就用界面层的兜底：卸载界面本来就是个通用件，不该因为某个应用
// 没写 [maintain] 就显示一个空白的挽留页。
void SetupActivity::setupMaintainPage() {
  maintainGroup_ = findView<AiUI::ChoiceCardGroup>("maintainGroup");

  if (auto* repair = findView<AiUI::ChoiceCard>("cardRepair")) {
    repair->setTitle(manifest_.repairText);
    if (!manifest_.repairDetail.empty()) repair->setDetail(manifest_.repairDetail);
  }
  if (auto* uninstall = findView<AiUI::ChoiceCard>("cardUninstall")) {
    uninstall->setTitle(manifest_.uninstallText);
    if (!manifest_.uninstallDetail.empty()) uninstall->setDetail(manifest_.uninstallDetail);
  }

  // 默认停在「修复」：大多数人点开卸载程序是想修，不是想删
  if (maintainGroup_) maintainGroup_->setCheckedIndex(0);

  if (auto* button = findView<AiUI::Button>("btnMaintain")) {
    button->setOnClick([this] { continueFromMaintain(); });
  }
  if (auto* button = findView<AiUI::Button>("btnMaintainCancel")) {
    button->setOnClick([this] { close(); });
  }

  // 挽留页
  if (auto* icon = findView<AiUI::ImageView>("keepIcon")) {
    icon->setIcon(AiUI::IconId::kHeart);
    // 心形用主题的强调色调淡一档：与首页空状态同一套做法，深色主题下也不会
    // 变成一块突兀的灰。描边色必须在代码里设，XML 里只能写死 #rrggbb。
    icon->setPlaceholderColor(AiUI::blendColor(icon->theme().accent, icon->theme().body, 0.55f));
  }
  if (auto* view = findView<AiUI::TextView>("keepTitle")) {
    view->setText(manifest_.keepTitle.empty() ? kDefaultKeepTitle : manifest_.keepTitle);
  }
  if (auto* view = findView<AiUI::TextView>("keepMessage")) {
    view->setText(manifest_.keepMessage.empty() ? kDefaultKeepMessage : manifest_.keepMessage);
  }
  if (auto* button = findView<AiUI::Button>("btnKeepStay")) {
    button->setLabel(manifest_.keepStayText);
    // 「保留程序」是推荐项：默认按钮与主色都给它，卸载只是那条退路
    button->setOnClick([this] {
      // 退回维护页，让他重新选——也许本来就想点修复
      showStage(maintain_ ? Stage::kMaintain : Stage::kConfig);
    });
  }
  if (auto* button = findView<AiUI::Button>("btnKeepLeave")) {
    button->setLabel(manifest_.keepLeaveText);
    button->setOnClick([this] { runUninstall(); });
  }
}

void SetupActivity::showStage(Stage stage) {
  if (configPage_) configPage_->show(stage == Stage::kConfig);
  if (progressPage_) progressPage_->show(stage == Stage::kProgress);
  if (donePage_) donePage_->show(stage == Stage::kDone);
  if (maintainPage_) maintainPage_->show(stage == Stage::kMaintain);
  if (keepPage_) keepPage_->show(stage == Stage::kKeep);

  // 头部说明跟着页走。挽留页自己有标题与那段话，再叠一句「选一项继续」
  // 就自相矛盾了：那一页上已经没有可选项，只有「留」与「走」。
  if (auto* view = findView<AiUI::TextView>("description")) {
    const std::wstring text =
        stage == Stage::kKeep
            ? std::wstring()
            : (maintain_ ? manifest_.maintainDescription : manifest_.description);
    view->setText(text);
    view->show(!text.empty());
  }
}

void SetupActivity::setProgress(float fraction, const std::wstring& text) {
  // 进度条只许前进：换步骤、重算比例都不该让用户看到它往后退
  if (fraction > shownFraction_) shownFraction_ = fraction;
  if (bar_) bar_->setProgress(shownFraction_);

  if (progressText_) {
    const int percent = static_cast<int>(shownFraction_ * 100.0f + 0.5f);
    std::wstring line = std::to_wstring(percent) + L"%";
    if (!text.empty()) line += L"  ·  " + text;
    progressText_->setText(line);
  }
}

void SetupActivity::onProgress(float fraction, const wchar_t* stage, void* user) {
  auto* self = static_cast<SetupActivity*>(user);
  if (!self) return;

  // 只写快照，不投递窗口消息：刷新由 UI 线程上的定时器统一取走。
  // 每条进度都投递的话，复制几十个文件就会灌满消息队列，界面反而卡。
  std::lock_guard<std::mutex> lock(self->snapshotMutex_);
  self->snapshotFraction_ = fraction;
  if (stage) self->snapshotStage_ = stage;
  self->snapshotDirty_ = true;
}

void SetupActivity::applyProgress() {
  float fraction = 0.0f;
  std::wstring text;
  {
    std::lock_guard<std::mutex> lock(snapshotMutex_);
    if (!snapshotDirty_) return;
    snapshotDirty_ = false;
    fraction = snapshotFraction_;
    text = snapshotStage_;
  }
  setProgress(fraction, text);
}

void SetupActivity::startInstallWork(const InstallRequest& request) {
  installDir_ = request.targetDir;

  // 工作线程不能碰控件，只写快照；收尾与存活判断由 startTaskWork 统一处理
  startTaskWork([this, request] {
    InstallPlan plan;
    plan.request = request;
    plan.files = manifest_.files;
    plan.configModule = manifest_.configModule;
    plan.commands = manifest_.commands;
    plan.progress = &SetupActivity::onProgress;
    plan.progressUser = this;
    return AiInstaller::runInstall(plan);
  });
}

void SetupActivity::startRepairWork(const InstallRequest& request) {
  installDir_ = request.targetDir;

  startTaskWork([this, request] {
    RepairPlan plan;
    plan.request = request;
    plan.configModule = manifest_.configModule;
    plan.commands = manifest_.commands;
    // 卸载程序就在安装目录里，与它自己同级
    plan.uninstallerPath = request.targetDir + L"\\" + Package::uninstallFileName();
    plan.progress = &SetupActivity::onProgress;
    plan.progressUser = this;
    return AiInstaller::runRepair(plan);
  });
}

void SetupActivity::startUninstallWork(const InstallRequest& request) {
  installDir_ = request.targetDir;

  startTaskWork([this, request] {
    RemovePlan plan;
    plan.request = request;
    // 删哪些文件以清单为准：卸载副本自己末尾带着清单。
    // 只列真正装到磁盘的那些，品牌素材本来就不在用户目录里。
    for (const auto& file : manifest_.files) {
      if (file.install) plan.files.push_back(file.path);
    }
    plan.configModule = manifest_.configModule;
    plan.progress = &SetupActivity::onProgress;
    plan.progressUser = this;
    return AiInstaller::runRemove(plan);
  });
}

// 三种动作（装、修、卸）的公共外壳：清状态 → 切进度页 → 起线程。
// 抽出这一层只为止一处维护，删除/修复/安装的差别全在 task 里。
void SetupActivity::startTaskWork(std::function<std::wstring()> task) {
  // 上一轮（失败后重试）的线程可能已经跑完但还 joinable，直接赋值给
  // std::thread 会走 terminate。先回收再开新线程。
  if (worker_.joinable()) worker_.join();

  working_.store(true);
  {
    std::lock_guard<std::mutex> lock(snapshotMutex_);
    resultOk_ = false;
    resultError_.clear();
    snapshotDirty_ = false;
  }
  resultReady_.store(false);
  shownFraction_ = 0.0f;
  showStage(Stage::kProgress);
  setProgress(0.0f, L"正在准备...");

  // 自循环定时器：每 kRefreshMs 取一次快照，装完就停。
  // 用定时器而不是「每条进度都投递」的理由见 onProgress。
  //
  // 它必须挂在布局树上才收得到定时器（postDelayed 依赖 ViewRoot），
  // 但又不该占位：LinearLayout 会给每个可见子视图之间留一个 spacing，
  // 挂上去就等于凭空多出一条缝，切页时整页会往下挪。所以固定 0 尺寸
  // 再隐藏——隐藏的视图不参与 measure/arrange，定时器照常工作。
  if (!tick_) {
    if (auto* group = dynamic_cast<AiUI::ViewGroup*>(contentView())) {
      tick_ = new TickView([this] { tickOnce(); });
      tick_->show(false);
      group->addView(tick_, AiUI::LayoutParams::fixed(0, 0));
    }
  }
  if (tick_) tick_->schedule(kRefreshMs);

  auto alive = alive_;
  worker_ = std::thread([this, task = std::move(task), alive] {
    const std::wstring error = task();
    {
      std::lock_guard<std::mutex> lock(snapshotMutex_);
      resultReady_ = true;
      resultOk_ = error.empty();
      resultError_ = error;
    }
    AiUI::platform()->postToUiThread([this, alive] {
      if (!alive->load()) return;
      onWorkFinished();
    });
  });
}

void SetupActivity::tickOnce() {
  if (!working_.load() && resultReady_.load()) {
    // 已经收尾，定时器停掉
    return;
  }
  applyProgress();
  if (tick_ && isOpen()) tick_->schedule(kRefreshMs);
}

void SetupActivity::onWorkFinished() {
  working_.store(false);
  if (tick_) tick_->cancel();  // 停掉定时器

  std::wstring error;
  bool ok = false;
  {
    std::lock_guard<std::mutex> lock(snapshotMutex_);
    ok = resultOk_;
    error = resultError_;
  }

  // 卸载与修复都是旁路动作：完事就把窗口关掉，不留完成页。
  // 卸载尤其不能停：卸载项与文件都已经没了，界面上再挂着一个「完成」按钮
  // 会让人以为程序还在。
  if (job_ == Job::kUninstall) {
    if (!error.empty()) {
      showMessage(error, true);
    }
    close();
    return;
  }
  if (job_ == Job::kRepair) {
    if (!error.empty()) {
      // 修复失败要回到维护页，让人还能选卸载或重试
      showStage(Stage::kMaintain);
      shownFraction_ = 0.0f;
      applyProgress();
      showMessage(error, true);
      return;
    }
    showStage(Stage::kMaintain);
    // 措辞必须中性：安装器不知道这个应用有哪些系统集成（菜单？关联？
    // 计划任务？），写死「右键菜单与文件关联」在别的应用上就是假话。
    showMessage(L"修复完成：该程序在系统里的注册信息已经重新写入。\n\n"
                L"如果它还是不对劲，卸载后重新安装一次。",
                false);
    return;
  }

  if (!ok) {
    // 静默安装：没人能看见这个框，弹出来就是挂住。用退出码报失败即可。
    if (silent_) {
      exitCode_ = 1;
      close();
      return;
    }
    // 失败不留在进度页：那看着像还在装。回到出发的那一页并说明原因。
    showStage(failedStage_);
    // 进度条归零：下次重试要从 0 开始，留着半截会让人以为接着上次跑
    shownFraction_ = 0.0f;
    applyProgress();
    showMessage(error, true);
    return;
  }
  // 成功：进度条补满再切完成页
  setProgress(1.0f, L"安装完成");

  // 静默安装没人会来点「完成」，停在完成页等于让调用方永远等下去。
  // 也不执行 afterInstall：无人值守部署拉起 GUI 应用没有意义。
  if (silent_) {
    close();
    return;
  }
  showStage(Stage::kDone);
}

void SetupActivity::finish() {
  // 「完成」才是真正的收尾：要不要启动程序在这里决定，而不是装完就弹出来
  if (runAfterBox_ && runAfterBox_->isChecked() && !manifest_.afterInstall.empty()) {
    AiInstaller::runAfterInstall(installDir_, manifest_.afterInstall);
  }
  close();
}

void SetupActivity::showMessage(const std::wstring& text, bool error) {
  AiUI::MessageBoxParams params;
  // 标题跟着当前任务走：维护通道里弹出「安装爱压」会让人以为点错了程序。
  params.title = maintain_ && !manifest_.maintainTitle.empty()
                     ? manifest_.maintainTitle
                     : (manifest_.windowTitle.empty() ? manifest_.displayName
                                                      : manifest_.windowTitle);
  params.message = text;
  params.icon = error ? AiUI::MessageBoxIcon::kError : AiUI::MessageBoxIcon::kInfo;
  AiUI::platform()->showMessageBox(window() ? window()->handle() : nullptr, params);
}

Scope SetupActivity::selectedScope() const {
  const int index = scopeGroup_ ? scopeGroup_->checkedIndex() : 1;
  return index == 1 ? Scope::kAllUsers : Scope::kCurrentUser;
}

std::wstring SetupActivity::selectedDir() const {
  return dirBox_ ? dirBox_->text() : std::wstring();
}

void SetupActivity::applyScope(Scope scope, bool forceDir) {
  // 切范围时目录跟着换成该范围的默认值，除非用户已经手动改过
  if (forceDir && dirBox_) {
    const std::wstring dir = scope == Scope::kAllUsers ? defaultInstallDir(app_)
                                                       : perUserInstallDir(app_);
    if (!dir.empty()) dirBox_->setText(dir);
  }

  // 所有用户且未提权时给一句提示，别让用户在毫无预告的情况下撞上 UAC
  if (hint_) {
    const bool needElevate = manifest_.showScope && needsElevation(scope);
    hint_->setText(needElevate ? L"「所有用户」需要管理员权限，安装时系统会提示提权。" : L"");
    hint_->show(needElevate);
  }
}

void SetupActivity::browse() {
  const std::wstring picked = AiUI::platform()->pickFolder(
      window()->handle(), L"选择安装目录", selectedDir());
  if (!picked.empty() && dirBox_) dirBox_->setText(picked);
}

void SetupActivity::runInstall() {
  const Scope scope = selectedScope();
  const std::wstring dir = selectedDir();
  if (dir.empty()) {
    showMessage(L"请填写安装目录。", true);
    return;
  }

  InstallRequest request;
  request.app = app_;
  request.targetDir = dir;
  request.scope = scope;

  // 所有用户必须提权：Program Files 与 HKLM 都写不了。
  // 提权后的新进程带 --elevated-retry 自动继续，用户只需在 UAC 点一次「是」。
  if (needsElevation(scope)) {
    if (relaunchElevated(request)) {
      close();
      return;
    }
    showMessage(L"需要管理员权限才能安装到「所有用户」。\n\n请右键安装程序，选择「以管理员身份运行」。",
                true);
    return;
  }

  // 装到进度页并在工作线程上跑：同步执行会把 UI 线程占满，进度条画不出来
  job_ = Job::kInstall;
  failedStage_ = Stage::kConfig;
  startInstallWork(request);
}

void SetupActivity::continueFromMaintain() {
  const int index = maintainGroup_ ? maintainGroup_->checkedIndex() : 0;
  if (index == 1) {
    // 选卸载先劝一次：双击卸载程序的人常常只是觉得程序不对劲
    showStage(Stage::kKeep);
    return;
  }
  runRepair();
}

void SetupActivity::runRepair() {
  InstallRequest request;
  request.app = app_;
  request.targetDir = maintainDir_;
  // 提权重启后靠它还原动作。漏掉这行，提权进程会把修复当安装跑，
  // 用载荷为空的卸载副本去「装」文件。
  request.mode = RequestMode::kRepair;
  // 范围以卸载项登记的根键为准：修复要写回原处，不能靠「当前是否提权」猜。
  //
  // 兜底用「当前用户」而不是「所有用户」：卸载项被清理工具删掉时没有人知道
  // 原范围，而未提权进程写 HKLM 必然失败——那样修复会直接报错，用户看到的
  // 是「修不好」。写到 HKCU 至少条目对所有账户可见、也能正常卸载。
  request.scope = readInstalledScope(app_.displayName, maintainDir_, Scope::kCurrentUser);

  // 修复只动注册表与命令，不碰文件，所以不需要提权判断就走提权：
  // 写在 HKLM 的东西需要管理员。范围是 HKCU 时当前用户就够。
  if (needsElevation(request.scope)) {
    if (relaunchElevated(request)) {
      close();
      return;
    }
    showMessage(L"修复「所有用户」的安装需要管理员权限。\n\n"
                L"请右键卸载程序，选择「以管理员身份运行」。",
                true);
    return;
  }

  job_ = Job::kRepair;
  failedStage_ = Stage::kMaintain;
  startRepairWork(request);
}

void SetupActivity::runUninstall() {
  InstallRequest request;
  request.app = app_;
  // 静默卸载用入口送进来的目录；界面上的卸载用维护通道的目录。
  request.targetDir = autoUninstall_ ? uninstallDir_ : maintainDir_;
  // 范围以卸载项登记在哪个根键为准，不能靠「当前是否提权」猜：
  // 卸载器是 asInvoker，提权与否取决于用户怎么启动它。
  //
  // 兜底给「仅当前用户」：兜底只在两条卸载项都查不到时才用得上（目录早被
  // 手工删了）。此时按全机范围去写 HKLM 只会静默失败，而 HKCU 总写得进去。
  request.scope =
      readInstalledScope(app_.displayName, request.targetDir, Scope::kCurrentUser);
  // 同上：提权通道只认 --mode=uninstall 才知道要接着卸载，缺了它就会
  // 走安装分支——而卸载副本没有载荷，那等于拿空包去覆盖程序文件。
  request.mode = RequestMode::kUninstall;

  // 静默卸载（无人值守）没有界面可等：直接同步删完退出，不切进度页。
  // 界面通道要走进度页，删几十个文件同样会占满 UI 线程。
  if (autoUninstall_) {
    RemovePlan plan;
    plan.request = request;
    for (const auto& file : manifest_.files) {
      if (file.install) plan.files.push_back(file.path);
    }
    plan.configModule = manifest_.configModule;
    const std::wstring error = runRemove(plan);
    close();
    if (!error.empty()) showMessage(error, true);
    return;
  }

  if (needsElevation(request.scope)) {
    if (relaunchElevated(request)) {
      close();
      return;
    }
    showMessage(L"卸载「所有用户」的安装需要管理员权限。\n\n"
                L"请右键卸载程序，选择「以管理员身份运行」。",
                true);
    return;
  }

  job_ = Job::kUninstall;
  failedStage_ = Stage::kKeep;
  startUninstallWork(request);
}

bool SetupActivity::onCloseRequest() {
  // 安装进行中不许关窗：工作线程还在读这份对象，关掉会崩。
  // 提示用户等它跑完，而不是假装拦住。
  if (working_.load()) {
    showMessage(L"正在安装，请稍候。", false);
    return false;
  }
  return true;
}

void SetupActivity::onDestroy() {
  // 窗口销毁前必须回收工作线程：它还会调进度回调
  alive_->store(false);
  if (worker_.joinable()) worker_.join();
  if (tick_) {
    tick_->cancel();
    tick_ = nullptr;
  }
}

}  // namespace ui
}  // namespace AiInstaller
