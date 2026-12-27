"""AgentClient 资源生成脚本（开发期使用）。

用法：
    python tools/make_assets.py [reference.png]

- app_icon.png / agentclient.ico：主题蓝微信气泡应用图标
- bg_avatar_file.png：主题蓝助手聊天头像（由参考图裁出后重着色）
- bg_avatar_me.png：用户聊天头像

运行时只读取 assets/images/ 下打包好的资源，不依赖参考图。
"""

import os
import sys

from PIL import Image, ImageDraw


HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.normpath(os.path.join(HERE, '..'))
ASSETS = os.path.join(PROJECT, 'assets', 'images')
DEFAULT_REFERENCE = os.path.join(
    os.environ.get('TEMP', ''), 'codex-clipboard-T6Di8R.png')
THEME_BLUE = (46, 124, 246, 255)
FILE_AVATAR_OLD_BG = (1, 194, 96)
FILE_AVATAR_NEW_BG = (46, 124, 246)


def rounded_crop(image, box, radius):
    crop = image.crop(box).convert('RGB')
    width, height = crop.size
    scale = 4
    mask = Image.new('L', (width * scale, height * scale), 0)
    draw = ImageDraw.Draw(mask)
    draw.rounded_rectangle(
        (0, 0, width * scale - 1, height * scale - 1),
        radius=radius * scale,
        fill=255,
    )
    mask = mask.resize((width, height), Image.Resampling.LANCZOS)
    result = crop.convert('RGBA')
    result.putalpha(mask)
    return result


def make_app_icon():
    size = 256
    scale = 4
    canvas = Image.new('RGBA', (size * scale, size * scale), (0, 0, 0, 0))
    draw = ImageDraw.Draw(canvas)
    draw.rounded_rectangle(
        (8 * scale, 8 * scale, 248 * scale, 248 * scale),
        radius=58 * scale,
        fill=THEME_BLUE,
    )
    draw.ellipse(
        (42 * scale, 48 * scale, 186 * scale, 164 * scale),
        fill=(255, 255, 255, 255),
    )
    draw.polygon(
        [(58 * scale, 142 * scale), (42 * scale, 186 * scale),
         (96 * scale, 156 * scale)],
        fill=(255, 255, 255, 255),
    )
    draw.ellipse(
        (122 * scale, 104 * scale, 218 * scale, 186 * scale),
        fill=THEME_BLUE,
    )
    draw.polygon(
        [(190 * scale, 168 * scale), (220 * scale, 206 * scale),
         (166 * scale, 180 * scale)],
        fill=THEME_BLUE,
    )
    for cx in (88, 138):
        draw.ellipse(
            ((cx - 9) * scale, 93 * scale, (cx + 9) * scale, 111 * scale),
            fill=THEME_BLUE,
        )
    for cx in (152, 188):
        draw.ellipse(
            ((cx - 6) * scale, 134 * scale, (cx + 6) * scale, 146 * scale),
            fill=(255, 255, 255, 255),
        )
    icon = canvas.resize((size, size), Image.Resampling.LANCZOS)
    icon.save(os.path.join(ASSETS, 'app_icon.png'))
    icon.save(
        os.path.join(ASSETS, 'agentclient.ico'),
        format='ICO',
        sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128),
               (256, 256)],
    )


def recolor_file_avatar():
    path = os.path.join(ASSETS, 'bg_avatar_file.png')
    if not os.path.isfile(path):
        return False
    image = Image.open(path).convert('RGBA')
    probe = image.getpixel((4, 4))
    if probe[3] > 200 and probe[2] > probe[1] + 40:
        return False
    old = FILE_AVATAR_OLD_BG
    new = FILE_AVATAR_NEW_BG
    weights = [255 - old[0], 255 - old[1], 255 - old[2]]
    denom = float(weights[0] * weights[0] + weights[1] * weights[1] +
                  weights[2] * weights[2])
    out = Image.new('RGBA', image.size, (0, 0, 0, 0))
    src = image.load()
    dst = out.load()
    for y in range(image.height):
        for x in range(image.width):
            r, g, b, a = src[x, y]
            if a == 0:
                continue
            t = (weights[0] * (r - old[0]) + weights[1] * (g - old[1]) +
                 weights[2] * (b - old[2])) / denom
            if t < 0.0:
                t = 0.0
            if t > 1.0:
                t = 1.0
            nr = int(new[0] + (255 - new[0]) * t + 0.5)
            ng = int(new[1] + (255 - new[1]) * t + 0.5)
            nb = int(new[2] + (255 - new[2]) * t + 0.5)
            dst[x, y] = (nr, ng, nb, a)
    out.save(path)
    return True


def main():
    os.makedirs(ASSETS, exist_ok=True)
    reference = DEFAULT_REFERENCE
    if len(sys.argv) > 1:
        reference = sys.argv[1]
    if os.path.isfile(reference):
        image = Image.open(reference).convert('RGB')
        if image.size == (783, 556):
            rounded_crop(image, (12, 42, 48, 78), 5).save(
                os.path.join(ASSETS, 'bg_avatar_me.png'))
            if not os.path.isfile(os.path.join(ASSETS, 'bg_avatar_file.png')):
                rounded_crop(image, (72, 94, 108, 130), 6).save(
                    os.path.join(ASSETS, 'bg_avatar_file.png'))
        else:
            print('参考图尺寸应为 783x556，实际为 %dx%d，跳过头像裁切' % image.size)
    else:
        print('找不到参考图：' + reference + '，跳过头像裁切')

    recolor_file_avatar()
    make_app_icon()

    for name in sorted(os.listdir(ASSETS)):
        path = os.path.join(ASSETS, name)
        if name.endswith('.png'):
            with Image.open(path) as item:
                print('  %-26s %dx%d' % (name, item.width, item.height))
        else:
            print('  ' + name)
    return 0


if __name__ == '__main__':
    sys.exit(main())
