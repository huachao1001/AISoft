# archive 示例：把一段字节压小，再完整还原。
#
# 演示 `src/libs/archive`。它只有两类能力，演示也按这两件事分开：
#
#   压缩   archive.compress(data)          bytes -> 更小的 bytes
#          archive.decompress(data, size)  压回去的 bytes -> 原 bytes
#
#   定长整数  archive.pack_u32 / pack_u64    整数 -> 4 / 8 字节（小端）
#            archive.get_u32 / get_u64      bytes + 偏移 -> 整数
#
#   dist\pcc.exe --exe examples\archive\roundtrip.py demo.exe ^
#       --build-dir build --lib-dir build
#
# ── 为什么解压要自己给长度 ──
#
# XPRESS_HUFF 的块头里没有「解压后多大」这个字段。真实的调用方（安装包）
# 把长度写在清单里，所以这里也一样：长度是调用方知道、库不知道的东西。
# 给的数不对就会失败——那比「猜一个、截断一半、静默返回」好得多。
#
# ── 为什么定长整数在压缩库里 ──
#
# 它们服务的是同一个场景：拼一段二进制结构（头部、索引、尾部）。压缩后的
# 块要和「这个块从哪开始、多长」一起存，那两样就是 u32 / u64。分开两个库，
# 写这段的脚本得记住「压缩在 A、拼整数在 B」。
import archive


class RoundTrip:
    def __init__(self):
        self.raw = None
        self.packed = None

    def encode(self):
        # 文本要先编码成 bytes：本语言没有隐式编码，`.encode()` 也不存在。
        # 所以直接用 bytes 字面量拼——这是脚本里造二进制最直接的方式。
        self.raw = b"AiPy archive roundtrip.\n" * 40
        self.packed = archive.compress(self.raw)
        print("原长: " + str(len(self.raw)))
        print("压后: " + str(len(self.packed)))
        print("变小了: " + str(len(self.packed) < len(self.raw)))

    def decode(self):
        back = archive.decompress(self.packed, len(self.raw))
        print("还原长度: " + str(len(back)))
        print("逐字节相同: " + str(back == self.raw))

    def numbers(self):
        # 小端：低字节在前。1 的 4 字节是 01 00 00 00，259 是 03 01 00 00。
        four = archive.pack_u32(259)
        print("u32 长度: " + str(len(four)))
        print("u32 首字节: " + str(four[0]) + "," + str(four[1]))
        print("u32 往返: " + str(archive.get_u32(four, 0)))

        eight = archive.pack_u64(4294967296)  # 2^32，低 4 字节为 0
        print("u64 长度: " + str(len(eight)))
        print("u64 往返: " + str(archive.get_u64(eight, 0)))

        # 偏移：在一段数据中间读。
        blob = b"\x01\x02\x03\x04\x05\x06\x07\x08"
        print("偏移读取: " + str(archive.get_u32(blob, 4)))

    def boundaries(self):
        # 越界返回 None，不是静默给 0——0 是合法值，混起来分不清。
        tiny = b"\x01\x02"
        print("越界 u32: " + str(archive.get_u32(tiny, 0) == None))
        print("越界偏移: " + str(archive.get_u32(b"", 0) == None))
        # 压坏的数据同样返回 None。
        print("坏块: " + str(archive.decompress(b"\x00", 100) == None))
        # 空输入压缩不失败：安装包允许零字节文件。
        empty = archive.compress(b"")
        print("空块可解: " + str(archive.decompress(empty, 0) == b""))

    def run(self):
        print("compressapi 可用: " + str(archive.available()))
        self.encode()
        self.decode()
        self.numbers()
        self.boundaries()


RoundTrip().run()
