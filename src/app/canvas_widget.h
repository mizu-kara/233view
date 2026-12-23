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

    int rotation() const { return rotation_; }
    double scale() const { return scale_; }

    // 当前是否处于"适应窗口"模式（用户没手动缩放/拖过）
    bool isFitMode() const { return fitMode_; }

    // 3D 模式：鼠标拖拽 = 旋转相机，滚轮 = 拉近/推远；
    // 图片本身始终"适应窗口"，每次重渲染只换像素（走 updateFrame）。
    void set3DMode(bool on);
    bool is3DMode() const { return is3d_; }

    // 左下角的模式按钮（"材质"/"白模"/"网格"）。
    // 自绘而不是塞 QPushButton：QStackedWidget 的页会抢走子控件的鼠标事件，
    // 按钮画得出来却点不中（实测点击穿透到画布，把模型转了）。
    void setShadeLabel(const QString& label);
    void setShadeHovered(bool on) { shadeHover_ = on; update(); }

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

    // 3D 交互（仅 is3DMode 时发出）
    void orbitRequested(float dYawDeg, float dPitchDeg);
    void dollyRequested(float factor);
    void orbitFinished();
    void shadeButtonClicked();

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
    bool is3d_ = false;  // 3D 模型：拖拽旋转、滚轮推拉
    QString shadeLabel_;   // 空 = 不画模式按钮
    QRect shadeRect_;      // 按钮矩形（控件坐标），paint 时更新
    bool shadeHover_ = false;
};
