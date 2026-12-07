"""压缩与解压：参数框之后的执行链，含右键菜单的一键动作。

── 为什么单独一个模块 ──
压缩与解压都是「长时间任务 + 进度框 + 可取消」，共用同一条泵消息的循环。
一键动作（`-compress-zip` / `-extract-here`）只是没有参数框的同一条链，
放在一起才看得出它们复用了什么。
"""

import ui
import os
import os.path

import src.ui.shared as shared
from src.system.startup import unique_path

class CompressMixin:
    """见模块说明。方法由 `AiZipApp` 多继承组合。"""

    def on_compress(self, event):
        """工具栏「压缩」：选源 → 参数框 → 进度框 → 完成。

        ── 源从哪来 ──
        优先用启动时带来的路径（拖到图标上、资源管理器右键「用 AiZip 压缩」
        都是这条）。命令行没有时退回「当前打开的包所在目录」——那是用户
        此刻正在看的东西，比一句「请拖文件进来」更有用。
        """
        sources = self.usable_sources(self.pending_paths)
        if len(sources) == 0:
            self.set_status("请把要压缩的文件或目录拖到程序图标上，再点「压缩」")
            return
        self.begin_compress(sources)

    def usable_sources(self, candidates):
        """过滤出不存在的路径。右键菜单传来的路径可能已经被用户删了。"""
        sources = []
        for item in candidates:
            if os.path.isdir(item) or os.path.isfile(item):
                sources.append(item)
        return sources

    def begin_compress(self, sources):
        self.ensure_dialogs()
        base_dir = os.path.dirname(sources[0])
        self.compress_dialog.open(sources, base_dir, self.start_compress)

    def start_compress(self, spec):
        target = spec["target"]
        session = self.kernel.compress_begin(spec["sources"], target, spec["password"])
        if session is None:
            self.set_status("无法开始压缩：" + self.kernel.error())
            return
        session.set_level(spec["level"])
        if spec["volume"] > 0:
            session.set_volume(spec["volume"])
        session.set_format(spec["format"])

        progress = self.progress_dialog
        progress.open("正在压缩", session.cancel)
        self.pump_compress(session, target)

    def pump_compress(self, session, target):
        """把压缩推进到结束，中途每轮刷新一次进度框。

        ── 为什么用 step 轮转而不是让内核回调 ──
        内核的 step 是同步的「做一小段再返回」。这个循环因此既是驱动也是
        刷新点：每一轮读一次 done/total，把它写进对话框，再让窗口重画。
        回调式接口在单线程 ui 里反而要多一层跨线程投递。

        ── 为什么失败要弹框而不是只写状态栏 ──
        「压缩到 xxx.zip」是一键动作，做完不留主界面。状态栏在那个情况下
        根本没有人看见——用户看到的只有「点了没反应」。所以失败必须是一个
        需要关掉的框。

        ── 取消不是失败 ──
        用户按了右上角 × / 「取消」，意图就是「别压了」。那时弹一个
        「压缩失败」既是错的消息，也让他以为出了故障。取消要说的只有
        「已取消压缩」，并明确告诉他未完成的产物已经清掉——否则他看到
        目标目录里没有文件，会怀疑是「取消没生效」还是「程序坏了」。

        一键压缩做完不留主界面，所以这条提示必须是需要关掉的框；只在状态栏
        写一句的话那个场景里根本没人看见。未完成的产物由内核在取消时删掉
        （见 `CompressSession::Run` 末尾那一段），即使取消发生在编码器刚好
        干完的那一刻也一样。
        """
        progress = self.progress_dialog
        status, error = session.run(self.on_compress_progress)
        session.end()
        progress.close()
        if status == "ok":
            self.set_status("已压缩到 " + target)
            self.open_path(target)
        elif status == "canceled":
            self.set_status("已取消压缩")
            self.ensure_dialogs()
            self.message_dialog.open("已取消压缩\n未完成的文件已自动删除。")
        else:
            self.set_status("压缩失败：" + error)
            self.ensure_dialogs()
            self.message_dialog.open("压缩失败：\n" + error)

    def on_compress_progress(self, done, total, current):
        self.progress_dialog.update(done, total, current)

    def on_extract_progress(self, done, total, current):
        self.progress_dialog.update(done, total, current)

    def on_extract(self, event):
        if self.archive is None:
            self.set_status("请先打开一个压缩包")
            return
        if shared.dialog_open(self):
            return
        self.ensure_dialogs()
        default_dir = os.path.dirname(self.archive_path)
        self.extract_dialog.open(default_dir, self.start_extract)

    def start_extract(self, target_dir):
        if not os.path.isdir(target_dir):
            os.makedirs(target_dir)
        progress = self.progress_dialog
        progress.open("正在解压", self.on_extract_cancel)
        status, error = self.archive.extract(target_dir, None, "",
                                            self.on_extract_progress)
        progress.close()
        if status == "ok":
            self.set_status("已解压到 " + target_dir)
        elif status == "canceled":
            self.set_status("已取消")
        elif status == "wrong_password":
            self.pending_extract_dir = target_dir
            self.ask_extract_password(target_dir)
        else:
            self.set_status("解压失败：" + error)

    def on_extract_cancel(self):
        # 已经在 extract 里等结果，取消只能标记——真正的取消由会话自己查。
        self.set_status("正在取消…")

    # ── 右键菜单的一键动作 ──

    def quick_zip(self, sources):
        """`-compress-zip`：直接压成 zip，不弹参数框。

        ── 为什么一键默认 ZIP 而不是 7z ──
        「压缩到 xxx.zip」这个菜单项本来就是给「发给人」用的，而 ZIP 是
        各地都打得开的格式。要 7z 就走「添加到压缩文件...」，那里可以选。
        """
        import src.core.launch as launch
        base_dir = launch.parent_dir(sources[0].replace("\\", "/"))
        if base_dir == "":
            base_dir = "."
        name = launch.compress_target_name(sources)
        target = os.path.join(base_dir, name + ".zip")
        target = unique_path(target)

        session = self.kernel.compress_begin(sources, target, "")
        if session is None:
            reason = self.kernel.error()
            self.set_status("无法开始压缩：" + reason)
            # 一键动作没有主界面可以看状态栏，只能弹框。
            self.ensure_dialogs()
            self.message_dialog.open("无法开始压缩：\n" + reason)
            return
        session.set_level(5)
        session.set_format("zip")
        self.ensure_dialogs()
        self.progress_dialog.open("正在压缩", session.cancel)
        self.pump_compress(session, target)

    def extract_here(self, archive_path):
        """`-extract-here`：解到包所在目录，不建子目录。"""
        import src.core.launch as launch
        target = launch.parent_dir(archive_path.replace("\\", "/"))
        if target == "":
            target = "."
        self.extract_into(archive_path, target)

    def extract_to_folder(self, archive_path):
        """`-extract-to-folder`：解到包旁边的同名子目录。"""
        import src.core.launch as launch
        parent = launch.parent_dir(archive_path.replace("\\", "/"))
        if parent == "":
            parent = "."
        folder = launch.extract_folder_name(archive_path)
        target = os.path.join(parent, folder)
        self.extract_into(archive_path, target)

    def extract_into(self, archive_path, target_dir):
        """打开包并解到 target_dir，带进度框。

        ── 为什么不复用 start_extract ──
        那个是从「已经打开的包」出发的（`self.archive` 一定在）。右键一键
        动作是先有路径、再开包，两者的前置状态不同。
        """
        if not self.open_path(archive_path):
            # `open_path` 已经把具体原因写进状态栏了（「打开失败：…」或
            # 「这不是压缩文件」）。一键动作没有主界面可看，所以把那一句
            # 原样放进框里，而不是只给一句笼统的「无法打开」。
            reason = self.status_text.text
            self.ensure_dialogs()
            self.message_dialog.open(reason + "\n" + archive_path)
            return
        if not os.path.isdir(target_dir):
            os.makedirs(target_dir)
        self.ensure_dialogs()
        progress = self.progress_dialog
        progress.open("正在解压", self.on_extract_cancel)
        status, error = self.archive.extract(target_dir, None, "",
                                            self.on_extract_progress)
        progress.close()
        if status == "ok":
            self.set_status("已解压到 " + target_dir)
        elif status == "canceled":
            self.set_status("已取消")
        elif status == "wrong_password":
            self.pending_extract_dir = target_dir
            self.ask_extract_password(target_dir)
        else:
            self.set_status("解压失败：" + error)
            # 一键解压同样没有主界面；失败必须能被看见。
            self.ensure_dialogs()
            self.message_dialog.open("解压失败：\n" + error)

    def ask_extract_password(self, target_dir):
        self.ensure_dialogs()
        self.pending_extract_dir = target_dir
        self.input_dialog.open("这个包需要密码", "", True,
                               self.on_extract_password_given)

    def on_extract_password_given(self, password):
        target_dir = self.pending_extract_dir
        if password == "":
            self.set_status("已取消（没有输入密码）")
            return
        progress = self.progress_dialog
        progress.open("正在解压", self.on_extract_cancel)
        status, error = self.archive.extract(target_dir, None, password,
                                            self.on_extract_progress)
        progress.close()
        if status == "ok":
            self.set_status("已解压到 " + target_dir)
        elif status == "wrong_password":
            self.set_status("密码错误，请重试")
        else:
            self.set_status("解压失败：" + error)

    # ── 其它 ──
