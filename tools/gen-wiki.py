#!/usr/bin/env python3
# gen-wiki.py -- build the offline wiki/ shipped next to 233View.exe
#
# 内容唯一来源是 wiki-src/wiki.json（本脚本只管模板与生成）。
# 改内容 = 改 json -> 跑本脚本 -> wiki/ 重新生成 -> build.ps1 会拷进 dist。
# 输出额外带 wiki/version.json（content_version + 生成时间），
# 供未来「wiki 包独立更新」比对版本用（docs/13 §2 / §3）。
# Static HTML, no scripts, no external fonts or CDNs -- renders fully offline.
# Content language is Simplified Chinese only (docs/09 §4.10 note).
from html import escape as e
import datetime
import io
import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, 'wiki-src', 'wiki.json')
OUT = os.path.join(ROOT, 'wiki')

STYLE = """
:root{color-scheme:light;--ink:#202126;--muted:#59606e;--edge:#dddfe5;--card:#fff;--paper:#f5f5f2;--sun:#ffe209}
*{box-sizing:border-box}html{scroll-padding-top:24px}body{margin:0;background:var(--paper);color:var(--ink);font:16px/1.85 "Segoe UI","Microsoft YaHei UI",sans-serif;overflow-wrap:anywhere}
main{max-width:1016px;padding:0 32px;margin:auto}header,footer,nav,.brand,.card,.row{display:flex;align-items:center;gap:14px}header,footer{justify-content:space-between;padding:22px 0;flex-wrap:wrap}footer{margin-top:44px;border-top:1px solid var(--edge);font-size:13px;color:var(--muted)}
a{color:inherit;text-underline-offset:4px}a:hover{text-decoration-thickness:2px}a:focus-visible,summary:focus-visible{outline:3px solid #3383e4;outline-offset:3px}
.brand{text-decoration:none;letter-spacing:.03em;font-size:15px;font-weight:700;gap:9px}.mark{background:#17181d;color:var(--sun);border-radius:9px;font-size:23px;line-height:34px;text-align:center;width:34px}
nav{flex-wrap:wrap;font-size:14px;gap:18px}nav a{text-decoration:none}nav a:hover{text-decoration:underline}
.hero{border-radius:20px;padding:36px 40px;background:#222329;color:#fff}h1,h2,h3,p{margin:0}h1{font-size:clamp(25px,4vw,36px);line-height:1.5;letter-spacing:.015em;margin:10px 0}
.hero p{max-width:44em;color:#dcdee5}.tag{background:var(--sun);color:#1d1e24;padding:4px 10px;border-radius:5px;font-size:14px;font-weight:700}
section{margin-top:38px}h2{font-size:23px;margin-bottom:13px;line-height:1.45}h3{font-size:17px}
.grid{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:12px}
.card,.list,details,aside{background:var(--card);border:1px solid var(--edge);border-radius:14px}
.card{text-decoration:none;padding:17px 15px;font-size:14px;line-height:1.55;align-items:flex-start}
.card:hover{border-color:#aaa266;box-shadow:0 4px 16px #1516200c}.card b{display:block;font-size:16px}.card small{color:var(--muted);display:block;font-size:13px;margin-top:5px}
.badge{display:inline-grid;place-items:center;min-width:46px;height:46px;border-radius:11px;font:bold 15px "Segoe UI",sans-serif}
ol{list-style:none;padding:0;margin:0;counter-reset:steps}li{display:flex;align-items:flex-start;gap:18px;padding:18px 24px;counter-increment:steps}li+li{border-top:1px solid var(--edge)}
li:before{content:counter(steps);background:var(--sun);color:#19191b;min-width:29px;line-height:29px;text-align:center;border-radius:50%;font-size:15px;font-weight:700}li p{color:var(--muted);margin-top:3px}
details{padding:13px 22px;margin-bottom:10px}summary{cursor:pointer;font-weight:600}details p{color:var(--muted);padding:9px 0 5px}
aside{padding:20px 24px;border-left:5px solid var(--sun);margin-top:20px}aside p{margin-top:6px;user-select:all}
@media(max-width:850px){.grid{grid-template-columns:repeat(2,minmax(0,1fr))}}
@media(max-width:600px){main{padding:0 16px}.hero{padding:24px}.grid{grid-template-columns:1fr}li{padding:16px;gap:12px}nav{gap:12px}section{margin-top:28px}.row{align-items:flex-start;flex-wrap:wrap}}
@media(prefers-color-scheme:dark){:root{color-scheme:dark;--ink:#f4f4f4;--muted:#c2c5cd;--paper:#191a1e;--edge:#41434b;--card:#25262c}.hero{background:#101114}}
@media print{header,footer,nav{display:none}body{background:white;color:black}.hero{background:white;color:black;padding:0}.hero p,li p,details p{color:black}li,aside,details{break-inside:avoid}details>p{display:block}}
"""

BADGE = {
    'PS': ('#0B1B2B', '#3FA9F5'), 'PSB': ('#0B1B2B', '#3FA9F5'), 'AI': ('#2E1A00', '#FF9A00'),
    'PDF': ('#B30B00', '#FFFFFF'), 'EPS': ('#3A3A3A', '#D8D8D8'), 'SVG': ('#8A4200', '#FFCE7A'),
    'ASE': ('#2A1B3D', '#C79BFF'), 'SAI': ('#10233D', '#6FB8FF'), 'FBX': ('#00313D', '#4FD1E0'),
}

