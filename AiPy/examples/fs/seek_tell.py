# fs 示例 3：读写大文件的一部分——seek / tell / read(n)。
#
# 演示 `src/libs/fs` 的**位置控制**。前面 `read_write.py` 演示的是整体读写，这份
# 演示「只读写其中一段」，同时说清一处与 CPython 的差异。
#
#   dist\pcc.exe --exe examples\fs\seek_tell.py demo.exe ^
#       --build-dir build --lib-dir build
#
# ── 文本模式的 tell() 与 CPython 不同 ──
#
# CPython 文本模式的 `tell()` 返回一个**不透明 cookie**（把换行转换也算进去），
# 写 `ab\n` 之后在 Windows 上是 3，而内容只有 3 个字符——不是巧合，而是
# 加上了 `\r`。它的 `seek()` 也只接受这种 cookie。
#
# 这里的位置是**解码后文本的字符下标**：可预测、可计算。代价是脚本如果在
# CPython 里靠 `tell()` 记住位置，搬过来会拿到不同数字。这条差异由
# `tests/libs/check_fs_open.py` 的「文本模式 seek/tell」用例钉住。
#
# 二进制模式两边完全一致，所以需要精确位置时用 `"rb"`。
#
# ── 为什么拆成「二进制」与「文本」两个类 ──
#
# 这份示例真正想说的是**两种模式的位置语义不一样**：二进制的位置是字节下标
# （与 CPython 完全一致），文本的位置是解码之后的字符下标（与 CPython 的
# cookie 不同）。原先它们是一段顺序代码，中间只靠注释分隔；现在两个类各自
# 只有一种模式，读者不会误以为「下一段的数字是接着上一段算的」。
#
# 共享的只有文件路径，所以它作为参数传进构造函数，不靠模块级常量。

BIN_PATH = "aipy_seek_demo.bin"
TEXT_PATH = "aipy_seek_demo.txt"


class BinarySpans:
    """二进制模式：位置就是字节下标，与 CPython 一致。"""

    def __init__(self, path):
        self.path = path

    def write_base(self):
        # 二进制模式只接受 bytes。写 str 在 CPython 里同样是 TypeError——
        # 文本模式会做换行与编码转换，而二进制模式的契约是「原样字节」。
        with open(self.path, "wb") as handle:
            handle.write(b"0123456789")

    def report(self):
        with open(self.path, "rb") as handle:
            print("起点 tell: " + str(handle.tell()))
            # read(3) 读三个字节，位置跟着走。读回来是 bytes，要显示成人能看的
            # 文本得显式 decode——CPython 里 `print` 它会打出 b'012'。
            print("前三个: " + handle.read(3).decode())
            print("读后 tell: " + str(handle.tell()))
            # seek(7) 跳到第 8 个字节，读剩下的
            handle.seek(7)
            print("从 7 开始: " + handle.read().decode())
            # whence=2 表示从末尾算：seek(0, 2) 就是跳到末尾
            handle.seek(0, 2)
            print("末尾 tell: " + str(handle.tell()))
            # whence=1 表示从当前位置：往回退 4 个字节
            handle.seek(-4, 1)
            print("回退 4 后: " + handle.read().decode())

    def self_check(self):
        with open(self.path, "rb") as handle:
            handle.seek(5)
            # 二进制读回来是 bytes，比较对象也必须是 bytes。
            checks = [handle.read(2) == b"56"]
        passed = 0
        for ok in checks:
            if ok:
                passed = passed + 1
        print("自检通过: " + str(passed) + " / " + str(len(checks)))


class TextSpans:
    """文本模式：位置按字节算，读的数量按字符算。

    这是本库唯一一处**容易记错**的地方，实测钉住它：

      read(2)   读 2 个**字符**（"你好"），与 CPython 一致
      tell()    返回**字节**下标（"你好" 是 6 字节），与 CPython 的 cookie 不同

    所以「读了两个字符」之后 tell() 是 6 而不是 2。CPython 的文本 tell 是
    不透明 cookie，两边数值本来就不保证一致；这里选字节下标是因为它可预测。
    需要精确位置时用二进制模式（`BinarySpans`），两边完全一致。
    """

    def __init__(self, path):
        self.path = path

    def write_base(self):
        with open(self.path, "w") as handle:
            handle.write("你好世界")

    def report(self):
        with open(self.path) as handle:
            print("文本读两个: " + handle.read(2))
            print("文本 tell: " + str(handle.tell()))
            handle.seek(3)
            print("跳到 3: " + handle.read(1))


binary = BinarySpans(BIN_PATH)
binary.write_base()
binary.report()

text = TextSpans(TEXT_PATH)
text.write_base()
text.report()

# 自检放在最后：它读的是二进制文件，与上面两段互不干扰。
binary.self_check()
