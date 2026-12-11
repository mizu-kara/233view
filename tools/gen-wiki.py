#!/usr/bin/env python3
# gen-wiki.py -- build the offline wiki/ shipped next to 233View.exe
#
# Content language is Simplified Chinese only (docs/09 §4.10 note). Static HTML,
# no scripts, no external fonts or CDNs, so the page renders fully offline.
import io
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'wiki')

FORMATS = [
    ('psd', 'PS', 'Photoshop 分层工程文件',
     '画布 + 若干个图层，每层可以是像素、文字、形状或智能对象。',
     'Adobe Photoshop 保存的主文件。',
     '能。本程序读的是 Photoshop 烘好的「合并图像」，所以 CMYK、调整层、混合模式的结果与在 PS 里看到的一致。',
     '图层没有合并过、又关掉了「最大兼容」的老文件，可能缺合并图像，这时只能显示内嵌缩略图。'),
    ('psb', 'PSB', '超大尺寸的 Photoshop 工程文件',
     '和 PSD 同一套结构，只是尺寸与体积上限更大（单边超过 30000 像素、文件超过 2 GB 时 PS 会强制用它）。',
     'Photoshop，处理大尺寸海报、印刷稿或 3D 贴图时自动产生。',
     '能，和 PSD 一样走合并图像。',
     '体积大，第一次打开会慢；低于 2 GB 的 PSB 有时打不开合并图像，会退化到内嵌缩略图。'),
    ('ai', 'AI', 'Illustrator 矢量工程文件',
     '矢量图形 + 画板。注意它本质上是 PDF 的一个方言。',
     'Adobe Illustrator。',
     '大多数能。带 PDF 兼容数据（保存时勾了「创建 PDF 兼容文件」）的直接读；没勾的会调用本机 Illustrator 转换一次并缓存。',
     '没勾兼容数据又没装 Illustrator 时打不开；多画板文件会把所有画板拼成一张总览，画板外还有内容时状态栏会提示。'),
    ('pdf', 'PDF', '排版与印刷的通用成品格式',
     '页面描述格式，文字与图元按固定版式排好，和字体、纸张尺寸绑定。',
     '几乎所有排版软件都能导出（InDesign、Word、浏览器打印…）。',
     '能，逐页翻。',
     '扫描版 PDF 里是图片而不是文字，放大后会糊；加密或带权限的 PDF 可能打不开。'),
    ('eps', 'EPS', '老式印刷用的矢量封装格式',
     'Encapsulated PostScript，把一段 PostScript 程序包成「一个图」。',
     'Illustrator、CorelDRAW、老式排版系统。',
     '能，走 PDFium 或内嵌预览图。',
     '没有内嵌预览的 EPS 需要解释 PostScript 才能显示，效果可能和印刷稿有出入；新项目已经很少用它。'),
    ('svg', 'SVG', '网页用的矢量图形',
     'XML 描述的矢量图，放大不糊，文字在源码里可以直接改。',
     'Illustrator、Figma、Inkscape、各种代码工具。',
     '能，走内置渲染器离屏出图。',
     '用了外部字体或外部图片引用的 SVG，可能在别的机器上显示不全；滤镜与动画效果支持有限。'),
    ('ase', 'ASE', '色板文件',
     '不是图片，是一组颜色（含 RGB/CMYK/专色的色值）。',
     'Photoshop、Illustrator 的「色板」导出。',
     '不能。它没有画面，只能被设计软件导入。',
     '双击没反应是正常的；要看内容请在 PS/AI 里导入色板。'),
    ('sai', 'SAI', 'PaintTool SAI 的工程文件',
     '分层位图工程，二次元线稿与上色常用。',
     'PaintTool SAI / SAI2。',
     '本版还不支持，只显示格式图标。',
     '需要转成 PSD 才能看；转换时注意图层混合模式可能丢。'),
    ('fbx', 'FBX', '3D 模型交换格式',
     '网格 + 骨骼 + 动画的容器，不是二维图。',
     'Blender、Maya、3ds Max、Unity、Unreal。',
     '本版只做格式识别与图标，不出 3D 预览。',
     '体积大、贴图常丢；「缺贴图」不等于文件坏了。'),
]

