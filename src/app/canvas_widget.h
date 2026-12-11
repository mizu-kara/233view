// canvas_widget.h — 缩放/平移画布
#pragma once

#include <QImage>
#include <QPointF>
#include <QWidget>

class CanvasWidget : public QWidget {
    Q_OBJECT

public:
    explicit CanvasWidget(QWidget* parent = nullptr);

    void setImage(const QImage& image);
    const QImage& image() const { return image_; }

    // 动画帧（GIF/APNG/动态 WebP）：只换像素，**不动缩放和位置**。
    // 走 setImage 会把 fitMode 重置、每帧重新适应窗口，画面会跳。
    void updateFrame(const QImage& frame);

    double scale() const { return scale_; }

    // 当前是否处于"适应窗口"模式（用户没手动缩放/拖过）
    bool isFitMode() const { return fitMode_; }

public slots:
    void fitToWindow();
    void zoomToActual();
    void zoomIn();
    void zoomOut();
    void rotateBy(int degrees);

signals:
    void scaleChanged(double scale);

    // 仅滚轮缩放时发出（工具栏/适应窗口不算）——用来弹居中的缩放提示
    void wheelZoomed(double scale);

protected:
    void paintEvent(QPaintEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    void setScaleAnchored(double newScale, const QPointF& anchorWidgetPos);
    void clampOffset();
    QRectF imageRect() const;

    QImage image_;
    double scale_ = 1.0;
    QPointF offset_{0, 0};  // 图片左上角在控件坐标系中的位置
    bool dragging_ = false;
    QPointF dragStartMouse_;
    QPointF dragStartOffset_;
    bool fitMode_ = true;
    int rotation_ = 0;  // 0/90/180/270
};
