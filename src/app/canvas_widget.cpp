// canvas_widget.cpp
#include "canvas_widget.h"

#include "ui/theme.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <cmath>

#include <QPainter>
#include <QWheelEvent>

#include <algorithm>

namespace {
constexpr double kMinScale = 0.02;
constexpr double kMaxScale = 64.0;
}

CanvasWidget::CanvasWidget(QWidget* parent) : QWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAttribute(Qt::WA_OpaquePaintEvent, false);
    setAutoFillBackground(false);
}

void CanvasWidget::set3DMode(bool on) {
    is3d_ = on;
    if (on) {
        fitMode_ = true;
        rotation_ = 0;
        setCursor(Qt::OpenHandCursor);
    } else {
        setCursor(Qt::ArrowCursor);
    }
}

void CanvasWidget::setImage(const QImage& image) {
    rotation_ = 0;
    image_ = image;
    fitMode_ = true;
    fitToWindow();
    update();
}

void CanvasWidget::updateFrame(const QImage& frame) {
    if (frame.isNull()) return;
    image_ = frame;
    // 不碰 scale_ / offset_ / fitMode_：动画每帧都重新适应窗口会看起来在抖
    update();
}

QRectF CanvasWidget::imageRect() const {
    return QRectF(offset_, QSizeF(image_.width() * scale_, image_.height() * scale_));
}

void CanvasWidget::fitToWindow() {
    if (image_.isNull() || width() <= 0 || height() <= 0) return;
    const double sx = static_cast<double>(width()) / image_.width();
    const double sy = static_cast<double>(height()) / image_.height();
    // 小图不放大：把 200×150 的图撑满 1000px 画布只会让它看起来糊。
    // 大图仍然缩小到适应窗口（fit），所以这里只钳上限。
    const double fit = std::min(sx, sy);
    scale_ = std::clamp(std::min(fit, 1.0), kMinScale, kMaxScale);
    // 居中
    offset_ = QPointF((width() - image_.width() * scale_) / 2.0,
                      (height() - image_.height() * scale_) / 2.0);
    fitMode_ = true;
    emit scaleChanged(scale_);
    update();
}

void CanvasWidget::zoomToActual() {
    if (image_.isNull()) return;
    setScaleAnchored(1.0, QPointF(width() / 2.0, height() / 2.0));
    fitMode_ = false;
}

void CanvasWidget::zoomIn() {
    setScaleAnchored(scale_ * 1.25, QPointF(width() / 2.0, height() / 2.0));
}

void CanvasWidget::zoomOut() {
    setScaleAnchored(scale_ / 1.25, QPointF(width() / 2.0, height() / 2.0));
}

// 直接旋转像素数据：比在绘制里叠加变换简单，也避免锚点换算出错。
// 大图旋转是毫秒级的一次性操作，按键触发完全可接受。
void CanvasWidget::rotateBy(int degrees) {
    if (image_.isNull()) return;
    rotation_ = (rotation_ + degrees) % 360;
    if (rotation_ < 0) rotation_ += 360;

    QTransform t;
    t.rotate(degrees);
    image_ = image_.transformed(t, Qt::FastTransformation);
    fitToWindow();
}

void CanvasWidget::setScaleAnchored(double newScale, const QPointF& anchor) {
    if (image_.isNull()) return;
    newScale = std::clamp(newScale, kMinScale, kMaxScale);
    // 让 anchor 处对应的图片坐标在缩放前后保持不动
    const QPointF imagePoint((anchor.x() - offset_.x()) / scale_, (anchor.y() - offset_.y()) / scale_);
    scale_ = newScale;
    offset_ = QPointF(anchor.x() - imagePoint.x() * scale_, anchor.y() - imagePoint.y() * scale_);
    fitMode_ = false;
    clampOffset();
    emit scaleChanged(scale_);
    update();
}

void CanvasWidget::clampOffset() {
    if (image_.isNull()) return;
    const double w = image_.width() * scale_;
    const double h = image_.height() * scale_;
    // 图片小于视口时居中，大于视口时不允许拖出空白
    if (w <= width()) {
        offset_.setX((width() - w) / 2.0);
    } else {
        offset_.setX(std::clamp(offset_.x(), static_cast<double>(width()) - w, 0.0));
    }
    if (h <= height()) {
        offset_.setY((height() - h) / 2.0);
    } else {
        offset_.setY(std::clamp(offset_.y(), static_cast<double>(height()) - h, 0.0));
    }
}

