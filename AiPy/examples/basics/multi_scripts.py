# 示例：一个能打包成 exe 交付的小工具（**多文件本地模块**）。
#
# 这份脚本演示的是**交付形态**：写完之后执行
#
#   dist\pcc.exe --exe examples\basics\multi_scripts.py build\multi_scripts.exe
#
# 就得到一个独立 exe。用户机器上不需要 Python、不需要 MSVC、不需要链接器。
#
# ── 为什么这个示例不读输入 ──
#
# 它演示的是「固定规则 + 批量数据」，所以数据写在脚本里。要交互的写法见
# `examples/fs/input_loop.py`：`input()` 来自 fs.pylib 的裸名注册，
# 与 `open` 同构——但那属于库的能力，不属于语言的基础语法。
#
# ── 它算的是什么 ──
#
# 一份订单的优惠结算：满减、折扣、税额、分档运费。规则足够琐碎，正好
# 说明为什么会想把它从主程序里拆出来——改一次规则不该重新编译整个程序。
#
# ── 为什么拆成 shop/ 下的几个文件 ──
#
# 计算规则、金额格式化、排版是三件会因为不同理由改动的事：
#
#   shop/pricing.py    规则：满多少打折、多少免运费、税率
#   shop/money.py      两位小数的格式化（带补零）
#   shop/invoice.py    订单行与结算单（汇总顺序）
#   shop/receipt.py    排版：分隔线、列宽、文案
#
# 全部塞进一个文件时，它们靠变量名区分；现在靠**文件**区分，而 `import`
# 在编译期就把它们拼进同一份字节码（见 AGENTS.md 的「本地模块」一节）。
#
# ── 为什么和基础语法示例放在同一个目录 ──
#
# 它也是**语言示例**：不 import 任何 pylib，讲的是「`import` 一个旁边的 .py
# 会被编译期拼进同一个产物」这条语言事实，与 `basics.py` 讲循环、`wordcount.py`
# 讲字典属于同一层。放在 `basics/` 里，`check_examples.py` 用同一条判据
# （与 CPython 逐字节对拍）就能覆盖它，不必为它单开一个目录与一条规则。
#
# `shop/` 是 `multi_scripts.py` 的私有模块，`basics/` 下没有别的东西会
# `import` 它，所以它不会被当成入口去打包。（`import` 名相对**入口脚本所在
# 目录**解析。）
#
# ── 打包时模块去哪了 ──
#
# `pcc --exe` 会递归读 `shop/*.py`，把它们的代码按依赖顺序编进同一个产物。
# exe 里没有 `.py`、没有模块对象，只有一份字节码——所以交付形态仍然是
# 「一个 exe」。
from shop.invoice import Invoice, OrderLine
from shop.pricing import Pricing
from shop.receipt import ReceiptView

# 优惠规则。改这里不需要碰任何 C++，也不需要碰计算与排版代码。
PRICING = Pricing(
    800,     # 满这个金额才打折
    0.9,     # 打九折
    500,     # 折后满这个数免运费
    12,      # 运费
    0.13,    # 税率
)

ORDERS = [
    OrderLine("机械键盘", 459, 1),
    OrderLine("显示器支架", 129, 2),
    OrderLine("USB 集线器", 89, 3),
    OrderLine("键盘腕托", 45, 1),
]

invoice = Invoice(ORDERS, PRICING)

for line in ReceiptView(invoice).render():
    print(line)

# ── 自检：脚本自己核对算没算错 ──
# 打包成 exe 之后没人会读源码，所以关键结果要能自己验。
expected_subtotal = 459 + 129 * 2 + 89 * 3 + 45
if invoice.subtotal() != expected_subtotal:
    print("自检失败：小计应当是 " + str(expected_subtotal))

if invoice.payable() <= 0:
    print("自检失败：应付金额不可能是 " + str(invoice.payable()))
