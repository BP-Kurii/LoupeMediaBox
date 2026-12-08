#!/usr/bin/env python3
"""Generates the SVG fixtures in tests/data/svg (dev only; needs Pillow and
GIMP 2.10, whose SVG import is librsvg = the reference renderer).

Each test SVG is rendered by librsvg at scale 1 and 2 (<stem>.s<scale>.rgba,
straight RGBA). Anti-aliasing differs between renderers, so the C++ test
compares statistically (mean difference and share of strongly differing
pixels). manifest.txt: "file width height".

Also checks that core/src/svg/css_colors.inc matches Pillow's CSS color table.
Run: python3 tests/data/generate_svg_fixtures.py
"""
import base64
import io
import os
import subprocess
import tempfile
from PIL import Image, ImageColor

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "svg")
ROOT = os.path.dirname(os.path.dirname(HERE))

HEAD = '<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" '


def png_data_uri():
    im = Image.new("RGBA", (8, 6))
    for y in range(6):
        for x in range(8):
            im.putpixel((x, y), (x * 32, y * 40, 200, 255 if (x + y) % 4 else 120))
    b = io.BytesIO()
    im.save(b, "PNG")
    return "data:image/png;base64," + base64.b64encode(b.getvalue()).decode()


CASES = {
    "shapes": HEAD + '''width="160" height="120">
  <rect x="5" y="5" width="60" height="40" fill="#c33"/>
  <rect x="75" y="5" width="70" height="40" rx="12" ry="8" fill="rgb(40%, 60%, 20%)"/>
  <circle cx="35" cy="80" r="28" fill="hsl(210, 80%, 55%)"/>
  <ellipse cx="110" cy="85" rx="40" ry="20" fill="darkorange" fill-opacity="0.7"/>
  <line x1="5" y1="115" x2="155" y2="100" stroke="black" stroke-width="2"/>
  <polygon points="100,50 120,70 80,70" fill="#4a4"/>
</svg>''',
    "paths": HEAD + '''width="160" height="120" viewBox="0 0 160 120">
  <path d="M10 10 h40 v20 h-40 z M15 15 h30 v10 h-30z" fill="teal" fill-rule="evenodd"/>
  <path d="M60 30 C60 0 100 0 100 30 S140 60 140 30" fill="none" stroke="#a0a" stroke-width="3"/>
  <path d="m10 60 q20 -30 40 0 t40 0 t40 0" fill="none" stroke="navy" stroke-width="2"/>
  <path d="M20 100 a20 12 30 1 1 40 0 A20 20 0 0 0 100 100 l20-15 l20 15" fill="gold" stroke="black"/>
  <path d="M120 60L150 70 130 90z" fill="crimson"/>
</svg>''',
    "strokes": HEAD + '''width="180" height="140">
  <g fill="none" stroke="#222" stroke-width="10">
    <polyline points="15,30 45,10 75,30" stroke-linejoin="miter"/>
    <polyline points="95,30 125,10 155,30" stroke-linejoin="round" stroke-linecap="round"/>
    <polyline points="15,70 45,50 75,70" stroke-linejoin="bevel" stroke-linecap="square"/>
    <polyline points="95,75 125,45 132,75" stroke-miterlimit="2"/>
  </g>
  <path d="M15 100 H165" stroke="steelblue" stroke-width="6" stroke-dasharray="20 6 4 6"/>
  <path d="M15 120 H165" stroke="tomato" stroke-width="8" stroke-dasharray="0 16" stroke-linecap="round"/>
  <circle cx="150" cy="70" r="15" fill="none" stroke="green" stroke-width="4" stroke-dasharray="10" stroke-dashoffset="5"/>
</svg>''',
    "gradients": HEAD + '''width="200" height="140">
  <defs>
    <linearGradient id="a"><stop offset="0" stop-color="red"/><stop offset="0.5" stop-color="yellow"/><stop offset="1" stop-color="blue"/></linearGradient>
    <linearGradient id="b" href="#a" x1="0" y1="0" x2="0" y2="1" spreadMethod="reflect" gradientTransform="scale(1 0.5)"/>
    <linearGradient id="c" gradientUnits="userSpaceOnUse" x1="110" y1="0" x2="150" y2="0" spreadMethod="repeat">
      <stop offset="0" stop-color="#000"/><stop offset="1" stop-color="#fff"/></linearGradient>
    <radialGradient id="d" fx="0.3" fy="0.3"><stop offset="0" stop-color="white"/><stop offset="1" stop-color="purple" stop-opacity="0.3"/></radialGradient>
    <radialGradient id="e" gradientUnits="userSpaceOnUse" cx="160" cy="105" r="30" style="color: teal">
      <stop offset="0" style="stop-color: currentColor"/><stop offset="100%" stop-color="orange"/></radialGradient>
  </defs>
  <rect x="5" y="5" width="90" height="60" fill="url(#a)"/>
  <rect x="105" y="5" width="90" height="60" fill="url(#c)"/>
  <rect x="5" y="75" width="60" height="60" fill="url(#b)"/>
  <circle cx="100" cy="105" r="30" fill="url(#d)"/>
  <rect x="135" y="80" width="60" height="55" fill="url(#e)" stroke="url(#a)" stroke-width="4"/>
</svg>''',
    "groups": HEAD + '''width="180" height="140">
  <defs>
    <clipPath id="c1"><circle cx="45" cy="45" r="35"/></clipPath>
    <clipPath id="c2" clipPathUnits="objectBoundingBox"><rect x="0.25" y="0" width="0.5" height="1"/></clipPath>
    <mask id="m"><rect width="180" height="140" fill="white"/><circle cx="135" cy="45" r="20" fill="black"/>
      <rect x="95" y="70" width="80" height="10" fill="#808080"/></mask>
  </defs>
  <g clip-path="url(#c1)"><rect x="0" y="0" width="90" height="90" fill="olive"/><rect x="40" y="40" width="50" height="50" fill="maroon"/></g>
  <g mask="url(#m)"><rect x="95" y="5" width="80" height="80" fill="indigo"/></g>
  <g opacity="0.5"><rect x="10" y="95" width="60" height="40" fill="red"/><rect x="40" y="105" width="60" height="30" fill="blue"/></g>
  <ellipse cx="140" cy="115" rx="35" ry="20" fill="seagreen" clip-path="url(#c2)"/>
</svg>''',
    "use_css": HEAD + '''width="180" height="120">
  <style>
    .a { fill: #e63; stroke: #300; stroke-width: 2 }
    g .b { fill: rgba(0, 128, 255, 0.6) }
    #special { fill: lime !important }
    circle { stroke: black }
  </style>
  <defs>
    <symbol id="s" viewBox="0 0 10 10"><path d="M5 0 L10 10 L0 10 z"/></symbol>
    <rect id="r" width="30" height="20"/>
  </defs>
  <use href="#r" x="10" y="10" class="a"/>
  <use xlink:href="#r" x="50" y="10" fill="purple"/>
  <use href="#s" x="90" y="5" width="30" height="30" fill="darkcyan"/>
  <use href="#s" x="130" y="5" width="40" height="20" fill="goldenrod"/>
  <g><circle class="b" cx="40" cy="80" r="25"/><circle id="special" cx="100" cy="80" r="25" style="fill: red"/></g>
  <svg x="130" y="55" width="40" height="60" viewBox="0 0 20 20" preserveAspectRatio="xMidYMax meet"><rect width="20" height="20" fill="sienna"/></svg>
</svg>''',
    "units_image": HEAD + '''width="60mm" height="40mm" viewBox="0 0 120 80" preserveAspectRatio="none">
  <rect x="5%" y="5%" width="40%" height="40%" fill="slateblue"/>
  <rect x="55" y="5" width="1in" height="12pt" fill="coral"/>
  <image x="10" y="45" width="40" height="30" href="''' + png_data_uri() + '''" preserveAspectRatio="none"/>
  <image x="60" y="45" width="50" height="30" href="''' + png_data_uri() + '''"/>
  <g transform="translate(100 60) rotate(20) skewX(10) scale(1.2 0.8)"><rect x="-10" y="-8" width="20" height="16" fill="black" fill-opacity=".5"/></g>
</svg>''',
    "filters": HEAD + '''width="220" height="160">
  <defs>
    <filter id="blur1"><feGaussianBlur stdDeviation="1.2"/></filter>
    <filter id="blur6" x="-50%" y="-50%" width="200%" height="200%"><feGaussianBlur stdDeviation="6 3"/></filter>
    <filter id="shadow" x="-30%" y="-30%" width="160%" height="160%" color-interpolation-filters="sRGB">
      <feFlood flood-color="#000" flood-opacity="0.5" result="f"/>
      <feComposite in="f" in2="SourceAlpha" operator="in" result="c"/>
      <feGaussianBlur in="c" stdDeviation="3" result="b"/>
      <feOffset dx="4" dy="4" result="o"/>
      <feMerge><feMergeNode in="o"/><feMergeNode in="SourceGraphic"/></feMerge>
    </filter>
    <filter id="gray"><feColorMatrix type="saturate" values="0.2"/></filter>
    <filter id="hue"><feColorMatrix type="hueRotate" values="120"/></filter>
    <filter id="ct"><feComponentTransfer><feFuncA type="linear" slope="0.5"/><feFuncR type="table" tableValues="0 0.5 1"/></feComponentTransfer></filter>
    <filter id="mul"><feFlood flood-color="yellow" result="y"/><feBlend in="SourceGraphic" in2="y" mode="multiply"/></filter>
    <filter id="drop" primitiveUnits="objectBoundingBox" x="-20%" y="-20%" width="160%" height="160%">
      <feDropShadow dx="0.05" dy="0.08" stdDeviation="0.04" flood-color="navy" flood-opacity="0.6"/></filter>
  </defs>
  <rect x="10" y="10" width="40" height="30" fill="crimson" filter="url(#blur1)"/>
  <circle cx="95" cy="25" r="16" fill="royalblue" filter="url(#blur6)"/>
  <g filter="url(#shadow)"><rect x="140" y="8" width="60" height="35" rx="6" fill="#4b4"/><circle cx="150" cy="40" r="10" fill="orange"/></g>
  <g filter="url(#gray)"><rect x="10" y="60" width="30" height="30" fill="red"/><rect x="40" y="60" width="30" height="30" fill="lime"/></g>
  <rect x="85" y="60" width="40" height="30" fill="#e33" filter="url(#hue)"/>
  <rect x="140" y="60" width="60" height="30" fill="rgb(200,100,50)" filter="url(#ct)"/>
  <circle cx="35" cy="125" r="22" fill="#8af" filter="url(#mul)"/>
  <rect x="90" y="105" width="70" height="40" fill="white" stroke="#333" filter="url(#drop)"/>
</svg>''',
    "patterns_markers": HEAD + '''width="240" height="180">
  <defs>
    <pattern id="checks" width="16" height="16" patternUnits="userSpaceOnUse">
      <rect width="8" height="8" fill="#d33"/><rect x="8" y="8" width="8" height="8" fill="#33d"/>
    </pattern>
    <pattern id="dots" width="0.25" height="0.5" patternContentUnits="objectBoundingBox">
      <circle cx="0.125" cy="0.25" r="0.1" fill="#2a2"/>
    </pattern>
    <pattern id="stripes" width="10" height="10" patternUnits="userSpaceOnUse" patternTransform="rotate(30)" viewBox="0 0 2 2">
      <rect width="1" height="2" fill="#fa0"/>
    </pattern>
    <pattern id="ref" href="#checks" x="4" y="4"/>
    <marker id="arrow" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="6" markerHeight="6" orient="auto-start-reverse">
      <path d="M0 0 L10 5 L0 10 z" fill="#222"/>
    </marker>
    <marker id="dot" markerWidth="8" markerHeight="8" refX="4" refY="4" markerUnits="userSpaceOnUse">
      <circle cx="4" cy="4" r="3" fill="#c0c"/>
    </marker>
    <marker id="tri" markerWidth="4" markerHeight="4" refX="0" refY="2" orient="45">
      <path d="M0 0 L4 2 L0 4 z" fill="#0aa"/>
      <rect x="2" y="-6" width="8" height="8" fill="#f00"/>
    </marker>
  </defs>
  <rect x="6" y="6" width="70" height="50" fill="url(#checks)" stroke="#000"/>
  <ellipse cx="120" cy="31" rx="38" ry="25" fill="url(#dots)"/>
  <rect x="164" y="6" width="70" height="50" fill="url(#stripes)"/>
  <rect x="6" y="64" width="50" height="40" fill="url(#ref)"/>
  <rect x="64" y="64" width="50" height="40" fill="none" stroke="url(#checks)" stroke-width="8"/>
  <line x1="130" y1="70" x2="230" y2="100" stroke="#444" stroke-width="2" marker-start="url(#arrow)" marker-end="url(#arrow)"/>
  <polyline points="10,170 40,120 70,160 100,115" fill="none" stroke="#555" stroke-width="1.5" marker-start="url(#dot)" marker-mid="url(#dot)" marker-end="url(#arrow)"/>
  <path d="M120 165 C 140 110, 170 110, 190 160 S 220 170, 232 125" fill="none" stroke="#06c" stroke-width="2" marker-end="url(#arrow)" marker-mid="url(#tri)"/>
  <polygon points="140,120 160,140 140,150" fill="#eee" stroke="#000" style="marker: url(#dot)"/>
</svg>''',
    "filters2": HEAD + '''width="320" height="240">
  <defs>
    <filter id="turb" x="0" y="0" width="1" height="1"><feTurbulence type="turbulence" baseFrequency="0.05" numOctaves="2" seed="3"/></filter>
    <filter id="fract" x="0" y="0" width="1" height="1"><feTurbulence type="fractalNoise" baseFrequency="0.08 0.03" numOctaves="3" seed="7"/></filter>
    <filter id="erode"><feMorphology operator="erode" radius="2"/></filter>
    <filter id="dilate" x="-30%" y="-30%" width="160%" height="160%"><feMorphology operator="dilate" radius="3 1"/></filter>
    <filter id="edges"><feConvolveMatrix order="3" kernelMatrix="-1 -1 -1 -1 8 -1 -1 -1 -1" preserveAlpha="true"/></filter>
    <filter id="emboss"><feConvolveMatrix order="3" kernelMatrix="2 0 0 0 -1 0 0 0 -1" edgeMode="duplicate"/></filter>
    <filter id="disp" x="-0.15" y="-0.2" width="1.3" height="1.4">
      <feTurbulence baseFrequency="0.06" numOctaves="1" seed="2" result="n"/>
      <feDisplacementMap in="SourceGraphic" in2="n" scale="12" xChannelSelector="R" yChannelSelector="G"/>
    </filter>
    <filter id="tile" x="0" y="0" width="1" height="1">
      <feFlood flood-color="#36c" x="2" y="2" width="10" height="10" result="sq"/>
      <feComposite in="SourceGraphic" in2="sq" operator="in" x="0" y="0" width="14" height="14" result="cut"/>
      <feTile in="cut"/>
    </filter>
    <filter id="img" x="0" y="0" width="1" height="1"><feImage href="#star" x="0" y="0" width="60" height="60"/></filter>
    <filter id="diffuse" filterUnits="userSpaceOnUse" x="84" y="124" width="72" height="72"><feDiffuseLighting in="SourceAlpha" surfaceScale="4" diffuseConstant="1" lighting-color="white"><feDistantLight azimuth="45" elevation="40"/></feDiffuseLighting></filter>
    <filter id="spec" filterUnits="userSpaceOnUse" x="173" y="119" width="84" height="72"><feGaussianBlur in="SourceAlpha" stdDeviation="3" result="b"/>
      <feSpecularLighting in="b" surfaceScale="5" specularConstant="1" specularExponent="20" lighting-color="#fff" result="s"><fePointLight x="250" y="150" z="60"/></feSpecularLighting>
      <feComposite in="s" in2="SourceAlpha" operator="in"/></filter>
    <filter id="spot" filterUnits="userSpaceOnUse" x="196" y="186" width="118" height="52"><feDiffuseLighting in="SourceAlpha" surfaceScale="2" lighting-color="white"><feSpotLight x="200" y="170" z="80" pointsAtX="260" pointsAtY="210" pointsAtZ="0" specularExponent="2" limitingConeAngle="35"/></feDiffuseLighting></filter>
    <path id="star" d="M30 4 L37 23 L57 23 L41 35 L47 55 L30 43 L13 55 L19 35 L3 23 L23 23 Z" fill="#c33"/>
  </defs>
  <rect x="0" y="0" width="76" height="56" filter="url(#turb)"/>
  <rect x="80" y="0" width="76" height="56" filter="url(#fract)"/>
  <rect x="166" y="6" width="60" height="44" fill="#2a6" filter="url(#erode)"/>
  <rect x="246" y="12" width="50" height="30" fill="#a26" filter="url(#dilate)"/>
  <circle cx="34" cy="90" r="26" fill="#58c" stroke="#014" stroke-width="4" filter="url(#edges)"/>
  <circle cx="110" cy="90" r="26" fill="#c85" filter="url(#emboss)"/>
  <rect x="160" y="64" width="70" height="52" fill="#fb3" stroke="#630" stroke-width="6" filter="url(#disp)"/>
  <rect x="240" y="64" width="70" height="52" fill="#e44" filter="url(#tile)"/>
  <rect x="6" y="124" width="60" height="60" filter="url(#img)"/>
  <circle cx="120" cy="160" r="30" fill="#888" filter="url(#diffuse)"/>
  <rect x="180" y="125" width="70" height="60" rx="14" fill="#335" filter="url(#spec)"/>
  <rect x="200" y="190" width="110" height="46" fill="#000" filter="url(#spot)"/>
</svg>''',
    "text": HEAD + '''width="240" height="170" font-family="DejaVu Sans">
  <defs><linearGradient id="tg"><stop offset="0" stop-color="#c00"/><stop offset="1" stop-color="#00c"/></linearGradient></defs>
  <text x="8" y="22" font-size="18">Hello, World AVATAR</text>
  <text x="120" y="46" font-size="14" text-anchor="middle" fill="teal">Centered <tspan font-weight="bold" fill="crimson">bold</tspan> text</text>
  <text x="232" y="68" font-size="13" text-anchor="end" font-style="italic">right aligned italic</text>
  <text x="8" y="92" font-size="16" letter-spacing="2" text-decoration="underline">Spaced   out</text>
  <text y="118" font-size="20" font-family="Noto Serif"><tspan x="8">A</tspan><tspan x="30">B</tspan><tspan x="52">C</tspan><tspan x="74">D</tspan></text>
  <text x="110" y="118" style="font: bold 20px 'DejaVu Sans', sans-serif" fill="url(#tg)">Grad<tspan dx="6" dy="-6" font-size="0.6em">sup</tspan></text>
  <text x="8" y="150" font-size="26" fill="none" stroke="#333" stroke-width="1">Outline</text>
  <text x="130" y="150" font-size="12" font-family="Noto Sans">Noto Sans 0123</text>
</svg>''',
}


