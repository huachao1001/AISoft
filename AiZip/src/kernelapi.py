"""AiZipKernel.dll 的 Python 封装。

界面层不该直接写 `os.dll.call(fn, "wwpi", "i", [...])`——那串签名字符串
是「C 的调用约定」，与「解压这个包」没有关系。放错一位参数顺序的症状是
进程崩掉或者给出错误的条目数，而脚本里完全看不出来。

所以所有签名只在这里出现一次，上面是普通的方法调用。

── 为什么全部用返回值表示失败，不抛异常 ──

本语言只认内建的异常类型，脚本自定义的异常类接不住（`except MyError`
编译不过）。而这里的失败在界面里都只是「一句状态栏文字」，用返回值表达
更直接，也让调用点不必写 try。

── 为什么用类而不是一组模块级函数 ──

DLL 句柄与已打开的包都必须在关闭时释放。用类就能把「打开」与「关闭」配成
一对，界面层的 finally 只需管一个对象。
"""

import os.dll


class Archive:
    """一个已打开的压缩包。用完必须 close()。

    内核持有文件句柄，不关的话同一个包既删不掉也打不开第二次（Windows 的
    共享模式不允许）。
    """

    def __init__(self, kernel, handle):
        self._kernel = kernel
        self._handle = handle
        self._closed = False

    # ── 元信息 ──

    def format_name(self):
        """真正打开它的 handler 的格式名（"ZIP" / "7Z" / ...）；取不到返回空串。"""
        name = self._kernel.call_text(self._kernel.fn['format_name'], "ip",
                                      [self._handle, self._kernel.box])
        return name or ""

    def single_top_dir(self):
        """包内全在同一个顶层目录下时返回该目录名，否则返回空串。"""
        name = self._kernel.call_text(self._kernel.fn['single_top_dir'], "ip",
                                      [self._handle, self._kernel.box])
        return name or ""

    def count(self):
        return self._kernel.call_int(self._kernel.fn['entry_count'], "i",
                                     [self._handle])

    # ── 条目字段 ──

    def entry_path(self, index):
        return self._kernel.call_text(self._kernel.fn['entry_path'], "iip",
                                      [self._handle, index, self._kernel.box]) or ""

    def entry_is_dir(self, index):
        return self._kernel.call_int(self._kernel.fn['entry_is_dir'], "ii",
                                     [self._handle, index]) != 0

    def entry_size(self, index):
        return self._kernel.call_out_u64(self._kernel.fn['entry_size'], "iip",
                                         [self._handle, index, self._kernel.box])

    def entry_pack_size(self, index):
        return self._kernel.call_out_u64(self._kernel.fn['entry_pack_size'], "iip",
                                         [self._handle, index, self._kernel.box])

    def entry_encrypted(self, index):
        return self._kernel.call_int(self._kernel.fn['entry_encrypted'], "ii",
                                     [self._handle, index]) != 0

    def entry_mtime(self, index):
        """Unix 纪元毫秒；0 表示未知。"""
        return self._kernel.call_out_u64(self._kernel.fn['entry_mtime'], "iip",
                                         [self._handle, index, self._kernel.box])

    def entry_crc(self, index):
        """返回 (crc, has_crc)。"""
        has = self._kernel.call_int(self._kernel.fn['entry_has_crc'], "ii",
                                    [self._handle, index]) != 0
        if not has:
            return (0, False)
        value = self._kernel.call_out_u64(self._kernel.fn['entry_crc'], "iip",
                                          [self._handle, index, self._kernel.box])
        return (value & 0xFFFFFFFF, True)

    def entry_method(self, index):
        return self._kernel.call_text(self._kernel.fn['entry_method'], "iip",
                                      [self._handle, index, self._kernel.box]) or ""

    def entries(self):
        """一次读出全部条目。界面每次刷新时调一次。

        ── 路径分隔符统一成 `/` ──
        7-Zip 给出的路径跟着宿主平台走（Windows 上是 `src\\docs\\a.txt`）。
        但这是**包内路径**，不是磁盘路径：界面按它切分层级、面包屑按它拼
        显示，全都只认 `/`。在入口处统一一次，比让每个使用方各写一遍
        `replace("\\\\", "/")` 可靠——漏一处的症状是「某个目录点不进去」。
        """
        out = []
        total = self.count()
        for i in range(total):
            crc, has_crc = self.entry_crc(i)
            entry = {}
            entry["path"] = self.entry_path(i).replace("\\", "/")
            entry["is_dir"] = self.entry_is_dir(i)
            entry["size"] = self.entry_size(i)
            entry["pack_size"] = self.entry_pack_size(i)
            entry["encrypted"] = self.entry_encrypted(i)
            entry["mtime"] = self.entry_mtime(i)
            entry["crc"] = crc
            entry["has_crc"] = has_crc
            entry["method"] = self.entry_method(i)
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
        """
        kernel = self._kernel
        selection = indices if indices is not None else []
        box = kernel.new_box()
        if box == 0:
            return ("error", "无法分配出参槽")
        try:
            started = kernel.call_int(kernel.fn['extract_begin'], "iwIiwp",
                                      [self._handle, target_dir, selection,
                                       len(selection), password, box])
            if started != 1:
                return ("error", kernel.error() or "无法开始解压")

            session = kernel.box_int(box)
            status = kernel.pump(kernel.fn['extract_step'], session,
                                 kernel.fn['extract_cancel'],
                                 kernel.fn['extract_wrong_password'], on_progress)
            error = "" if status == "ok" else kernel.error()
            kernel.call_void(kernel.fn['extract_end'], "i", [session])
            return (status, error)
        finally:
            kernel.free_box(box)

    def close(self):
        if not self._closed:
            self._closed = True
            self._kernel.call_void(self._kernel.fn['close'], "i", [self._handle])
            self._handle = 0


class CompressSession:
    """一次压缩。begin → 设参数 → run 到结束。"""

    def __init__(self, kernel, session):
        self._kernel = kernel
        self._session = session
        self._ended = False

    def set_level(self, level):
        self._kernel.call_void(self._kernel.fn['compress_set_level'], "ii",
                               [self._session, level])

    def set_solid(self, solid):
        self._kernel.call_void(self._kernel.fn['compress_set_solid'], "ii",
                               [self._session, 1 if solid else 0])

    def set_format(self, name):
        self._kernel.call_void(self._kernel.fn['compress_set_format'], "iw",
                               [self._session, name])

    def set_volume(self, byte_count):
        self._kernel.call_void(self._kernel.fn['compress_set_volume'], "iq",
                               [self._session, byte_count])

    def run(self, on_progress):
        """推进到结束，返回 (status, error)，status 是 'ok' / 'canceled' / 'error'。

        on_progress 传 None 表示不报进度。
        """
        kernel = self._kernel
        status = kernel.pump(kernel.fn['compress_step'], self._session,
                             kernel.fn['compress_cancel'], None, on_progress)
        error = "" if status == "ok" else kernel.error()
        return (status, error)

    def cancel(self):
        self._kernel.call_void(self._kernel.fn['compress_cancel'], "i",
                               [self._session])

    def end(self):
        if not self._ended:
            self._ended = True
            self._kernel.call_void(self._kernel.fn['compress_end'], "i",
                                   [self._session])


class Kernel:
    """AiZipKernel.dll 的句柄。整进程一份。

    构造失败时 `loaded` 为 False，原因见 last_error()——不抛异常，理由见
    模块头部。
    """

    EXPORTS = (
        'aizip_error', 'aizip_version', 'aizip_open', 'aizip_close',
        'aizip_needs_password',
        'aizip_entry_count', 'aizip_entry_path', 'aizip_entry_is_dir',
        'aizip_entry_size', 'aizip_entry_pack_size', 'aizip_entry_encrypted',
        'aizip_entry_mtime', 'aizip_entry_crc', 'aizip_entry_has_crc',
        'aizip_entry_method', 'aizip_format_name', 'aizip_single_top_dir',
        'aizip_is_archive_path',
        'aizip_extract_begin', 'aizip_extract_step', 'aizip_extract_cancel',
        'aizip_extract_end', 'aizip_extract_set_overwrite',
        'aizip_extract_skipped', 'aizip_extract_wrong_password',
        'aizip_compress_begin', 'aizip_compress_step', 'aizip_compress_cancel',
        'aizip_compress_end', 'aizip_compress_set_level',
        'aizip_compress_set_solid', 'aizip_compress_set_format',
        'aizip_compress_set_volume',
    )

    def __init__(self, path_hint):
        # ── 为什么默认值要调用方显式传 ──
        # 编译器对**字符串字面量默认值**有 bug（实测报 "default value slot
        # is corrupt"）。空串也行，但必须在函数体里判——所以签名里不给
        # 默认值，由调用方传 ""。
        if path_hint == "":
            path_hint = "AiZipKernel"

        self.loaded = False
        self._dll = 0
        self.box = 0
        self.fn = {}
        self._last_error = ""

        self._dll = os.dll.load(path_hint)
        if self._dll == 0:
            self._last_error = "无法加载 AiZipKernel: " + os.dll.error()
            return

        for name in self.EXPORTS:
            address = os.dll.symbol(self._dll, name)
            if address == 0:
                self._last_error = "内核缺少导出函数: " + name
                return
            self.fn[name[len('aizip_'):]] = address

        # 复用一个 box 装所有出参：每次调用前它被覆盖，读回来就取走了。
        self.box = os.dll.new_box()
        if self.box == 0:
            self._last_error = "无法分配出参槽"
            return
        self.loaded = True

    # ── 基础调用 ──

    def last_error(self):
        return self._last_error

    def error(self):
        if not self.loaded:
            return self._last_error
        return os.dll.call(self.fn['error'], "", 'w', []) or ""

    def version(self):
        return os.dll.call(self.fn['version'], "", 'w', []) or ""

    def call_int(self, address, signature, values):
        raw = os.dll.call(address, signature, 'i', values)
        if raw is None:
            # `os.dll.call` 在签名/实参个数对不上时返回 None（而不是崩进程）。
            # 直接 `int(None)` 会把一句可读的错误变成 TypeError，所以这里
            # 退回 0（= 失败），真正的理由留在 os.dll.error() 里。
            return 0
        return int(raw)

    def call_text(self, address, signature, values):
        """调一个「状态 + 出参宽字符串」形态的导出函数。

        ── 为什么不能直接用返回类型 'w' ──
        扁平 C ABI 里返回字符串的标准形状是 `int f(..., const wchar_t** out)`：
        返回值是成败，文本从出参出来。用 'w' 去调会把那个 int（0 或 1）当成
        `wchar_t*` 解引用，进程当场崩在地址 1 上（0xC0000005）。

        所以走两步：'i' 看状态，再从 box 里把指针读成文本。
        """
        ok = os.dll.call(address, signature, 'i', values)
        if ok is None or int(ok) == 0:
            return ""
        return os.dll.box_text(self.box) or ""

    def call_out_u64(self, address, signature, values):
        """导出函数把结果写进出参 box：调用后读回那 8 字节。"""
        ok = os.dll.call(address, signature, 'i', values)
        if ok is None or int(ok) == 0:
            return 0
        return os.dll.box_int(self.box)

    def call_void(self, address, signature, values):
        os.dll.call(address, signature, 'v', values)

    def new_box(self):
        return os.dll.new_box()

    def free_box(self, box):
        os.dll.free_box(box)

    def box_int(self, box):
        return os.dll.box_int(box)

    def pump(self, step_fn, session, cancel_fn, wrong_password_fn, on_progress):
        """驱动一个会话直到结束。

        step 返回 1=未完成 0=完成 -1=出错 -2=取消。

        ── on_progress 为什么是必需参数 ──
        本语言没有默认参数（字符串字面量默认值会触发编译器的「default value
        slot is corrupt」），所以传 None 表示「不需要进度」。每轮调一次，
        参数是 (done, total, current) 三个——current 是当前成员名，可能为空。

        ── 为什么 step 有四个实参 ──
        `aizip_*_step(session, outDone, outTotal, outCurrent)`：最后那个出参
        是当前正在处理的条目名。少传一个不会报错，但会把 box 的地址当成
        文件名的存储地址写进去——损坏的是别的内存。
        """
        done_box = os.dll.new_box()
        total_box = os.dll.new_box()
        current_box = os.dll.new_box()
        if done_box == 0 or total_box == 0 or current_box == 0:
            return 'error'
        try:
            while True:
                status = self.call_int(step_fn, "ippp",
                                       [session, done_box, total_box, current_box])
                if on_progress is not None:
                    on_progress(os.dll.box_int(done_box),
                                os.dll.box_int(total_box),
                                os.dll.box_text(current_box))
                if status == 1:
                    continue
                if status == 0:
                    return 'ok'
                if status == -2:
                    return 'canceled'
                if wrong_password_fn is not None and \
                        self.call_int(wrong_password_fn, "i", [session]) != 0:
                    return 'wrong_password'
                return 'error'
        finally:
            os.dll.free_box(done_box)
            os.dll.free_box(total_box)
            os.dll.free_box(current_box)

    # ── 打开 ──

    def is_archive_path(self, path):
        return self.call_int(self.fn['is_archive_path'], "w", [path]) != 0

    def needs_password(self):
        return self.call_int(self.fn['needs_password'], "", []) != 0

    def open(self, path, password):
        """打开一个包。失败返回 None，原因见 error()。"""
        if not self.loaded:
            return None
        box = os.dll.new_box()
        if box == 0:
            return None
        try:
            ok = os.dll.call(self.fn['open'], "wwp", 'i', [path, password, box])
            if ok is None or int(ok) != 1:
                return None
            return Archive(self, os.dll.box_int(box))
        finally:
            os.dll.free_box(box)

    # ── 压缩 ──

    def compress_begin(self, sources, archive_path, password):
        """开始压缩。失败返回 None，原因见 error()。"""
        if not self.loaded:
            return None
        box = os.dll.new_box()
        if box == 0:
            return None
        try:
            ok = os.dll.call(self.fn['compress_begin'], "aiwwp", 'i',
                            [list(sources), len(sources), archive_path,
                             password, box])
            if ok is None or int(ok) != 1:
                return None
            return CompressSession(self, os.dll.box_int(box))
        finally:
            os.dll.free_box(box)

    def close(self):
        if self.box:
            os.dll.free_box(self.box)
            self.box = 0
        if self._dll:
            os.dll.close(self._dll)
            self._dll = 0
        self.loaded = False
