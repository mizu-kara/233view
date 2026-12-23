// image_loader.h — 统一加载入口：PSD/PSB 走自研解码器，其余走 Qt
#pragma once

#include <QImage>
#include <QString>

struct ImageMeta {
    QString formatName;   // "PSD" / "PSB" / "PDF" / "AI" / "PNG" ...
    QString colorMode;    // "RGB" / "CMYK" ...
    int bitDepth = 0;
    int channels = 0;
    int layerCount = 0;
    int pageCount = 1;    // 多页文档（PDF / AI 多画板）
    int pageIndex = 0;    // -1 表示"全部画板拼合"总览
    bool isArtboardOverview = false;
    bool hasAlpha = false;
    bool usedIcc = false;
    qint64 loadMs = 0;
    QString note;         // 降级/告警说明
};

// 读取任意支持的图片。pageIndex=-1 打开默认视图，0 起为明确页号。
// targetLongest > 0 时按该长边解码（胶片条缩略图用），0 = 原始分辨率。
bool LoadImageFile(const QString& path, int pageIndex, QImage& image, ImageMeta& meta,
                   QString& error, uint32_t targetLongest = 0);
