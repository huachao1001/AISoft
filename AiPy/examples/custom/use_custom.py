# 自定义 pylib 示例：脚本侧。
#
# ── 这个目录演示什么 ──
#
# 不是「怎么用标准库」，而是**怎么给 AiPy 加一个新的库**。所以这里有 C++，
# 而 `examples/` 下别的目录都只有 `.py`——铁律八约束的是应用开发（写 .py、
# 打成 exe），库作者这条路天然必须有 C++，否则无以为例。豁免只开给这一个
# 目录，且判据由 `tests/libs/check_custom_pylib.py` 真的编译、打包、运行。
#
# ── 三步 ──
#
#   1. 写库：`src/module.cpp` 声明模块，每个函数一个 `src/fn_*.cpp`
#   2. 打包：`custom.pylib`（ZIP 里放 manifest + 静态库）
#   3. 用：脚本 `import custom`，打包时 `--lib-dir` 指向放着它的目录
#
# 第 2、3 步在构建里是自动的（见 CMakeLists.txt 的 aipy_pylib_custom），
# 手工做只需要两行：
#
#   cl /c /EHsc /Iinclude examples\custom_pylib\src\*.cpp
#   lib /OUT:custom_pylib.lib module.obj fn_greet.obj fn_shout.obj
#   python tools\pcc\pack_pylib.py --module custom ^
#       --library custom_pylib.lib --output build\custom.pylib
#
# ── 与系统库的关系 ──
#
# 没有任何关系，也不需要：系统库用的就是这两条宏。而且**自己的库优先**——
# 把一份 `custom.pylib` 放进 lib 目录就生效；同理，放一份自己的 `fs.pylib`
# 会覆盖 `system.pylib` 里的 fs（查找顺序见 pcc 的 findPylibForModule）。

import custom

# ── 1. 两个函数 ──
print(custom.greet("AiPy"))
print(custom.greet())

# 返回值就是普通的值：拼接、比较、放进容器都照常。
message = custom.greet("world")
print(message + " / 长度 " + str(len(message)))

# ── 2. 参数不足不报错 ──
#
# 库层用返回值表达失败，抛异常是语言层的事。所以 `custom.shout()` 返回
# "!"，脚本不该因为少传一个参数就中断。
print(custom.shout("hello"))
print(custom.shout())

# ── 3. 自检 ──
#
# 示例自己带断言：照着它写代码的人改坏了会立刻看见，而不是等到某个测试。
checks = []
checks.append(custom.greet("x") == "Hello, x!")
checks.append(custom.greet() == "Hello, world!")
checks.append(custom.shout("abc") == "ABC!")
checks.append(len(custom.shout("ab")) == 3)
passed = 0
for ok in checks:
    if ok:
        passed = passed + 1
print("自检通过: " + str(passed) + " / " + str(len(checks)))
