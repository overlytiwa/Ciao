"""Render our own SVG polygons to a multi-image Windows ICO. No external art.
Requires Pillow. All sizes retain an RGBA transparent canvas.
"""
from pathlib import Path
from xml.etree import ElementTree as ET
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent
def render(path, size):
    svg = ET.parse(path).getroot()
    extent = float(svg.attrib['viewBox'].split()[2])
    scale = size * 8 / extent
    canvas = Image.new('RGBA', (size*8, size*8), (0,0,0,0))
    draw = ImageDraw.Draw(canvas)
    for shape in svg:
        if shape.tag.endswith('polygon'):
            points = [tuple(float(v)*scale for v in xy.split(','))
                      for xy in shape.attrib['points'].split()]
            draw.polygon(points, fill=shape.attrib['fill'])
    return canvas.resize((size,size), Image.Resampling.LANCZOS)

if __name__ == '__main__':
    sizes = [16,20,24,32,40,48,64,128,256]
    images = [render(ROOT / ('Ciao-tray.svg' if s<=24 else 'Ciao.svg'),s) for s in sizes]
    images[-1].save(ROOT/'Ciao.ico', sizes=[(s,s) for s in sizes], append_images=images[:-1])
    images[0].save(ROOT/'Ciao-tray.png')
    images[-1].save(ROOT/'Ciao.png')
    with Image.open(ROOT/'Ciao.ico') as icon:
        assert icon.ico.sizes() == {(s,s) for s in sizes}
        assert all(icon.ico.getimage((s,s)).getpixel((0,0))[3]==0 for s in sizes)
    print('Ciao.ico: 9 sizes, 16 through 256 px; transparent corners verified')
