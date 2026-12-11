// wiki.h — 图片百科（离线）
//
// V1 的百科内容是随包的静态 HTML：<exe目录>\wiki\index.html。
// 目录可整体替换，不联网（docs/05 版本不变项）。
// 将来接在线图片百科时，只在这里把 index 的基址换掉，界面不动。
#pragma once

#include <QString>

namespace v233 {
namespace wiki {

// 解析到的 wiki 目录；找不到返回空
QString Dir();
QString IndexFile();
bool Available();

bool OpenIndex();
bool OpenPage(const QString& extLowerNoDot);  // "psd" / "ai" …
bool OpenFolder();

}  // namespace wiki
}  // namespace v233
