// edge_overlay.cpp — 四种边缘状态的绘制与布局
#include "edge_overlay.h"

#include <QFont>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QTimer>

#include "ui/theme.h"
#include "ui/tokens.h"

namespace v233 {
namespace {
namespace dim = ui::dim;

// 尺寸取自 06 §5.7；与 tokens 里的间距保持同量级
constexpr int kSpinner = 24;
constexpr int kIconSize = 48;
constexpr int kBarMargin = 16;
constexpr int kBarHeight = 40;

QFont MonoFont(int px) {
    QFont f(QStringLiteral("Cascadia Mono"));
    f.setStyleHint(QFont::Monospace);
    f.setPixelSize(px);
    return f;
}

}  // namespace

EdgeOverlay::EdgeOverlay(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAttribute(Qt::WA_TransparentForMouseEvents, true);  // 默认放行，Error 态再关掉
    hide();

    retryBtn_ = new QPushButton(QStringLiteral("重试"), this);
    browseBtn_ = new QPushButton(QStringLiteral("换一个文件"), this);
    for (QPushButton* b : {retryBtn_, browseBtn_}) {
        b->setObjectName(QStringLiteral("OverlayButton"));
        b->setCursor(Qt::PointingHandCursor);
        b->hide();
    }
    connect(retryBtn_, &QPushButton::clicked, this, &EdgeOverlay::retryRequested);
    connect(browseBtn_, &QPushButton::clicked, this, &EdgeOverlay::browseRequested);

    spinTimer_ = new QTimer(this);
    spinTimer_->setInterval(80);
    connect(spinTimer_, &QTimer::timeout, this, [this] {
        spinAngle_ = (spinAngle_ + 30) % 360;
        update();
    });

    degradedTimer_ = new QTimer(this);
    degradedTimer_->setSingleShot(true);
    connect(degradedTimer_, &QTimer::timeout, this, &EdgeOverlay::hideDegraded);
}

void EdgeOverlay::showLoading(const QString& text) {
    center_ = Center::Loading;
    loadingText_ = text;
    retryBtn_->hide();
    browseBtn_->hide();
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    spinTimer_->start();
    show();
    raise();
    update();
}

void EdgeOverlay::showError(const QString& title, const QString& reason) {
    center_ = Center::Error;
    errorTitle_ = title;
    errorReason_ = reason;
    // 错误态要能点按钮
    setAttribute(Qt::WA_TransparentForMouseEvents, false);
    spinTimer_->stop();
    retryBtn_->show();
    browseBtn_->show();
    show();
    raise();
    relayoutChildren();
    update();
}

void EdgeOverlay::setDropHint(bool on) {
    if (on) {
        if (center_ == Center::Error) return;  // 错误面板优先，不抢
        center_ = Center::Drop;
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        retryBtn_->hide();
        browseBtn_->hide();
        show();
        raise();
    } else if (center_ == Center::Drop) {
        center_ = Center::None;
        if (!degradedVisible_) hide();
    }
    update();
}

void EdgeOverlay::clearCenter() {
    center_ = Center::None;
    spinTimer_->stop();
    retryBtn_->hide();
    browseBtn_->hide();
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    if (!degradedVisible_) hide();
    update();
}

void EdgeOverlay::showDegraded(const QString& text, int autoHideMs) {
    degradedText_ = text;
    degradedVisible_ = true;
    if (autoHideMs > 0) degradedTimer_->start(autoHideMs);
    show();
    raise();
    update();
}

void EdgeOverlay::hideDegraded() {
    degradedVisible_ = false;
    degradedTimer_->stop();
    if (center_ == Center::None) hide();
    update();
}

void EdgeOverlay::resizeEvent(QResizeEvent*) { relayoutChildren(); }

void EdgeOverlay::relayoutChildren() {
    if (!retryBtn_) return;
    const int bw = 96;
    const int bh = 30;
    const int gap = 8;
    const int totalW = bw * 2 + gap;
    const int cx = width() / 2;
    const int y = height() / 2 + 44;
    retryBtn_->setGeometry(cx - totalW / 2, y, bw, bh);
    browseBtn_->setGeometry(cx - totalW / 2 + bw + gap, y, bw, bh);
}

void EdgeOverlay::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRectF box(0, 0, width(), height());

    // 错误态铺一层底：加载失败时画布通常还停在空状态页，
    // 那里有"把图片拖到这里"之类的示例文字，不盖住会和错误提示叠在一起
    // （实测两行字糊成一团）。
    if (center_ == Center::Error) {
        p.fillRect(rect(), ui::C(ui::Current().bg_canvas));
    }

