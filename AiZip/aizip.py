"""AiZip 的入口脚本。

── 为什么入口在仓库根、实现模块在 src/ ──
`pcc` 的资源根固定为「入口脚本所在目录的 assets/」（见 tools/pcc 的
collectResources）。要把 assets 放在 src 外面，入口就必须与 assets 同级，
否则打包时一个资源都收不到——而那种失败是静默的：产物能跑、只是所有
`ui.load` 都报「产物里没有这个布局」。

实现模块留在 src/ 里，按 `src.xxx` 引用（点分名映射到同名子目录）。
这样「代码」与「资源」各占一层，加布局不用碰 src，加模块也不用碰 assets。

── 为什么入口要单独一个文件 ──
本语言没有 `if __name__ == "__main__"`，也没有模块级的 `__name__`：一个文件
被 `import` 时它的模块级代码就会执行一次。所以「可被 import 的模块」里不能
写启动调用，否则一 import 就开窗口。
"""

import src.main as app_module

app_module.main()