STYLE = """
:root { color-scheme: dark light; }
body { margin:0; padding:40px 24px 64px; background:#1E1E20; color:#E8E8EA;
  font:14px/1.7 "Segoe UI Variable Text","Segoe UI","Microsoft YaHei UI",sans-serif; }
main { max-width:760px; margin:0 auto; }
h1 { font-size:26px; margin:0 0 4px; font-weight:600; }
.sub { color:#A0A0A8; font-size:13px; margin:0 0 28px; }
a { color:#4FA8F0; text-decoration:none; }
a:hover { text-decoration:underline; }
.cards { display:grid; grid-template-columns:1fr 1fr; gap:10px; margin:0 0 28px; }
.card { display:flex; gap:10px; align-items:flex-start; padding:12px; border-radius:6px; background:#26262A; }
.card:hover { background:#303036; }
.badge { width:28px; height:28px; border-radius:6px; display:grid; place-items:center;
  font-size:10px; font-weight:600; box-shadow:inset 0 0 0 1px rgba(255,255,255,.22); flex:0 0 28px; }
.badge span { transform:translateY(.5px); }
.card b { display:block; font-size:13px; font-weight:600; }
.card i { font-style:normal; color:#A0A0A8; font-size:12px; }
section { background:#26262A; border-radius:6px; padding:20px; margin:0 0 14px; }
section h2 { font-size:15px; margin:0 0 10px; }
dt { color:#A0A0A8; font-size:12px; margin-top:12px; }
dd { margin:2px 0 0; }
code { font-family:"Cascadia Mono",Consolas,monospace; font-size:12px; background:#1A1A1C;
  padding:1px 5px; border-radius:4px; }
.note { color:#A0A0A8; font-size:12px; }
.back { display:inline-block; margin-bottom:18px; font-size:12px; }
"""

BADGE = {
    'PS': ('#0B1B2B', '#3FA9F5'), 'PSB': ('#0B1B2B', '#3FA9F5'), 'AI': ('#2E1A00', '#FF9A00'),
    'PDF': ('#B30B00', '#FFFFFF'), 'EPS': ('#3A3A3A', '#D8D8D8'), 'SVG': ('#8A4200', '#FFCE7A'),
    'ASE': ('#2A1B3D', '#C79BFF'), 'SAI': ('#10233D', '#6FB8FF'), 'FBX': ('#00313D', '#4FD1E0'),
}


def head(title, extra=''):
    return ('<!DOCTYPE html><html lang="zh-CN"><head><meta charset="utf-8">'
            '<meta name="viewport" content="width=device-width,initial-scale=1">'
            f'<title>{title} · 233VIEW 图片百科</title><style>{STYLE}</style></head><body><main>')


def badge(tag):
    bg, fg = BADGE[tag]
    return f'<span class="badge" style="background:{bg};color:{fg}"><span>{tag}</span></span>'


def index():
    cards = ''.join(
        f'<a class="card" href="{ext}.html">{badge(tag)}'
        f'<span><b>{name}</b><i>{short}</i></span></a>'
        for ext, tag, name, short, *_ in [(f[0], f[1], f[2], f[4]) for f in FORMATS])
    body = ('<h1>图片百科</h1>'
            '<p class="sub">离线速查：这些格式是干什么的、谁在产生、能不能直接打开、常见的坑。</p>'
            f'<div class="cards">{cards}</div>'
            '<section><h2>看图的通用常识</h2>'
            '<dl><dt>为什么同一个文件，别的软件颜色不一样？</dt>'
            '<dd>多数是色彩配置（ICC）不同。233VIEW 走 Photoshop 烘好的合并图像，PSD / AI 的颜色更接近 PS。</dd>'
            '<dt>为什么有的文件只能看到缩略图？</dt>'
            '<dd>文件里没有合并图像，只能退回内嵌的缩略图。侧栏会写明「无合并图像」。</dd>'
            '<dt>为什么 .ai 第一次打开很慢？</dt>'
            '<dd>它没有 PDF 兼容数据，需要调一次 Illustrator 转换并缓存，之后就快了。</dd>'
            '</dl></section>'
            '<p class="note">本百科随程序离线附带，不联网。内容目前只有简体中文。</p>')
    return head('图片百科') + body + '</main></body></html>'


def page(ext, tag, name, what, who, can_open, pitfalls):
    body = (f'<a class="back" href="index.html">← 返回百科</a>'
            f'<h1 style="display:flex;align-items:center;gap:12px">{badge(tag)}{name}</h1>'
            f'<p class="sub">.{ext}</p>'
            f'<section><h2>是什么</h2><p>{what}</p></section>'
            f'<section><h2>谁在产生它</h2><p>{who}</p></section>'
            f'<section><h2>能不能直接打开</h2><p>{can_open}</p></section>'
            f'<section><h2>常见的坑</h2><p>{pitfalls}</p></section>'
            '<p class="note">内容目前只有简体中文；界面语言在 设置 → 通用 里切换。</p>')
    return head(name) + body + '</main></body></html>'


def main():
    os.makedirs(OUT, exist_ok=True)
    with io.open(os.path.join(OUT, 'index.html'), 'w', encoding='utf-8', newline='\n') as f:
        f.write(index())
    for ext, tag, name, what, who, can_open, pitfalls in FORMATS:
        with io.open(os.path.join(OUT, ext + '.html'), 'w', encoding='utf-8', newline='\n') as f:
            f.write(page(ext, tag, name, what, who, can_open, pitfalls))
    print('wiki: %d pages + index' % len(FORMATS))


if __name__ == '__main__':
    main()