    switch (center_) {
        case Center::Loading: paintLoading(p, box); break;
        case Center::Error:   paintError(p, box); break;
        case Center::Drop:    paintDrop(p); break;
        case Center::None:    break;
    }
    if (degradedVisible_) paintDegraded(p);
}

void EdgeOverlay::paintLoading(QPainter& p, const QRectF& box) {
    const auto& c = ui::Current();
    // 1px 环，直径 24，绕中心转
    const QPointF center(box.center().x(), box.center().y() - 12);
    const qreal r = kSpinner / 2.0;
    p.setPen(QPen(ui::C(c.border_strong), 1));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(center, r, r);

    p.setPen(QPen(ui::C(c.border_focus), 2, Qt::SolidLine, Qt::RoundCap));
    p.drawArc(QRectF(center.x() - r, center.y() - r, r * 2, r * 2),
              (90 - spinAngle_) * 16, 100 * 16);  // 100° 的弧

    QFont f = p.font();
    f.setPixelSize(dim::font_size_body);
    p.setFont(f);
    p.setPen(ui::C(c.text_secondary));
    p.drawText(QRectF(0, center.y() + r + 12, box.width(), 24), Qt::AlignHCenter,
               loadingText_.isEmpty() ? QStringLiteral("正在解码…") : loadingText_);
}

void EdgeOverlay::paintError(QPainter& p, const QRectF& box) {
    const auto& c = ui::Current();
    const qreal cy = box.center().y() - 60;

    // 危险图标：圆 + 感叹号（不引图标资源，矢量画）
    const QPointF ic(box.center().x(), cy);
    p.setPen(Qt::NoPen);
    p.setBrush(ui::C(c.state_danger));
    p.drawEllipse(ic, kIconSize / 2.0, kIconSize / 2.0);
    QFont bang = p.font();
    bang.setPixelSize(28);
    bang.setBold(true);
    p.setFont(bang);
    p.setPen(ui::C(c.bg_canvas));
    p.drawText(QRectF(ic.x() - 10, ic.y() - 18, 20, 36), Qt::AlignCenter, QStringLiteral("!"));

    QFont title = p.font();
    title.setPixelSize(dim::font_size_title);
    title.setBold(true);
    p.setFont(title);
    p.setPen(ui::C(c.text_primary));
    p.drawText(QRectF(0, cy + kIconSize / 2.0 + 14, box.width(), 30), Qt::AlignHCenter,
               errorTitle_.isEmpty() ? QStringLiteral("这个文件解不开") : errorTitle_);

    if (!errorReason_.isEmpty()) {
        p.setFont(MonoFont(dim::font_size_caption));
        p.setPen(ui::C(c.text_secondary));
        const QRectF rr(24, cy + kIconSize / 2.0 + 46, box.width() - 48, 20);
        p.drawText(rr, Qt::AlignHCenter | Qt::TextSingleLine,
                   p.fontMetrics().elidedText(errorReason_, Qt::ElideRight, int(rr.width())));
    }
}

void EdgeOverlay::paintDrop(QPainter& p) {
    const auto& c = ui::Current();
    // 整窗半透明遮罩 + 2px 内描边
    QColor mask = ui::C(c.bg_canvas);
    mask.setAlpha(150);
    p.fillRect(rect(), mask);

    QPen pen(ui::C(c.border_focus), 2);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    p.drawRect(rect().adjusted(1, 1, -1, -1));

    QFont f = p.font();
    f.setPixelSize(dim::font_size_title);
    f.setBold(true);
    p.setFont(f);
    p.setPen(ui::C(c.text_primary));
    p.drawText(rect(), Qt::AlignCenter, QStringLiteral("松手打开"));
}

void EdgeOverlay::paintDegraded(QPainter& p) {
    const auto& c = ui::Current();
    p.setFont(MonoFont(dim::font_size_caption));
    const int textW = p.fontMetrics().horizontalAdvance(degradedText_);
    const int w = qMin(width() - kBarMargin * 2, textW + 32);
    const QRectF bar(width() - kBarMargin - w, height() - kBarMargin - kBarHeight, w, kBarHeight);

    QPainterPath path;
    path.addRoundedRect(bar, 4, 4);
    QColor bg = ui::C(c.bg_raised);
    bg.setAlpha(238);
    p.fillPath(path, bg);
    p.setPen(QPen(ui::C(c.state_warn), 1));
    p.drawPath(path);

    p.setPen(ui::C(c.state_warn));
    p.drawText(bar.adjusted(10, 0, -10, 0),
               Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine,
               p.fontMetrics().elidedText(degradedText_, Qt::ElideRight, w - 20));
}

}  // namespace v233
