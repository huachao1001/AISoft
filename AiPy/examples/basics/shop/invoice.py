"""订单与结算单：数据、规则、渲染三层分开。

── 三个类的分工 ──

  OrderLine    一行订单：名字、单价、数量，自己算小计
  Invoice      把若干行 + 一套规则算成一张结算单（小计/折扣/运费/税额/应付）
  ReceiptView  把 Invoice 画成文本

这样分之后，「改规则」只动 `pricing.py`，「改排版」只动 `ReceiptView`，
而 `Invoice` 两边都不关心。原先这些都是模块级函数与散落的变量，改一处
要通读整份脚本才能确认没有别的计算跟着变。

── 为什么 `Invoice` 不自己算钱 ──

它只负责**汇总**与**顺序**（先小计、再折扣、再运费、最后税额——税率作用
在折后金额加运费上）。每个环节的算式在 `Pricing` 里，于是「这条规则是
什么」永远只有一处答案。
"""


class OrderLine:
    def __init__(self, name, price, count):
        self.name = name
        self.price = price
        self.count = count

    def total(self):
        return self.price * self.count


class Invoice:
    def __init__(self, lines, pricing):
        self.lines = lines
        self.pricing = pricing

    def subtotal(self):
        total = 0
        for line in self.lines:
            total = total + line.total()
        return total

    def item_count(self):
        total = 0
        for line in self.lines:
            total = total + line.count
        return total

    def discount(self):
        return self.pricing.discount_for(self.subtotal())

    def after_discount(self):
        return round(self.subtotal() - self.discount(), 2)

    def shipping(self):
        return self.pricing.shipping_for(self.after_discount())

    def taxable(self):
        return round(self.after_discount() + self.shipping(), 2)

    def tax(self):
        return self.pricing.tax_for(self.taxable())

    def payable(self):
        return round(self.taxable() + self.tax(), 2)