REQUIRED_PAGE_FIELDS = ('ext', 'tag', 'name', 'what', 'can_open', 'steps', 'check', 'problems', 'message')


def load():
    with io.open(SRC, 'r', encoding='utf-8') as f:
        data = json.load(f)
    for field in ('content_version', 'index', 'page_note', 'formats'):
        if field not in data:
            sys.exit('wiki-src/wiki.json: missing field "%s"' % field)
    seen = set()
    for fmt in data['formats']:
        for field in REQUIRED_PAGE_FIELDS:
            if field not in fmt:
                sys.exit('wiki-src/wiki.json: format missing field "%s": %r' % (field, fmt))
        if fmt['tag'] not in BADGE:
            sys.exit('wiki-src/wiki.json: tag %r has no badge color' % fmt['tag'])
        if fmt['ext'] in seen:
            sys.exit('wiki-src/wiki.json: duplicate ext %r' % fmt['ext'])
        seen.add(fmt['ext'])
    return data


def layout(title, content, note):
    return f"""<!DOCTYPE html>
<html lang="zh-CN"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>{e(title)} · 233VIEW 图片百科</title><style>{STYLE}</style></head>
<body><main id="top">
<header><a class="brand" href="index.html"><span class="mark" aria-hidden="true">✦</span>233VIEW　图片百科</a>
<nav><a href="index.html#start">第一次看图</a><a href="index.html#formats">按格式找</a><a href="index.html#check">交付检查</a><a href="index.html#faq">常见问题</a></nav></header>
{content}
<footer>{e(note)}<a href="#top">回到顶部 ↑</a></footer>
</main></body></html>
"""


def badge(tag):
    bg, fg = BADGE[tag]
    return f'<span class="badge" style="background:{bg};color:{fg}">{e(tag)}</span>'


def steps(items):
    rows = []
    for item in items:
        if isinstance(item, list):
            title, text = item
            rows.append(f'<li><div><h3>{e(title)}</h3><p>{e(text)}</p></div></li>')
        else:
            rows.append(f'<li><div>{e(item)}</div></li>')
    return '<ol class="list">' + '\n'.join(rows) + '</ol>'


def faq(items):
    return '\n'.join(f'<details><summary>{e(q)}</summary><p>{e(a)}</p></details>' for q, a in items)


def example(text):
    return f'<aside><h3>发给设计同事的话 · 选中下文，按 Ctrl+C 复制</h3><p>{e(text)}</p></aside>'


def index(data):
    idx = data['index']
    cards = '\n'.join(
        f'<a class="card" href="{e(f["ext"])}.html">{badge(f["tag"])}'
        f'<span><b>.{e(f["ext"])}　{e(f["name"])}</b><small>{e(f["can_open"])}</small></span></a>'
        for f in data['formats'])
    body = f"""<div class="hero"><span class="tag">看稿入门</span><h1>{e(idx['title'])}</h1><p>{e(idx['sub'])}</p></div>
<section id="start"><h2>先跟着做一遍</h2>{steps(idx['start'])}</section>
<section id="formats"><h2>按文件名末尾的后缀找教程</h2><div class="grid">{cards}</div></section>
<section id="check"><h2>发出去之前，再核对四件事</h2>{steps(idx['checks'])}{example(idx['example'])}</section>
<section id="faq"><h2>{e(idx['faq_title'])}</h2>{faq((q['q'], q['a']) for q in idx['faq'])}</section>"""
    return layout(idx['title'], body, idx['note'])


def page(data, fmt):
    body = f"""<div class="hero"><div class="row">{badge(fmt['tag'])}<span class="tag">{e(fmt['can_open'])}</span></div>
<h1>.{e(fmt['ext'])}　{e(fmt['name'])}</h1><p>{e(fmt['what'])}</p></div>
<section><h2>一步一步做</h2>{steps(fmt['steps'])}</section>
<section><h2>遇到问题，点开对应的一项</h2>{faq(fmt['problems'])}</section>
<section><h2>完成前确认</h2><p>{e(fmt['check'])}</p>{example(fmt['message'])}</section>
<section><nav><a href="index.html#formats">← 查其他格式</a><a href="index.html#check">发布前检查 →</a></nav></section>"""
    return layout(fmt['name'], body, data['page_note'])


def main():
    data = load()
    os.makedirs(OUT, exist_ok=True)
    with io.open(os.path.join(OUT, 'index.html'), 'w', encoding='utf-8', newline='\n') as f:
        f.write(index(data))
    for fmt in data['formats']:
        with io.open(os.path.join(OUT, fmt['ext'] + '.html'), 'w', encoding='utf-8',
                     newline='\n') as f:
            f.write(page(data, fmt))
    stamp = {
        'content_version': data['content_version'],
        'generated': datetime.date.today().isoformat(),
    }
    with io.open(os.path.join(OUT, 'version.json'), 'w', encoding='utf-8', newline='\n') as f:
        json.dump(stamp, f, ensure_ascii=False, indent=2)
        f.write('\n')
    print('wiki: %d pages + index (content_version=%d)' % (len(data['formats']),
                                                           data['content_version']))


if __name__ == '__main__':
    main()