void CanvasWidget::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.fillRect(rect(), v233::ui::C(v233::ui::Current().bg_canvas));

    if (image_.isNull()) {
        painter.setPen(v233::ui::C(v233::ui::Current().text_tertiary));
        painter.drawText(rect(), Qt::AlignCenter,
                         tr("把图片拖到这里，或从命令行传入文件路径"));
        return;
    }

    const QRectF target = imageRect();

    // 透明区域棋盘格
    if (image_.hasAlphaChannel()) {
        const int cell = 12;
        const QRect vis = target.intersected(QRectF(rect())).toRect();
        const QColor c1 = v233::ui::C(v233::ui::Current().canvas_checker_a);
    const QColor c2 = v233::ui::C(v233::ui::Current().canvas_checker_b);
        painter.save();
        painter.setClipRect(vis);
        for (int y = vis.top(); y < vis.bottom() + cell; y += cell) {
            for (int x = vis.left(); x < vis.right() + cell; x += cell) {
                const bool odd = ((x / cell) + (y / cell)) & 1;
                painter.fillRect(QRect(x, y, cell, cell), odd ? c2 : c1);
            }
        }
        painter.restore();
    }

    painter.setRenderHint(QPainter::SmoothPixmapTransform, scale_ < 1.0);
    painter.drawImage(target, image_);

    // 100% 以下也画一个细边框，便于看清画布边界
    if (scale_ < 1.0) {
        painter.setPen(QPen(v233::ui::C(v233::ui::Current().canvas_frame_border), 1));
        painter.drawRect(target.adjusted(-0.5, -0.5, 0.5, 0.5));
    }

    // ---- 3D 模式：左下角的模式按钮（自绘，见头文件里的说明）----
    if (!shadeLabel_.isEmpty()) {
        const auto& th = v233::ui::Current();
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QFont f = painter.font();
        QFontMetrics fm(f);
        const int textW = fm.horizontalAdvance(shadeLabel_);
        const int w = qMax(58, textW + 26);
        const int hgt = 26;
        shadeRect_ = QRect(12, height() - hgt - 12, w, hgt);

        painter.setPen(QPen(v233::ui::C(th.border_strong), 1));
        painter.setBrush(v233::ui::C(shadeHover_ ? th.bg_hover : th.bg_raised));
        painter.drawRoundedRect(QRectF(shadeRect_), 6, 6);
        painter.setPen(v233::ui::C(th.text_primary));
        painter.drawText(shadeRect_, Qt::AlignCenter, shadeLabel_);
        painter.setRenderHint(QPainter::Antialiasing, false);
    }

}

void CanvasWidget::setShadeLabel(const QString& label) {
    if (shadeLabel_ == label) return;
    shadeLabel_ = label;
    update();
}

void CanvasWidget::wheelEvent(QWheelEvent* event) {
    if (image_.isNull()) return;
    const int delta = event->angleDelta().y();
    if (delta == 0) return;
    if (is3d_) {
        // 3D：滚轮拉近/推远。按「格」算而不是按原始 delta，
        // 否则高精度滚轮（delta=15）几乎没反应、普通滚轮又太猛。
        // 每格 10%，上滚拉近。
        const float steps = float(delta) / 120.0f;
        emit dollyRequested(float(std::pow(1.10f, -steps)));
        event->accept();
        return;
    }
    const double factor = std::pow(1.0015, delta);  // 平滑连续
    setScaleAnchored(scale_ * factor, event->position());
    emit wheelZoomed(scale_);
    event->accept();
}

void CanvasWidget::mousePressEvent(QMouseEvent* event) {
    // 模式按钮优先：点在按钮上就切换，不进入拖拽
    if (event->button() == Qt::LeftButton && !shadeLabel_.isEmpty() &&
        shadeRect_.contains(event->position().toPoint())) {
        emit shadeButtonClicked();
        event->accept();
        return;
    }

    if (event->button() == Qt::LeftButton && !image_.isNull()) {
        dragging_ = true;
        dragStartMouse_ = event->position();
        dragStartOffset_ = offset_;
        setCursor(Qt::ClosedHandCursor);
    }
}

void CanvasWidget::mouseMoveEvent(QMouseEvent* event) {
    // 按钮悬停反馈（未拖拽时也生效）
    if (!shadeLabel_.isEmpty() && !dragging_) {
        const bool on = shadeRect_.contains(event->position().toPoint());
        if (on != shadeHover_) setShadeHovered(on);
    }
    if (!dragging_) return;
    if (is3d_) {
        // 3D：模型跟随鼠标方向转（往左拖就往左转、往上拖就看顶部）。
        // yaw 取负：yaw 增大是相机逆时针绕 Y，画面上等于模型向左转，
        // 所以「跟随」需要反向。俯仰同理取负。
        const QPointF d = event->position() - dragStartMouse_;
        if (d.x() != 0 || d.y() != 0) {
            emit orbitRequested(float(-d.x() * 0.4f), float(-d.y() * 0.4f));
            dragStartMouse_ = event->position();
        }
        return;
    }
    offset_ = dragStartOffset_ + (event->position() - dragStartMouse_);
    clampOffset();
    update();
}

void CanvasWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        const bool was3d = is3d_;
        dragging_ = false;
        if (was3d) {
            setCursor(Qt::OpenHandCursor);
            emit orbitFinished();  // 让主窗口出全分辨率
        } else {
            unsetCursor();
        }
    }
}

void CanvasWidget::keyPressEvent(QKeyEvent* event) {
    switch (event->key()) {
        case Qt::Key_F:
            fitToWindow();
            return;
        case Qt::Key_1:
            zoomToActual();
            return;
        case Qt::Key_Plus:
        case Qt::Key_Equal:
            zoomIn();
            return;
        case Qt::Key_Minus:
            zoomOut();
            return;
        default:
            break;
    }
    QWidget::keyPressEvent(event);
}
