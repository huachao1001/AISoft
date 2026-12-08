"""同目录的图片列表与翻页。

── 为什么每次打开都重建列表 ──
目录内容随时会变：别的程序删了文件、刚另存了一张。缓存列表要回答「什么时候
失效」，而那个答案永远不准。扫一次目录是毫秒级的事，翻页又不是高频操作。

── 为什么排序在脚本里做 ──
`os.listdir` 给的是文件系统顺序（通常是创建序），资源管理器给的是按名字排。
两者不一致时，左边按一下跳到的「上一张」在用户眼里是乱的。排序规则是产品
决定，不属于 `os`。
"""

import os.path


# 认得的图片后缀。判据只有一条：**这个后缀的图片，`image.info` 能打开**。
# 不认的（.psd / .raw / .svg）不进列表——翻页时停在一张打不开的图上，
# 比不在列表里更糟。
IMAGE_EXTS = [".png", ".jpg", ".jpeg", ".bmp", ".gif", ".tif", ".tiff",
              ".ico", ".webp"]


def is_image_name(name):
    """按后缀判断。大小写都认（.JPG 很常见）。

    ── 为什么用 `endswith` 而不是找最后一个点 ──
    AiPy 的字符串没有 `rfind`。`endswith` 对「后缀」这件事本来就更直接，
    而且 `.tar.gz` 这类双段后缀也能按需要逐个写。
    """
    lower = name.lower()
    for known in IMAGE_EXTS:
        if lower.endswith(known):
            return True
    return False


def _sort_key(name):
    """排序键：把每个数字段补成固定宽度，整体拼成一个字符串。

    ── 为什么不用「整数、字符交替的元组」──
    CPython 里 `[1, 2] < [1, 10]` 是 True（逐元素比），但 AiPy 的容器比较
    不是这个语义——实测 `[1, "."] < [2, "."]` 返回 False。而 `list.sort()`
    又不接受 `key=`，`sorted()` 也不接受。所以只能造一个**字符串**键让排序
    自己按字典序比，而字符串比较在这门语言里是可靠的。

    补零宽度取 10：真实文件名里超过 10 位的数字段极少（时间戳也就 13 位，
    那种文件名本来就该按字典序）。宽度固定带来一个副作用——`a1.png` 与
    `a01.png` 会得到同一个键，排序结果取决于它们的相对顺序；那可以接受，
    因为文件系统本来就分不清这两者「谁更靠前」。
    """
    key = ""
    digits = ""
    for ch in name:
        if ch >= "0" and ch <= "9":
            digits = digits + ch
        else:
            if len(digits) > 0:
                key = key + _pad(digits)
                digits = ""
            key = key + ch.lower()
    if len(digits) > 0:
        key = key + _pad(digits)
    return key


def _pad(digits):
    """数字段补到 10 位。前导零不影响语义，只用来让字典序等于数值序。"""
    while len(digits) < 10:
        digits = "0" + digits
    return digits


def siblings(path):
    """返回同目录的图片路径列表（按名字排序），以及 `path` 在其中的下标。

    找不到 `path` 时下标是 -1：那张图可能刚被删掉，而「打开」已经成功了
    （字节还在手里），翻页暂时不可用。
    """
    folder = os.path.dirname(path)
    if folder == "":
        folder = "."
    entries = os.listdir(folder)
    if entries is None:
        return [], -1

    names = []
    for name in entries:
        if is_image_name(name):
            names.append(name)
    # `list.sort()` 不接受 `key=`（AiPy 的列表方法只有零参 sort），所以
    # 自己按「补零后的字符串键」插排。规模是几百个文件名，插入排序足够。
    names = _sorted_names(names)

    paths = []
    index = -1
    target = _base_name(path).lower()
    for i in range(len(names)):
        full = os.path.join(folder, names[i])
        paths.append(full)
        if names[i].lower() == target:
            index = i
    return paths, index


def _sorted_names(names):
    """按自然序排序（`2.png` 在 `10.png` 前）。

    手写插入排序而不是 `names.sort()`：后者在这门语言里没有 `key` 参数，
    而「自然序」需要一个转换键。直接在 `_sort_key` 里把名字转成可比的
    字符串，然后比较，就绕开了容器比较的语义差异。
    """
    ordered = []
    for name in names:
        key = _sort_key(name)
        placed = False
        for i in range(len(ordered)):
            if key < _sort_key(ordered[i]):
                ordered.insert(i, name)
                placed = True
                break
        if not placed:
            ordered.append(name)
    return ordered


def _base_name(path):
    """取文件名。`os.path.basename` 已经认两种分隔符。"""
    return os.path.basename(path)