"""AiPic 的入口脚本。

── 为什么入口在仓库根、实现在 src/ ──
`pcc` 的资源根固定为「入口脚本所在目录的 assets/」，所以要把 assets 放在
src 外面，入口就必须与 assets 同级；否则打包时一个资源都收不到——而那种
失败是静默的：产物能跑、只是所有 `ui.load` 都报「产物里没有这个布局」。

── 为什么入口单独一个文件 ──
本语言没有 `if __name__ == "__main__"`：一个文件被 import 时它的模块级
代码就会执行一次。所以「可被 import 的模块」里不能写启动调用。
"""

import src.main as app_module

app_module.main()