def check_colors():
    inc = open(os.path.join(ROOT, "core/src/svg/css_colors.inc")).read()
    for name, value in ImageColor.colormap.items():
        if f'{{"{name}", 0x{value[1:].upper()}u}}' not in inc:
            raise SystemExit(f"css_colors.inc: {name} missing or wrong")
    print(f"css_colors.inc matches Pillow ({len(ImageColor.colormap)} names)")


def main():
    check_colors()
    os.makedirs(OUT, exist_ok=True)
    tmp = tempfile.mkdtemp()

    def run(scale, sizes):
        """Renders every case with librsvg; sizes: {name: (w, h)} or None for the intrinsic size."""
        args, pngs = [], {}
        for name in CASES:
            path = os.path.join(OUT, name + ".svg")
            png = os.path.join(tmp, f"{name}.s{scale}.png")
            pngs[name] = png
            w, h = sizes[name] if sizes else (0, 0)
            args += ["-b", f'(let* ((img (car (file-svg-load RUN-NONINTERACTIVE "{path}" "x" 96 {w} {h} 0))) '
                           f'(d (car (gimp-image-merge-visible-layers img CLIP-TO-IMAGE)))) '
                           f'(file-png-save RUN-NONINTERACTIVE img d "{png}" "x" 0 9 0 0 0 0 0))']
        subprocess.run(["gimp", "-i", "-n", "-d", "-f"] + args + ["-b", "(gimp-quit 0)"], capture_output=True, timeout=900)
        return pngs

    for name, text in CASES.items():
        with open(os.path.join(OUT, name + ".svg"), "w") as fh:
            fh.write(text)
    first = run(1, None)
    sizes = {n: Image.open(p).size for n, p in first.items()}
    second = run(2, {n: (2 * w, 2 * h) for n, (w, h) in sizes.items()})
    jobs = [(n, 1, first[n]) for n in CASES] + [(n, 2, second[n]) for n in CASES]
    lines = []
    for name, scale, png in jobs:
        im = Image.open(png).convert("RGBA")
        with open(os.path.join(OUT, f"{name}.s{scale}.rgba"), "wb") as fh:
            fh.write(im.tobytes())
        if scale == 1:
            lines.append(f"{name}.svg {im.width} {im.height}")
        print(f"  {name} x{scale}: {im.width}x{im.height}")
    # the "shapes" case gzip-compressed (.svgz)
    import gzip
    with open(os.path.join(OUT, "shapes.svgz"), "wb") as fh:
        fh.write(gzip.compress(CASES["shapes"].encode(), mtime=0))
    with open(os.path.join(OUT, "manifest.txt"), "w") as fh:
        fh.write("\n".join(lines) + "\n")
    print("SVG fixtures written to", OUT)


if __name__ == "__main__":
    main()
