"""生成 NCM OUI 应用图标。

按界面左上角 app_mark 的自绘参数离线渲染：
- 亮蓝色圆角方块（#60CDFF，圆角 0.24 × 边长）
- 四根黑色圆头竖条，x 位置 0.28 / 0.43 / 0.58 / 0.73，
  高度 0.30 / 0.52 / 0.52 / 0.30，线宽 0.09 × 边长

输出：
- assets/icon-512.png   512×512 PNG
- assets/icon.ico       多尺寸 ICO（16/24/32/48/64/128/256）
- assets/icon-64.rgba   64×64 原始 RGBA（供窗口运行时图标使用）
"""

from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent.parent
ASSETS = ROOT / "assets"

MASTER = 512
SUPERSAMPLE = 4
SCALE = MASTER * SUPERSAMPLE

BLUE = (0x60, 0xCD, 0xFF, 0xFF)
BLACK = (0x00, 0x00, 0x00, 0xFF)

BARS = [
    (0.28, 0.30),
    (0.43, 0.52),
    (0.58, 0.52),
    (0.73, 0.30),
]
BAR_WIDTH = 0.09
CORNER_RADIUS = 0.24


def render_master() -> Image.Image:
    size = SCALE
    image = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    draw = ImageDraw.Draw(image)
    radius = size * CORNER_RADIUS / 2.0
    draw.rounded_rectangle((0, 0, size - 1, size - 1), radius=radius, fill=BLUE)

    bar_width = size * BAR_WIDTH
    center_y = size / 2.0
    for ratio, height_ratio in BARS:
        x = size * ratio
        half_height = size * height_ratio / 2.0
        # 圆头竖条：宽度为 bar_width，端部半径取宽度一半。
        left = round(x - bar_width / 2.0)
        right = round(x + bar_width / 2.0)
        top = round(center_y - half_height)
        bottom = round(center_y + half_height)
        draw.rounded_rectangle(
            (left, top, right, bottom),
            radius=bar_width / 2.0,
            fill=BLACK,
        )
    return image.resize((MASTER, MASTER), Image.Resampling.LANCZOS)


def main() -> None:
    ASSETS.mkdir(parents=True, exist_ok=True)
    master = render_master()

    png_path = ASSETS / "icon-512.png"
    master.save(png_path, format="PNG")

    ico_sizes = [16, 24, 32, 48, 64, 128, 256]
    ico_path = ASSETS / "icon.ico"
    master.save(ico_path, format="ICO", sizes=[(s, s) for s in ico_sizes])

    rgba_path = ASSETS / "icon-64.rgba"
    small = master.resize((64, 64), Image.Resampling.LANCZOS)
    rgba_path.write_bytes(small.tobytes())

    print(f"wrote {png_path} ({png_path.stat().st_size} bytes)")
    print(f"wrote {ico_path} ({ico_path.stat().st_size} bytes)")
    print(f"wrote {rgba_path} ({rgba_path.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
