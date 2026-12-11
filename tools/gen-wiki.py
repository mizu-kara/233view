#!/usr/bin/env python3
# gen-wiki.py -- build the offline wiki/ shipped next to 233View.exe
#
# 内容唯一来源是 wiki-src/wiki.json（本脚本只管模板与生成）。
# 改内容 = 改 json -> 跑本脚本 -> wiki/ 重新生成 -> build.ps1 会拷进 dist。
# 输出额外带 wiki/version.json（content_version + 生成时间），
# 供未来「wiki 包独立更新」比对版本用（docs/13 §2 / §3）。
# Static HTML, no scripts, no external fonts or CDNs -- renders fully offline.
# Content language is Simplified Chinese only (docs/09 §4.10 note).
import datetime
import io
import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, 'wiki-src', 'wiki.json')
OUT = os.path.join(ROOT, 'wiki')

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

REQUIRED_PAGE_FIELDS = ('ext', 'tag', 'name', 'what', 'who', 'can_open', 'pitfalls')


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


def head(title):
    return ('<!DOCTYPE html><html lang="zh-CN"><head><meta charset="utf-8">'
            '<meta name="viewport" content="width=device-width,initial-scale=1">'
            f'<title>{title} · 233VIEW 图片百科</title><style>{STYLE}</style></head><body><main>')


def badge(tag):
    bg, fg = BADGE[tag]
    return f'<span class="badge" style="background:{bg};color:{fg}"><span>{tag}</span></span>'


def index(data):
    idx = data['index']
    cards = ''.join(
        f'<a class="card" href="{f["ext"]}.html">{badge(f["tag"])}'
        f'<span><b>{f["name"]}</b><i>{f["who"]}</i></span></a>'
        for f in data['formats'])
    faq = ''.join(f'<dt>{item["q"]}</dt><dd>{item["a"]}</dd>' for item in idx['faq'])
    body = (f'<h1>{idx["title"]}</h1>'
            f'<p class="sub">{idx["sub"]}</p>'
            f'<div class="cards">{cards}</div>'
            f'<section><h2>{idx["faq_title"]}</h2><dl>{faq}</dl></section>'
            f'<p class="note">{idx["note"]}</p>')
    return head(idx['title']) + body + '</main></body></html>'


def page(data, fmt):
    body = (f'<a class="back" href="index.html">← 返回百科</a>'
            f'<h1 style="display:flex;align-items:center;gap:12px">{badge(fmt["tag"])}{fmt["name"]}</h1>'
            f'<p class="sub">.{fmt["ext"]}</p>'
            f'<section><h2>是什么</h2><p>{fmt["what"]}</p></section>'
            f'<section><h2>谁在产生它</h2><p>{fmt["who"]}</p></section>'
            f'<section><h2>能不能直接打开</h2><p>{fmt["can_open"]}</p></section>'
            f'<section><h2>常见的坑</h2><p>{fmt["pitfalls"]}</p></section>'
            f'<p class="note">{data["page_note"]}</p>')
    return head(fmt['name']) + body + '</main></body></html>'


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
