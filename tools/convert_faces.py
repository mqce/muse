"""plate.png などを RGB565 のレイヤーに変換する共通処理。

    tools/convert_portrait.py が使う。
"""

VALUES_PER_LINE = 16


def to_rgb565(r: int, g: int, b: int) -> int:
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def format_array(ctype: str, name: str, values: list[int], hex_width: int) -> str:
    lines = []
    for i in range(0, len(values), VALUES_PER_LINE):
        chunk = values[i : i + VALUES_PER_LINE]
        lines.append("    " + ", ".join(f"0x{v:0{hex_width}X}" for v in chunk) + ",")
    body = "\n".join(lines)
    return f"const {ctype} {name}[] = {{\n{body}\n}};\n"


def convert_layer(path):
    from PIL import Image

    image = Image.open(path).convert("RGBA")
    width, height = image.size
    pixels = []
    alpha = []
    for r, g, b, a in image.getdata():
        pixels.append(to_rgb565(r, g, b))
        alpha.append(a)
    return {
        "name": path.stem,
        "x": 0,
        "y": 0,
        "w": width,
        "h": height,
        "pixels": pixels,
        "alpha": alpha,
        "canvas": (width, height),
    }


def is_up_to_date(inputs: list, outputs: list) -> bool:
    if not all(p.exists() for p in outputs):
        return False
    newest_input = max(p.stat().st_mtime for p in inputs)
    oldest_output = min(p.stat().st_mtime for p in outputs)
    return oldest_output >= newest_input
