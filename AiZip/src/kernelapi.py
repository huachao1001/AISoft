"""压缩内核的 Python 封装（`archive7z` 系统库）。

界面层不该直接写 `archive7z.begin_compress(...)` 之后还要自己驱动 `step`
循环——那串「建会话 → 设参数 → 一轮一轮推进 → 收尾」的时序与「解压这个包」
没有关系。放错顺序的症状是进度条不动、或取消之后产物还留在磁盘上，而脚本
里完全看不出来。

所以会话形状只在这里出现一次，上面是普通的方法调用。

── 为什么全部用返回值表示失败，不抛异常 ──

本语言只认内建的异常类型，脚本自定义的异常类接不住（`except MyError`
编译不过）。而这里的失败在界面里都只是「一句状态栏文字」，用返回值表达
更直接，也让调用点不必写 try。

── 为什么用类而不是一组模块级函数 ──

已打开的包必须在关闭时释放，压缩会话必须在结束时收尾。用类就能把「打开」
与「关闭」配成一对，界面层的 finally 只需管一个对象。

── 与 `AiZipKernel.dll` 时代的差别 ──

这个文件以前是 `os.dll.call` 的签名表：每个导出函数一串 `"iip"` 这样的
调用约定，出参靠 `os.dll` 的 box 来回搬。现在内核静态链进产物，`archive7z`
的句柄本身就是带方法的对象，所以那整层搬运消失了。**对外形状一个字没改**，
界面层与测试都不用跟着改。
"""

import archive7z


class Archive:
    """一个已打开的压缩包。用完必须 close()。

    内核持有文件句柄，不关的话同一个包既删不掉也打不开第二次（Windows 的
    共享模式不允许）。
    """

    def __init__(self, handle):
        self._handle = handle
        self._closed = False

    # ── 元信息 ──

    def format_name(self):
        """真正打开它的 handler 的格式名（"ZIP" / "7Z" / ...）；取不到返回空串。"""
        if self._closed:
            return ""
        return self._handle.format_name

    def single_top_dir(self):
        """包内全在同一个顶层目录下时返回该目录名，否则返回空串。"""
        if self._closed:
            return ""
        return self._handle.single_top_dir

    def count(self):
        if self._closed:
            return 0
        return self._handle.count()

    # ── 条目字段 ──

    def entry_path(self, index):
        if self._closed:
            return ""
        return self._handle.entry(index)["path"]

    def entry_is_dir(self, index):
        if self._closed:
            return False
        return self._handle.entry(index)["is_dir"]

    def entry_size(self, index):
        if self._closed:
            return 0
        return self._handle.entry(index)["size"]

    def entry_pack_size(self, index):
        if self._closed:
            return 0
        return self._handle.entry(index)["pack_size"]

    def entry_encrypted(self, index):
        if self._closed:
            return False
        return self._handle.entry(index)["encrypted"]

    def entry_mtime(self, index):
        """Unix 纪元毫秒；0 表示未知。"""
        if self._closed:
            return 0
        return self._handle.entry(index)["mtime"]

    def entry_crc(self, index):
        """返回 (crc, has_crc)。"""
        if self._closed:
            return (0, False)
        item = self._handle.entry(index)
        return (item["crc"], item["has_crc"])

    def entry_method(self, index):
        if self._closed:
            return ""
        return self._handle.entry(index)["method"]

    def entries(self):
        """一次读出全部条目。界面每次刷新时调一次。

        ── 路径分隔符统一成 `/` ──

        `archive7z` 在入口处已经把 `\\` 换成 `/`（那是包内路径，不是磁盘
        路径：界面按它切层级、面包屑按它拼显示，全都只认 `/`）。这里不再
        替换一次——两层各做一遍时，漏掉的那一层就是「某个目录点不进去」。
        """
        if self._closed:
            return []
        out = []
        for item in self._handle.entries():
            entry = {}
            entry["path"] = item["path"]
            entry["is_dir"] = item["is_dir"]
            entry["size"] = item["size"]
            entry["pack_size"] = item["pack_size"]
            entry["encrypted"] = item["encrypted"]
            entry["mtime"] = item["mtime"]
            entry["crc"] = item["crc"]
            entry["has_crc"] = item["has_crc"]
            entry["method"] = item["method"]
            out.append(entry)
        return out

    # ── 解压 ──

    def extract(self, target_dir, indices, password, on_progress):
        """把条目解到 target_dir。

        indices 传 None 表示全部，on_progress 传 None 表示不报进度。返回
        (status, error)，status 是 'ok' / 'canceled' / 'wrong_password' / 'error'。

        ── 为什么没有默认参数 ──

        编译器对字符串字面量默认值有 bug（见 Kernel.__init__ 的说明），
        所以「全部条目」由调用方传 None，不在签名里给默认值。

        ── 为什么这里自己驱动循环 ──

        `archive7z` 的 step 是「做一小段就返回」，循环既是驱动也是刷新点：
        每轮读一次 done/total 写进进度框，再让窗口重画。一轮到底的写法在
        单线程 ui 里进度条不会动，取消也点不动。
        """
        if self._closed:
            return ("error", "压缩包已关闭")
        session = self._handle.extract(target_dir, indices, password)
        if session == None:
            return ("error", archive7z.error() or "无法开始解压")

        last = None
        while True:
            last = session.step()
            if on_progress is not None:
                on_progress(last["done"], last["total"], last["current"])
            if last["status"] != "running":
                break

        status = "ok"
        if last["status"] == "canceled":
            status = "canceled"
        elif last["status"] == "error":
            # 「要密码」与「其它失败」在内核里是两种状况，但对界面是两句话：
            # 一个要弹输入框，一个只写状态栏。所以失败之后仍要问一句
            # wrong_password——只按 step 的返回值分，用户看到的是「解压失败」
            # 而不是「这个包需要密码」。
            if session.wrong_password:
                status = "wrong_password"
            else:
                status = "error"
        error = "" if status == "ok" else (archive7z.error() or "")
        session.end()
        return (status, error)

    def close(self):
        if not self._closed:
            self._closed = True
            self._handle.close()
            self._handle = None


