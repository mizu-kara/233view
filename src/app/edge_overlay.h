// edge_overlay.h — 画布上的四种边缘状态（docs/06 §5.7 的 08–11 帧）
//
//   08 加载中   ：中央环形 + 「正在解码…」
//   09 文件损坏 ：中央危险图标 + 原因 + 重试/换一个文件
//   10 超大图降级：右下角浮条 + 「知道了」
//   11 拖放悬停 ：整窗 2px 强调描边 + 「松手打开」
//
// 这个控件浮在 QStackedWidget 之上，只画不持有业务状态；
// 什么时候显示由 MainWindow 决定。
#pragma once

#include <QString>
#include <QWidget>

class QPushButton;
class QTimer;

namespace v233 {

class EdgeOverlay : public QWidget {
    Q_OBJECT
public:
    explicit EdgeOverlay(QWidget* parent);

    // 四种互斥的中央状态（None = 什么都不画）
    void showLoading(const QString& text);
    void showError(const QString& title, const QString& reason);
    void setDropHint(bool on);
    void clearCenter();

    // 右下角浮条，可与上面任一状态共存；autoHideMs > 0 时自动消失
    void showDegraded(const QString& text, int autoHideMs = 0);
    void hideDegraded();

signals:
    void retryRequested();
    void browseRequested();

protected:
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;

private:
    enum class Center { None, Loading, Error, Drop };

    void relayoutChildren();
    void paintLoading(QPainter& p, const QRectF& box);
    void paintError(QPainter& p, const QRectF& box);
    void paintDrop(QPainter& p);
    void paintDegraded(QPainter& p);

    Center center_ = Center::None;
    QString loadingText_;
    QString errorTitle_;
    QString errorReason_;

    QString degradedText_;
    bool degradedVisible_ = false;
    QTimer* degradedTimer_ = nullptr;

    QPushButton* retryBtn_ = nullptr;
    QPushButton* browseBtn_ = nullptr;

    // 环形动画（主线程空时才会真的转；同步解码期间是静止的，可接受）
    QTimer* spinTimer_ = nullptr;
    int spinAngle_ = 0;
};

}  // namespace v233
