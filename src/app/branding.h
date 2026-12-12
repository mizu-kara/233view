// branding.h — 分发品牌配置（关于页 / 更新入口 / wiki 基址）
//
// 单一真相分层（docs/13 §1）：
//   运行层：233View.exe 旁的 branding.ini（分发前手改）  >  编译层：version.h（CMake 替换，兜底）
// exe 右键属性的 VERSIONINFO 属于编译层唯一真相（resources/version.rc.in），
// 运行时改不了——要连 exe 属性一起改就得重编。
//
// 纪律：
//   1. 文件可选：缺失 / 解析失败 / 键为空 → 全部回退编译默认值
//   2. 只读，永不写回；这不是用户设置（不进 settings.ini），是分发者配置
//   3. 解析失败记 WARN，键覆盖记 INFO（tag=branding）
#pragma once

#include <QString>

namespace v233 {
namespace branding {

struct Info {
    // [about] —— 空值 = 用编译默认
    QString productName;   // 界面显示名（默认 "233VIEW"）
    QString author;        // 作者（默认 OUTMAN_2026）
    QString email;         // 预留：关于页 2026-12-12 起不再显示邮箱；键保留不展示
    QString copyright;     // 版权一行（默认 © 年份 作者）
    QString licenseLine;   // 自有代码授权说明；空 = 关于页显示默认 MIT
    QString releasesUrl;   // 「获取新版本」按钮打开的地址（默认 GitHub Releases latest）
    QString homepage;      // 预留：V1.2 更新方案落地后进 UI
    QString feedback;      // 预留：同上
    QString footnote;      // 关于页页脚附加行；空 = 不附加

    // [update] —— V1.2 生效，先占位（docs/13 §3）
    QString updateUrl;     // 空 = 不显示更新入口
    QString updateChannel; // stable / beta

    // [wiki] —— 07 §4.5 预留的读取点，本版接通
    QString wikiBaseUrl;   // 空 = 用本地 wiki\；非空 = WK-* 打开 base_url + /<ext>.html
};

// 进程内缓存；首次调用读 applicationDirPath()/branding.ini
const Info& Get();

}  // namespace branding
}  // namespace v233