class CompressSession:
    """一次压缩。begin → 设参数 → run 到结束。"""

    def __init__(self, session):
        self._session = session
        self._ended = False

    def set_level(self, level):
        if self._ended:
            return
        self._session.set_level(level)

    def set_solid(self, solid):
        if self._ended:
            return
        self._session.set_solid(solid)

    def set_format(self, name):
        if self._ended:
            return
        self._session.set_format(name)

    def set_volume(self, byte_count):
        if self._ended:
            return
        self._session.set_volume(byte_count)

    def run(self, on_progress):
        """推进到结束，返回 (status, error)，status 是 'ok' / 'canceled' / 'error'。

        on_progress 传 None 表示不报进度。
        """
        if self._ended:
            return ("error", "压缩会话已结束")
        last = None
        while True:
            last = self._session.step()
            if on_progress is not None:
                on_progress(last["done"], last["total"], last["current"])
            if last["status"] != "running":
                break
        status = "ok"
        if last["status"] == "canceled":
            status = "canceled"
        elif last["status"] == "error":
            status = "error"
        error = "" if status == "ok" else (archive7z.error() or "")
        return (status, error)

    def cancel(self):
        if self._ended:
            return
        self._session.cancel()

    def end(self):
        if not self._ended:
            self._ended = True
            self._session.end()


class Kernel:
    """压缩内核的入口。整进程一份。

    ── 为什么还叫 Kernel、还留着 loaded / last_error ──

    内核现在是静态链接的一部分，`import archive7z` 成功就意味着它可用——
    「加载失败」这一种失败模式已经消失了。但界面层的启动检查与测试都按这个
    形状写（`if not app.kernel.loaded: ...`），保留它比改一圈调用点划算，
    而且它仍然回答一个有意义的问题：**这次构建里到底有没有那份内核**。
    """

    def __init__(self, path_hint):
        # ── 为什么默认值要调用方显式传 ──
        # 编译器对**字符串字面量默认值**有 bug（实测报 "default value slot
        # is corrupt"）。空串也行，但必须在函数体里判——所以签名里不给
        # 默认值，由调用方传 ""。
        #
        # `path_hint` 是 DLL 时代留下的：当年要告诉 `os.dll.load` 去哪找
        # `AiZipKernel.dll`。现在没有这个文件，参数留着是为了不改调用点。
        self.loaded = True
        self._last_error = ""

    # ── 基础查询 ──

    def last_error(self):
        return self._last_error

    def error(self):
        return archive7z.error()

    def version(self):
        return archive7z.version()

    def is_archive_path(self, path):
        return archive7z.is_archive_path(path)

    def needs_password(self):
        return archive7z.needs_password()

    # ── 打开 ──

    def open(self, path, password):
        """打开一个包。失败返回 None，原因见 error()。"""
        handle = archive7z.open(path, password)
        if handle == None:
            return None
        return Archive(handle)

    # ── 压缩 ──

    def compress_begin(self, sources, archive_path, password):
        """开始压缩。失败返回 None，原因见 error()。"""
        session = archive7z.begin_compress(sources, archive_path, password)
        if session == None:
            return None
        return CompressSession(session)

    def close(self):
        """整进程一份的内核没有要释放的东西。

        留着这个方法是给 `shutdown()` 用的——那里按「谁申请谁释放」的顺序
        先关包再关内核，删掉它会逼调用点记住「只有一半需要清理」。
        """
        self.loaded = False
