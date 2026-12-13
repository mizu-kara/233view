// icons.cpp — 图标加载与着色
#include "icons.h"

#include <QPainter>
#include <QSvgRenderer>

namespace v233 {
namespace ui {
namespace {

constexpr int kMaxCache = 256;

// 把 SVG 渲染成指定边长的 pixmap（按设备像素比放大，避免高分屏发虚）
QPixmap RenderSvg(const QString& path, int size, bool useExportSize = false) {
    QSvgRenderer renderer(path);
    if (!renderer.isValid()) return QPixmap();

    const qreal dpr = 2.0;  // 固定 2 倍绘制，交给布局缩放，边缘更干净
    QPixmap pm(QSize(size, size) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);

    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const QSizeF canvas(size, size);
    QSizeF artwork = canvas;
    if (useExportSize && !renderer.defaultSize().isEmpty()) {
        artwork = renderer.defaultSize();
        if (artwork.width() > size || artwork.height() > size)
            artwork.scale(canvas, Qt::KeepAspectRatio);
    }
    const QRectF bounds(QPointF((canvas.width() - artwork.width()) / 2,
                                (canvas.height() - artwork.height()) / 2), artwork);
    renderer.render(&p, bounds);
    p.end();
    return pm;
}

}  // namespace

// 渲染 + 按主题色重新着色
static QPixmap Tinted(const QString& resPath, int size, uint32_t color) {
    QPixmap pm = RenderSvg(resPath, size, true);
    if (pm.isNull()) return pm;
    QPainter p(&pm);
    p.setCompositionMode(QPainter::CompositionMode_SourceIn);
    p.fillRect(pm.rect(), QColor(static_cast<int>((color >> 16) & 0xFF),
                                 static_cast<int>((color >> 8) & 0xFF),
                                 static_cast<int>(color & 0xFF),
                                 static_cast<int>((color >> 24) & 0xFF)));
    p.end();
    return pm;
}


QPixmap ToolbarPixmap(const QString& name, int size, uint32_t color) {
    return Tinted(QStringLiteral(":/icons/toolbar/%1.svg").arg(name), size, color);
}

QIcon ToolbarIcon(const QString& name, int size, uint32_t color) {
    return QIcon(ToolbarPixmap(name, size, color));
}

QPixmap SettingsNavPixmap(const QString& name, int size, uint32_t color) {
    return Tinted(QStringLiteral(":/icons/settings/%1.svg").arg(name), size, color);
}

QPixmap FormatPixmap(const QString& ext, int size) {
    return RenderSvg(QStringLiteral(":/icons/files/%1.svg").arg(ext.toLower()), size);
}

QPixmap AppPixmap(int size) {
    // 优先用打包进 exe 的 ICO（多尺寸、清晰），退回 SVG
    QPixmap pm = RenderSvg(QStringLiteral(":/icons/app/233view.svg"), size);
    if (!pm.isNull()) return pm;
    return QPixmap(QStringLiteral(":/app.ico")).scaled(size, size, Qt::KeepAspectRatio,
                                                      Qt::SmoothTransformation);
}

}  // namespace ui
}  // namespace v233
