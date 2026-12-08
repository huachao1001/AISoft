# `image` 的示例：看图工具在打开与另存时真正要做的三件事。
#
# ── 为什么不演示「读一个像素」 ──
#
# 脚本拿到的是一张图的**字节**，不是像素矩阵——那是有意的：像素矩阵的生命
# 周期（谁分配、多大、什么时候释放）不该暴露给脚本。要动像素就走整图变换
# （旋转、换格式），那正是另存需要的全部。
#
# ── 夹具怎么来 ──
#
# 示例不能依赖「旁边正好有一张 png」。这里用 `archive` 之外的最朴素办法：
# 直接把一段 PNG 字节写在脚本里（base64 太长，所以用 bytes 字面量拼）。
# 一张 2×2 的最小 PNG 只有 80 来字节。
import image

# 2×2：左上红、右上绿、左下蓝、右下白，全不透明。
# 字节来自 `struct` + `zlib` 生成（见 tests/libs/check_image.py 的 make_png），
# 这里只是把结果钉下来当夹具。
PNG = (
    b"\x89\x50\x4e\x47\x0d\x0a\x1a\x0a\x00\x00\x00\x0d\x49\x48\x44\x52"
    b"\x00\x00\x00\x02\x00\x00\x00\x02\x08\x06\x00\x00\x00\x72\xb6\x0d"
    b"\x24\x00\x00\x00\x12\x49\x44\x41\x54\x78\xda\x63\xf8\xcf\xc0\xf0"
    b"\x1f\x0c\x81\x34\x18\x00\x00\x49\xc8\x09\xf7\x03\xd9\x64\xf1\x00"
    b"\x00\x00\x00\x49\x45\x4e\x44\xae\x42\x60\x82"
)

# ── 1. 打开之前先量尺寸 ──
#
# 「适应窗口」只需要宽高就能算，完整解码要分配整张图的像素。打开一张
# 5000×4000 的照片时，先量后解省下的内存是几十 MB。
info = image.info(PNG)
print("宽高: " + str(info["width"]) + "x" + str(info["height"]))
print("有透明: " + str(info["has_alpha"]))

# ── 2. 按当前角度重排像素 ──
#
# 转 90° 之后宽高互换。另存时必须有这一步——绘制层的旋转只改坐标系，存下来
# 的文件还是躺着的。
turned = image.rotate(PNG, 1, "png")
after = image.info(turned)
print("转 90°: " + str(after["width"]) + "x" + str(after["height"]))

# 转四次回到原样。逐字节相同，因为 PNG 编码是确定的。
back = PNG
for _ in range(4):
    back = image.rotate(back, 1, "png")
print("转四次相同: " + str(back == PNG))

# ── 3. 换格式另存 ──
#
# 只看文件头：JPEG 以 FF D8 开头，BMP 以 "BM" 开头。
jpeg = image.save(PNG, "jpeg")
print("存 JPEG: " + str(jpeg[0] == 255) + "," + str(jpeg[1] == 216))
bmp = image.save(PNG, "bmp")
print("存 BMP: " + str(bmp[0:2] == b"BM"))

# ── 失败返回 None，不抛异常 ──
#
# 用户挑到一个改了后缀的文本文件时，应用要的是「提示打不开」而不是一个
# 异常把消息循环带走。
print("坏字节: " + str(image.info(b"not an image") == None))
print("坏格式: " + str(image.save(PNG, "tiff") == None))
