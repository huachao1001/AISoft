# 写一个自己的 pylib

这个目录演示**库作者**那条路：给 AiPy 加一个脚本能 `import` 的新模块。

其余 `examples/` 目录都只有 `.py`——那是应用开发的形态（写 `.py`、打成
exe）。这里是唯一带 C++ 的目录，因为「怎么加库」天然需要 C++；判据由
`tests/libs/check_custom.py` 真的编译、打包、运行来兜着。

## 三步

### 1. 写库

```
src/module.cpp      AIPY_PYLIB_MODULE(custom);
src/fn_greet.cpp    AIPY_PYLIB_FUNCTION(custom, greet, greetImpl);
src/fn_shout.cpp    AIPY_PYLIB_FUNCTION(custom, shout, shoutImpl);
```

两条宏就这么多，与系统库（`src/libs/`）、与 `tests/pylib/` 完全一样，没有
私有注册接口：

| pybind11 | AiPy |
|---|---|
| `PYBIND11_MODULE(custom, m)` | `AIPY_PYLIB_MODULE(custom);` |
| `m.def("greet", &greet)` | `AIPY_PYLIB_FUNCTION(custom, greet, greetImpl);` |

**函数必须一个 `.cpp` 一个。** 静态库的抽取粒度是 `.obj`：`greet` 与
`shout` 写进同一个文件，脚本只调 `greet` 时 `shout` 也会被拉进产物。功能
不受影响，只是按需链接失效——而产物变大不会报错。

实现约定只有一条：**参数不够就返回一个可预期的值，不抛异常**。库层用返回
值表达失败，抛异常是语言层的事。

### 2. 打包

```bat
cl /c /EHsc /nologo /Iinclude examples\custom\src\*.cpp
lib /nologo /OUT:custom_pylib.lib module.obj fn_greet.obj fn_shout.obj
python tools\pcc\pack_pylib.py --module custom ^
    --library custom_pylib.lib --output build\custom.pylib
```

构建里这三步是自动的（`CMakeLists.txt` 的 `aipy_pylib_custom`），产物在
`build/custom.pylib`。

产物名必须是 `<模块名>_pylib.lib`：打包器按它取原生库。交付形态只有
`.pylib`，那份 `.lib` 是中间产物。

### 3. 用

```bat
build\pcc.exe --exe examples\custom\use_custom.py app.exe --lib-dir build
```

`--lib-dir` 指向放着 `custom.pylib` 的目录。脚本侧就是普通的
`import custom`，与用 `os` / `json` 没有区别。

## 替换系统实现

查找顺序是**先 `<模块>.pylib`、后 `system.pylib` 的模块表**。所以放一份自己
的 `fs.pylib` 进 lib 目录，它就盖住内置的 fs——这是「用户能换掉某个系统库而
不用改 AiPy」的全部依据。

`tests/probe_merged_pylib.py` 守着这条顺序。它不靠「目录里恰好有一份分库
包」，而是现场打一个函数清单为空的覆盖包，断言打包必须失败、删掉后必须恢复。

## 这个库能碰平台，核心不能

`src/` 下的语言层不认识任何具体能力（AGENTS.md 铁律一），而**库**正是那些
能力的落点。所以你的库要调 Win32 就直接 `#include <windows.h>`，要读文件
就调平台 API，不必请求 VM 开一个口子。

唯一的边界：别在库里塞一个具体 GUI 框架（`aipy_layers` 会拦）。
