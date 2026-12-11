// i18n.h — 五语言文案（简 / 繁 / 日 / 英 / 意）
//
// 译文不在代码里手写：src/app/i18n_table.inc 由 tools/gen-i18n.py 从
// docs/09-多语言与文案对照.md 生成，代码只按行 id 取串（W-1 / LANG-1d / CA-5d …）。
// 这样文档和界面不会各说各话：id 改了，取不到就立刻暴露。
//
// 用法：
//   lbl->setText(v233::i18n::T("DF-1"));          // 有 id 的正式文案
//   lbl->setText(v233::i18n::S(QStringLiteral("…")));  // 临时措辞，按中文原文回退
#pragma once

#include <QString>

#include "settings_data.h"

namespace v233 {
namespace i18n {

// 取当前生效语言（Follow 已解析成具体语言）
cfg::Lang Current();

// 把 Follow 解析成具体语言：系统 UI 语言 → 不支持则 English
cfg::Lang DetectSystem();

void Set(cfg::Lang lang);

// 各语言的自称，用于语言下拉（永远用该语言自己写）
QString NativeName(cfg::Lang lang);

// 按行 id 取文案；id 不存在时返回 "‹id›" 便于一眼看出漏配
QString T(const char* id);

// 按中文原文取文案；找不到对应行时原样返回中文
QString S(const QString& zhHans);

}  // namespace i18n
}  // namespace v233
