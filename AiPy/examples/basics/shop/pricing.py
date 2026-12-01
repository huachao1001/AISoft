"""结算规则：满减、运费、税额。

── 为什么规则单独一个模块 ──

这一份是可被反复调整的部分。把「满多少打折、多少免运费、税率多少」与
「怎么绘制结算单」分开之后，改规则不需要碰任何输出代码。

── 规则都是类字段，可以整体替换 ──

`Pricing` 的字段就是规则。想试另一套规则时，构造一个改了字段的实例即可，
不必改任何一份文件——这是面向对象在这里真正买到的东西，而不是把函数包进
一个没有状态的壳里。
"""


class Pricing:
    """一套结算规则。

    字段名与含义：
      discount_threshold  订单小计达到这个金额才打折
      discount_rate       折扣率（0.9 表示打九折）
      free_shipping_at    折后金额达到这个数就免运费
      shipping_fee        不免运费时的运费
      tax_rate            税率
    """

    def __init__(self, discount_threshold, discount_rate, free_shipping_at,
                 shipping_fee, tax_rate):
        self.discount_threshold = discount_threshold
        self.discount_rate = discount_rate
        self.free_shipping_at = free_shipping_at
        self.shipping_fee = shipping_fee
        self.tax_rate = tax_rate

    def discount_for(self, subtotal):
        """满减金额。未达门槛返回 0。"""
        if subtotal >= self.discount_threshold:
            return round(subtotal * (1 - self.discount_rate), 2)
        return 0

    def shipping_for(self, after_discount):
        """运费。折后金额够高就免运费。"""
        if after_discount < self.free_shipping_at:
            return self.shipping_fee
        return 0

    def tax_for(self, taxable):
        """税额。"""
        return round(taxable * self.tax_rate, 2)
