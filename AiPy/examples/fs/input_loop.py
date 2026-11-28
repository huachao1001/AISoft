# fs 示例 2：`input()`——与 open 同构的另一个裸名。
#
# 这一份也只 import 了 `fs` 之外的零个库：`input` 由 fs.pylib 用
# AIPY_PYLIB_BUILTIN 注册成裸名，脚本里不用 import 就能用。
#
#   dist\pcc.exe --exe examples\fs\input_loop.py ask.exe ^
#       --build-dir build --lib-dir build
#
# 打包之后双击：提示语停在窗口里、光标等键盘输入，敲完回车才继续。这正是
# 「打包出来的 exe 能不能是真正的小工具」的答案。
#
# ── 与 CPython 的差异 ──
#
#   1. 提示语不换行、返回值剥掉行尾的 `\r`/`\n` —— 与 CPython 完全一致，
#      `tests/libs/check_input.py` 逐字节对拍守着这条。
#   2. stdin 到底时同样抛 EOFError（文案也一致）。

print("=== 单位换算 ===")

# input 的提示语不带换行，光标紧跟在冒号后面。
raw = input("输入一个数字（直接回车结束）: ")

# 空输入时立刻结束：这样自动化测试喂一个空行就能跑完，不必等 EOF。
if len(raw) == 0:
    print("没有输入，结束")
else:
    # 输入永远是字符串，要算数得自己转。转换失败抛 ValueError，与 CPython
    # 写法完全一致，用 try/except 兜住。
    try:
        value = float(raw)
        ok = True
    except ValueError:
        ok = False

    if not ok:
        print("不是一个数字: " + raw)
    else:
        print(raw + " 米 = " + str(round(value * 3.28084, 2)) + " 英尺")
        print(raw + " 公斤 = " + str(round(value * 2.20462, 2)) + " 磅")

print("（结束）")
