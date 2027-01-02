"""让远程页面只覆盖内容区，保留原生标题栏和导航按钮的命中区域。"""

from src.common import _px


class ContentPane:
    def fit(self, width, height):
        # AiPy 的透明容器也参与系统命中测试，不能覆盖侧栏和标题栏。
        self.root.x = _px(60)
        self.root.y = _px(32)
        self.root.width = max(1, _px(width - 4) - self.root.x)
        self.root.height = max(1, _px(height - 4) - self.root.y)

    def position(self, item, x, y, width, height):
        item.x = _px(x) - self.root.x
        item.y = _px(y) - self.root.y
        item.width = _px(max(1, width))
        item.height = _px(max(1, height))

    def place(self, key, x, y, width, height, visible=True):
        item = self.root.find(key)
        item.visible = visible
        if visible:
            self.position(item, x, y, width, height)
