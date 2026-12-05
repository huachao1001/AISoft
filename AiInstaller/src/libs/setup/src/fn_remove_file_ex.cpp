// `setup.remove_file_ex(path, restart_explorer)` —— 强制删除一个文件。
//
// 返回 `[error, restarted, shell_restored]`：
//
//   error          空串或可读原因
//   restarted      这次**结束过** explorer（任务栏会闪一下，界面要能据此说明）
//   shell_restored 调用结束时桌面是完好的。结束 explorer 却没能拉回来时是
//                  false——界面必须提示用户，否则他面对的是一片没有任务栏的
//                  空白桌面，而安装器还在说「卸载完成」。
//
// ── 为什么返回一个三元组而不是只回 bool ──
//
// 「删掉了」「怎么删掉的」「桌面还在不在」是三件事：
//
// * 「正常删掉」与「重启了资源管理器才删掉」要分开——后者该在结果页说一句，
//   否则用户会觉得桌面莫名其妙闪了一下。而 `os.remove` 只回 True/False。
// * 「重启过」不等于「桌面回来了」：路径拼错或启动被拒时 explorer 被结束了、
//   新的却没起来。只看前两项会把白桌面当成成功。
#include "aipy/pylib.h"
#include "aipy/setup/setup.h"

#include "script_util.h"

namespace {

aipy::Value removeFileExImpl(const aipy::Value* args, int count) {
  const std::string path = aipy::setup::script::argText(args, count, 0);
  // 默认允许重启资源管理器：卸载一个挂了 shell 扩展的程序本来就要把那个
  // 扩展从外壳里摘掉，这是预期内的动作，不是副作用。
  const bool restart = count >= 2 ? args[1].toBool() : true;
  bool restarted = false;
  bool shellRestored = true;
  const std::string error = aipy::setup::removeFileForcing(
      path, restart, &restarted, &shellRestored);
  if (!error.empty()) aipy::diagnose(error);
  aipy::Value::List result;
  result.push_back(aipy::Value(error));
  result.push_back(aipy::Value(restarted));
  result.push_back(aipy::Value(shellRestored));
  return aipy::Value::list(std::move(result));
}

}  // namespace

AIPY_PYLIB_FUNCTION(setup, remove_file_ex, removeFileExImpl);
