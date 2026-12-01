"""把结算单画成文本。

── 为什么渲染单独一层 ──

排版是唯一会因为「想换个样子」而改动的部分：加一列、换分隔线、金额对齐。
把它从计算里抽出来之后，`Invoice` 里每一个方法都只回答「这个数是多少」，
不再混着「这个数印在哪一列」。

── 分隔线宽度 ──

`WIDTH = 46` 是整张单子的宽度。四个地方用到它（两条等号线、一条短横线、
标题居中），写成一个常量比在四处重复 `"=" * 46` 更安全——改宽度时不会漏。
"""

from shop.money import format_amount

WIDTH = 46


class ReceiptView:
    def __init__(self, invoice):
        self.invoice = invoice

    def rule(self, ch):
        return ch * WIDTH

    def render_line(self, line):
        return ("  " + line.name + " x" + str(line.count) + "  " +
                format_amount(line.total()))

    def render_discount(self):
        invoice = self.invoice
        if invoice.discount() > 0:
            return ("满 " + str(invoice.pricing.discount_threshold) + " 减" +
                    "  -" + format_amount(invoice.discount()))
        return "未满 " + str(invoice.pricing.discount_threshold) + "，无折扣"

    def render_shipping(self):
        invoice = self.invoice
        if invoice.shipping() > 0:
            return "运费        " + format_amount(invoice.shipping()) + " 元"
        return "运费        免运费"

    def render(self):
        invoice = self.invoice
        lines = [self.rule("="), "订单结算单", self.rule("=")]
        for line in invoice.lines:
            lines.append(self.render_line(line))
        lines.append(self.rule("-"))
        lines.append("小计        " + format_amount(invoice.subtotal()) +
                     " 元（" + str(invoice.item_count()) + " 件）")
        lines.append(self.render_discount())
        lines.append(self.render_shipping())
        lines.append("税额(" + str(int(invoice.pricing.tax_rate * 100)) +
                     "%)  " + format_amount(invoice.tax()) + " 元")
        lines.append(self.rule("="))
        lines.append("应付        " + format_amount(invoice.payable()) + " 元")
        lines.append(self.rule("="))
        return lines
