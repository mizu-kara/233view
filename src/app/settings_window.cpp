#include "cache_store.h"
#include "settings_window.h"

#include <iterator>

#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QDateTime>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QFrame>
#include <QFutureWatcher>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProgressDialog>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QShowEvent>
#include <QStyle>
#include <QSysInfo>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include "default_app.h"
#include "i18n.h"
#include "log.h"
#include "open_with.h"
#include "mcp_control.h"
#include "agent_pipe.h"
#include "ui/icons.h"
#include "updater.h"
#include "settings_data.h"
#include "ui/theme.h"
#include "ui/tokens.h"
#include "v233/version.h"
#include "branding.h"
#include "wiki.h"

namespace dim = v233::ui::dim;
namespace badge = v233::ui::badge;

namespace v233 {
namespace {

using cfg::Config;
using cfg::Lang;
using cfg::Scale;
using cfg::ThemeMode;

QString T(const char* id) { return i18n::T(id); }

// 09 的模板用 [] 标占位符："当前默认是 [照片]"
QString FillBracket(QString text, const QString& value) {
    const int l = text.indexOf(QLatin1Char('['));
    const int r = text.indexOf(QLatin1Char(']'), l);
    if (l < 0 || r < 0) return text + value;
    text.replace(l, r - l + 1, value);
    return text;
}

// 一行里有多个 [占位符] 时按顺序替换
QString FillBrackets(QString text, const QStringList& values) {
    for (const QString& value : values) {
        const int l = text.indexOf(QLatin1Char('['));
        const int r = text.indexOf(QLatin1Char(']'), l);
        if (l < 0 || r < 0) break;
        text.replace(l, r - l + 1, value);
    }
    return text;
}

QString FormatSpan(qint64 ms) {
    if (ms < 0) ms = 0;
    const qint64 sec = ms / 1000;
    if (sec < 60) return QStringLiteral("%1 s").arg(sec);
    if (sec < 3600) return QStringLiteral("%1 min").arg(sec / 60);
    return QStringLiteral("%1 h").arg(sec / 3600);
}

// 09 的状态串自带 ✅/⬜/⚠；表格里换成更贴画板的 ✓/◇/△（符号 + 文字，不只靠颜色）
QString StripGlyph(const QString& s) {
    QString t = s;
    while (!t.isEmpty() && !t.at(0).isLetterOrNumber() && t.at(0) != QLatin1Char('.')) {
        t.remove(0, 1);
    }
    return t.trimmed();
}

QFont UiFont(int px, QFont::Weight weight = QFont::Normal) {
    QFont f;
    f.setFamilies({QStringLiteral("Segoe UI Variable Text"), QStringLiteral("Segoe UI"),
                   QStringLiteral("Microsoft YaHei UI"), QStringLiteral("Yu Gothic UI"),
                   QStringLiteral("Microsoft JhengHei UI")});
    f.setPixelSize(px);
    f.setWeight(weight);
    return f;
}

QString HumanSize(qint64 bytes) {
    if (bytes >= qint64(1024) * 1024 * 1024) {
        return QStringLiteral("%1 GB").arg(bytes / 1024.0 / 1024.0 / 1024.0, 0, 'f', 1);
    }
    return QStringLiteral("%1 MB").arg(bytes / 1024.0 / 1024.0, 0, 'f', 1);
}

QPair<qint64, int> DirUsage(const QString& dir) {
    qint64 bytes = 0;
    int files = 0;
    QDir d(dir);
    if (!d.exists()) return {0, 0};
    const QFileInfoList entries =
        d.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden);
    for (const QFileInfo& fi : entries) {
        if (fi.isDir()) {
            const auto sub = DirUsage(fi.absoluteFilePath());
            bytes += sub.first;
            files += sub.second;
        } else {
            bytes += fi.size();
            ++files;
        }
    }
    return {bytes, files};
}

// 面板：自己画底色，不依赖 QSS（普通 QWidget 的 QSS 背景不可靠，
// 而且深色下 QSS 与系统样式的选中态会打架）
class Panel : public QWidget {
public:
    Panel(uint32_t color, QWidget* parent = nullptr) : QWidget(parent), color_(color) {
        setAttribute(Qt::WA_StyledBackground, false);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), ui::C(color_));
    }

private:
    uint32_t color_;
};

// 卡片：圆角底色自己画，QSS 只管内部控件
class Card : public QFrame {
public:
    explicit Card(QWidget* parent = nullptr) : QFrame(parent) {}

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(ui::C(ui::Current().bg_raised));
        p.drawRoundedRect(QRectF(rect()), dim::radius_panel, dim::radius_panel);
    }
};

// 导航项：选中态/悬停态自己画，避免落到系统强调色的按钮外观
class NavButton : public QAbstractButton {
public:
    explicit NavButton(const QString& text, const QString& iconName, QWidget* parent = nullptr)
        : QAbstractButton(parent), iconName_(iconName) {
        setText(text);
        setCheckable(true);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::StrongFocus);
    }
    void setLabel(const QString& t) { setText(t); }

protected:
    void paintEvent(QPaintEvent*) override {
        const ui::Theme& th = ui::Current();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        QColor bg = Qt::transparent;
        QColor fg = ui::C(th.text_secondary);
        int weight = QFont::Normal;
        if (isChecked()) {
            bg = ui::C(th.accent_base);
            fg = ui::C(th.text_on_accent);
            weight = QFont::DemiBold;
        } else if (underMouse()) {
            bg = ui::C(th.bg_hover);
            fg = ui::C(th.text_primary);
        }
        if (bg.alpha() > 0) {
            p.setPen(Qt::NoPen);
            p.setBrush(bg);
            p.drawRoundedRect(QRectF(rect()), dim::radius_control, dim::radius_control);
        }

        const int iconSize = dim::size_settings_nav_icon;
        if (icon_.isNull() || iconColor_ != fg) {
            icon_ = ui::SettingsNavPixmap(iconName_, iconSize, fg.rgba());
            iconColor_ = fg;
        }
        p.drawPixmap(dim::size_settings_nav_icon_inset, (height() - iconSize) / 2, icon_);

        p.setFont(UiFont(dim::font_size_body_lg, static_cast<QFont::Weight>(weight)));
        p.setPen(fg);
        const QRect label = rect().adjusted(dim::size_settings_nav_text_inset, 0, -dim::space_sm, 0);
        p.drawText(label, Qt::AlignVCenter | Qt::AlignLeft,
                   p.fontMetrics().elidedText(text(), Qt::ElideRight, label.width()));

        if (hasFocus()) {
            p.setPen(QPen(ui::C(isChecked() ? th.text_on_accent : th.border_focus), 2));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), dim::radius_control,
                              dim::radius_control);
        }
    }

private:
    QString iconName_;
    QPixmap icon_;
    QColor iconColor_;
};

// ------------------------------------------------------------------ 控件

// 下拉：自绘收起态（原生箭头在深色下几乎看不见，也画不出画板的样子）
class Select : public QComboBox {
public:
    explicit Select(QWidget* parent = nullptr) : QComboBox(parent) {
        setFixedHeight(dim::size_control_height);
        setMinimumWidth(dim::size_settings_select_w);
        setMaximumWidth(dim::size_settings_select_max_w);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::StrongFocus);
        setFont(UiFont(dim::font_size_body));
        view()->setStyleSheet(QString());  // 弹层颜色走全局 QSS
    }

protected:
    void paintEvent(QPaintEvent*) override {
        const ui::Theme& t = ui::Current();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        QColor border = ui::C(t.border_strong);
        if (hasFocus()) {
            border = ui::C(t.border_focus);
        } else if (underMouse()) {
            border = ui::C(t.text_tertiary);
        }
        p.setPen(QPen(border, hasFocus() ? 2.0 : 1.0));
        p.setBrush(ui::C(t.bg_raised));
        p.drawRoundedRect(r, dim::radius_control, dim::radius_control);

        p.setFont(UiFont(dim::font_size_body));
        p.setPen(ui::C(t.text_primary));
        const QRect textRect = rect().adjusted(9, 0, -26, 0);
        p.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft,
                   fontMetrics().elidedText(currentText(), Qt::ElideRight, textRect.width()));

        const qreal cx = width() - 15.0;
        const qreal cy = height() / 2.0;
        QPainterPath path;
        path.moveTo(cx - 4, cy - 2);
        path.lineTo(cx, cy + 2.5);
        path.lineTo(cx + 4, cy - 2);
        p.setPen(QPen(ui::C(t.text_secondary), 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
    }
};

// 主题选择卡按 ThemeMode 顺序排列。
class ThemePicker : public QWidget {
    static constexpr int kThemeCount = int(ThemeMode::Pink) + 1;
    static constexpr int kPreviewStep = 90;
public:
    explicit ThemePicker(QWidget* parent = nullptr) : QWidget(parent) {
        setFixedSize(kPreviewStep * (kThemeCount - 1) + 76, 60 + 6 + 16);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::PointingHandCursor);
    }
    void setSelected(int i) { sel_ = i; update(); }
    std::function<void(int)> onPick;

protected:
    void paintEvent(QPaintEvent*) override {
        const ui::Theme& t = ui::Current();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QString labels[kThemeCount] = {T("AP-1o1"), T("AP-1o2"), T("AP-1o3"), T("AP-1o4")};
        const ui::Theme* previews[kThemeCount] = {nullptr, &ui::kDark, &ui::kLight, &ui::kPink};

        for (int i = 0; i < kThemeCount; ++i) {
            const QRectF box(i * kPreviewStep, 0, 76, 60);
            const bool sel = (i == sel_);

            QPainterPath clip;
            clip.addRoundedRect(box, dim::radius_panel, dim::radius_panel);
            p.save();
            p.setClipPath(clip);
            const auto paintPreview = [&](const QRectF& area, const ui::Theme& preview) {
                p.fillRect(area, ui::C(preview.bg_canvas));
                p.fillRect(QRectF(area.x(), area.y(), area.width(), 11), ui::C(preview.bg_raised));
            };
            if (i == 0) {
                paintPreview(QRectF(box.x(), box.y(), 38, box.height()), ui::kDark);
                paintPreview(QRectF(box.x() + 38, box.y(), 38, box.height()), ui::kLight);
            } else {
                paintPreview(box, *previews[i]);
            }
            p.restore();

            p.setBrush(Qt::NoBrush);
            // 选中边框用 border/focus 而不是 accent/base：浅色主题下
            // accent 的亮黄当线条只有 1.2:1，等于看不见；border/focus 在
            // 浅色下是深金（4.43:1）、深色下是亮黄（12.79:1）
            p.setPen(QPen(sel ? ui::C(t.border_focus) : ui::C(t.border_strong), sel ? 2.0 : 1.0));
            p.drawRoundedRect(box.adjusted(0.5, 0.5, -0.5, -0.5), dim::radius_panel,
                              dim::radius_panel);

            p.setFont(UiFont(dim::font_size_caption, sel ? QFont::DemiBold : QFont::Normal));
            p.setPen(sel ? ui::C(t.text_accent) : ui::C(t.text_secondary));
            p.drawText(QRectF(box.left(), 66, box.width(), 16), Qt::AlignHCenter | Qt::AlignTop,
                       labels[i]);
        }

        if (hasFocus()) {
            p.setPen(QPen(ui::C(t.border_focus), 2.0));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5), 5, 5);
        }
    }

    void mousePressEvent(QMouseEvent* e) override {
        const int i = qBound(0, int(e->position().x()) / kPreviewStep, kThemeCount - 1);
        if (onPick) onPick(i);
    }

    void keyPressEvent(QKeyEvent* e) override {
        if (e->key() == Qt::Key_Left && sel_ > 0 && onPick) {
            onPick(sel_ - 1);
        } else if (e->key() == Qt::Key_Right && sel_ < kThemeCount - 1 && onPick) {
            onPick(sel_ + 1);
        } else {
            QWidget::keyPressEvent(e);
        }
    }

private:
    int sel_ = 0;
};

// 格式角标
class Badge : public QWidget {
public:
    Badge(const QString& text, uint32_t fg, uint32_t bg, QWidget* parent = nullptr)
        : QWidget(parent), text_(text), fg_(fg), bg_(bg) {
        setFixedSize(dim::size_settings_fmt_badge, dim::size_settings_fmt_badge);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(ui::C(bg_));
        p.drawRoundedRect(QRectF(rect()), 6, 6);
        p.setPen(QPen(QColor(255, 255, 255, 56), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
        p.setFont(UiFont(text_.size() > 2 ? 9 : 11, QFont::DemiBold));
        p.setPen(ui::C(fg_));
        p.drawText(rect(), Qt::AlignCenter, text_);
    }

private:
    QString text_;
    uint32_t fg_;
    uint32_t bg_;
};

// 可点的文本链接（QLabel 没有 clicked）
class LinkLabel : public QLabel {
public:
    explicit LinkLabel(const QString& text, QWidget* parent = nullptr) : QLabel(text, parent) {
        setObjectName(QStringLiteral("Link"));
        setFont(UiFont(dim::font_size_caption));
        setCursor(Qt::PointingHandCursor);
    }
    std::function<void()> onClick;

protected:
    void mouseReleaseEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton && rect().contains(e->position().toPoint()) && onClick) {
            onClick();
        }
        QLabel::mouseReleaseEvent(e);
    }
};

// 确认框（400 宽）
class ConfirmDialog : public QDialog {
public:
    ConfirmDialog(QWidget* parent, const QString& title, const QString& body,
                  const QString& okText, bool danger)
        : QDialog(parent) {
        setWindowFlag(Qt::WindowContextHelpButtonHint, false);
        setWindowTitle(title);
        setMinimumWidth(dim::size_settings_confirm_w);
        setStyleSheet(QStringLiteral("QDialog{background:%1;}")
                          .arg(ui::C(ui::Current().bg_base).name()));

        auto* lay = new QVBoxLayout(this);
        lay->setContentsMargins(24, 24, 24, 24);
        lay->setSpacing(12);

        auto* t = new QLabel(title, this);
        t->setObjectName(QStringLiteral("ConfirmTitle"));
        t->setFont(UiFont(15, QFont::DemiBold));
        t->setStyleSheet(QStringLiteral("color:%1;").arg(ui::C(ui::Current().text_primary).name()));
        lay->addWidget(t);

        auto* b = new QLabel(body, this);
        b->setWordWrap(true);
        b->setFont(UiFont(dim::font_size_body));
        b->setStyleSheet(QStringLiteral("color:%1;").arg(ui::C(ui::Current().text_secondary).name()));
        lay->addWidget(b);

        auto* row = new QHBoxLayout();
        row->setSpacing(8);
        row->addStretch(1);

        auto* cancel = new QPushButton(T("D-cancel"), this);
        cancel->setFont(UiFont(dim::font_size_body));
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        row->addWidget(cancel);

        auto* ok = new QPushButton(okText, this);
        ok->setFont(UiFont(dim::font_size_body, QFont::DemiBold));
        if (danger) {
            const QColor d = ui::C(ui::Current().state_danger);
            ok->setStyleSheet(QStringLiteral(
                                  "QPushButton{background:%1;border:1px solid %1;border-radius:4px;"
                                  "color:#fff;padding:0 12px;min-height:26px;}"
                                  "QPushButton:hover{background:%2;border-color:%2;}")
                                  .arg(d.name(), d.lighter(112).name()));
        } else {
            ok->setProperty("kind", "primary");
        }
        connect(ok, &QPushButton::clicked, this, &QDialog::accept);
        row->addWidget(ok);
        lay->addLayout(row);
    }
};

// ------------------------------------------------------------ 布局构件

QVBoxLayout* CardLayout(QFrame* card) { return qobject_cast<QVBoxLayout*>(card->layout()); }

QFrame* MakeCard(QWidget* parent, const QString& title = QString()) {
    auto* card = new Card(parent);
    card->setObjectName(QStringLiteral("Card"));
    auto* lay = new QVBoxLayout(card);
    lay->setContentsMargins(dim::size_settings_card_pad, dim::size_settings_card_pad,
                            dim::size_settings_card_pad, dim::size_settings_card_pad);
    lay->setSpacing(dim::space_sm);
    if (!title.isEmpty()) {
        auto* lbl = new QLabel(title, card);
        lbl->setObjectName(QStringLiteral("CardTitle"));
        lbl->setFont(UiFont(dim::font_size_body, QFont::DemiBold));
        lay->addWidget(lbl);
        lay->addSpacing(4);
    }
    return card;
}

QWidget* MakeRow(QWidget* parent, const QString& label, const QString& desc, QWidget* control,
                 const QString& warnSuffix = QString(), bool wrapDescription = false) {
    auto* row = new QWidget(parent);
    auto* lay = new QHBoxLayout(row);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(dim::space_lg);

    auto* textCol = new QVBoxLayout();
    textCol->setContentsMargins(0, 0, 0, 0);
    textCol->setSpacing(2);

    auto* lbl = new QLabel(label, row);
    lbl->setObjectName(QStringLiteral("RowLabel"));
    lbl->setFont(UiFont(dim::font_size_body_lg, QFont::DemiBold));
    textCol->addWidget(lbl);

    if (!desc.isEmpty() || !warnSuffix.isEmpty()) {
        auto* descRow = new QHBoxLayout();
        descRow->setContentsMargins(0, 0, 0, 0);
        descRow->setSpacing(0);
        if (!desc.isEmpty()) {
            auto* d = new QLabel(desc, row);
            d->setObjectName(QStringLiteral("RowDesc"));
            d->setWordWrap(wrapDescription);
            d->setFont(UiFont(dim::font_size_caption));
            descRow->addWidget(d, 1);
        }
        if (!warnSuffix.isEmpty()) {
            auto* w = new QLabel(warnSuffix, row);
            w->setObjectName(QStringLiteral("RowDescWarn"));
            w->setFont(UiFont(dim::font_size_caption));
            descRow->addWidget(w, 0, Qt::AlignRight);
        }
        if (desc.isEmpty()) descRow->addStretch(1);
        textCol->addLayout(descRow);
    }

    lay->addLayout(textCol, 1);
    lay->addWidget(control, 0, Qt::AlignVCenter);
    return row;
}

QWidget* MakeHeader(QWidget* parent, const QString& title, const QString& sub) {
    auto* head = new QWidget(parent);
    auto* lay = new QVBoxLayout(head);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(2);

    auto* t = new QLabel(title, head);
    t->setObjectName(QStringLiteral("PageTitle"));
    t->setFont(UiFont(dim::font_size_h2, QFont::DemiBold));
    lay->addWidget(t);

    if (!sub.isEmpty()) {
        auto* s = new QLabel(sub, head);
        s->setObjectName(QStringLiteral("PageSub"));
        s->setFont(UiFont(dim::font_size_body));
        s->setWordWrap(true);
        lay->addWidget(s);
    }
    return head;
}

QLabel* MakeNote(QWidget* parent, const QString& text, const char* objectName = "Footnote") {
    auto* l = new QLabel(text, parent);
    l->setObjectName(QString::fromLatin1(objectName));
    l->setFont(UiFont(dim::font_size_caption));
    l->setWordWrap(true);
    return l;
}

QPushButton* MakeButton(QWidget* parent, const QString& text, const char* kind = nullptr) {
    auto* b = new QPushButton(text, parent);
    if (kind) b->setProperty("kind", QString::fromLatin1(kind));
    b->setFont(UiFont(dim::font_size_body, qstrcmp(kind ? kind : "", "primary") == 0
                                               ? QFont::DemiBold
                                               : QFont::Normal));
    b->setCursor(Qt::PointingHandCursor);
    b->setMinimumWidth(dim::size_settings_btn_min_w);
    return b;
}

QLabel* MakeKbd(QWidget* parent, const QString& keys) {
    auto* l = new QLabel(keys, parent);
    l->setObjectName(QStringLiteral("KbdChip"));
    l->setFont(UiFont(dim::font_size_caption));
    l->setAlignment(Qt::AlignCenter);
    return l;
}

const badge::FormatStyle* FormatStyleFor(const char* text) {
    for (const auto& f : badge::kFormats) {
        if (qstrcmp(f.text, text) == 0) return &f;
    }
    return nullptr;
}

}  // namespace

// 分区索引：所有 switch 必须用这些常量，不要再写魔法数字——
// 2026-12-13 加「打开方式」时 buildFooter 的 case 3 没跟着改，
// 结果缓存页的「恢复本页默认」不生效、百科页点它反而重置了缓存上限。
namespace {
enum PageIndex {
    kPageGeneral = 0,
    kPageDefault = 1,
    kPageOpenWith = 2,
    kPageMcp = 3,
    kPageWiki = 4,
    kPageCache = 5,
    kPageKeys = 6,
    kPageAbout = 7,
    kPageCount = 8,
};
}  // namespace

// ================================================================= 窗口

SettingsWindow::SettingsWindow(QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("SettingsWindow"));
    setWindowFlag(Qt::Window);
    setWindowTitle(T("W-1") + QStringLiteral(" \u00b7 233VIEW"));
    // 注：QDialog 首次 show 时会按 sizeHint 收缩到"最小尺寸"，实测拿不到 900×604。
    // 这里直接把下限钉成画板尺寸，保证与 docs/10 的 900×604 客户区一致；
    // 允许用户继续放大，只是不能再缩小（待查 Qt 的收缩时机后再放开）。
    setMinimumSize(dim::size_settings_window_w, dim::size_settings_window_h - 36);
    resize(dim::size_settings_window_w, dim::size_settings_window_h - 36);
    if (Config::Get().windowSize.isValid()) resize(Config::Get().windowSize);
    page_ = qBound(0, Config::Get().lastPage, int(kPageCount) - 1);
    // 验收钩子：V233_SETTINGS_PAGE=0..7 直接落在指定分区（截图走查用）
    if (qEnvironmentVariableIsSet("V233_SETTINGS_PAGE")) {
        page_ = qBound(0, qEnvironmentVariableIntValue("V233_SETTINGS_PAGE"),
                       int(kPageCount) - 1);
    }

    root_ = new QVBoxLayout(this);
    root_->setContentsMargins(0, 0, 0, 0);
    root_->setSpacing(0);
    rebuild();

    mcpTimer_ = new QTimer(this);
    connect(mcpTimer_, &QTimer::timeout, this, [this] {
        if (page_ == kPageMcp) refreshMcpState();
    });
    mcpTimer_->start(1000);

}

void SettingsWindow::setShortcuts(const QVector<ShortcutGroup>& groups) {
    shortcuts_ = groups;
    if (page_ == kPageKeys) setPage(kPageKeys);
}

void SettingsWindow::setHooks(std::function<void()> themeChanged,
                              std::function<void()> languageChanged) {
    onTheme_ = std::move(themeChanged);
    onLanguage_ = std::move(languageChanged);
}

void SettingsWindow::present() {
    refreshDefaultState();
    refreshThumbState();
    refreshCacheUsage();
    refreshMcpState();
    show();
    raise();
    activateWindow();
}

void SettingsWindow::reloadFromSettings() {
    // 外部（MCP）改了 settings.ini：重新读盘并应用主题/语言，再重建当前页
    Config::Get().Load();
    i18n::Set(Config::Get().lang);
    ui::SetMode(Config::Get().theme);
    if (auto* app = qobject_cast<QApplication*>(QCoreApplication::instance())) {
        ui::Apply(*app);
    }
    rebuild();
    if (onTheme_) onTheme_();
    if (onLanguage_) onLanguage_();
}

void SettingsWindow::refreshTheme() {
    update();
    const auto children = findChildren<QWidget*>();
    for (QWidget* w : children) w->update();
}

void SettingsWindow::showEvent(QShowEvent* e) {
    QDialog::showEvent(e);
    // 布局算完后再钉一次尺寸：QDialog 首次显示会按 sizeHint 收一次，
    // 不钉的话窗口会落在最小尺寸（800×524），和画板的 900×604 对不上。
    const QSize want = Config::Get().windowSize.isValid()
                           ? Config::Get().windowSize
                           : QSize(dim::size_settings_window_w,
                                   dim::size_settings_window_h - 36);
    resize(want);
    // QDialog 在首次 show 时会按 sizeHint 再收一次；等这一轮布局结束再钉回来
    QTimer::singleShot(0, this, [this, want] {
        if (size() != want) resize(want);
    });
    setWindowTitle(T("W-1") + QStringLiteral(" \u00b7 233VIEW"));
    // 从系统「默认应用」页切回来时（窗口重新激活）复查状态
    refreshDefaultState();
    refreshThumbState();
    refreshMcpState();
}

void SettingsWindow::closeEvent(QCloseEvent* e) {
    Config& c = Config::Get();
    c.windowSize = size();
    c.lastPage = page_;
    c.Save();
    QDialog::closeEvent(e);
}

void SettingsWindow::resizeEvent(QResizeEvent* e) {
    // 注意：不要在这里回写 windowSize。setMinimumSize 会触发一次 resize，
    // 那一次拿到的是最小尺寸，写回去会让设置窗口永远停在 800×524。
    QDialog::resizeEvent(e);
}

void SettingsWindow::rebuild() {
    while (QLayoutItem* item = root_->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }
    navItems_.clear();
    scroll_ = nullptr;
    footer_ = nullptr;
    pageLayout_ = nullptr;
    toastHost_ = nullptr;
    defaultStatus_ = nullptr;
    defaultCurrent_ = nullptr;
    thumbStatus_ = nullptr;
    cacheUsage_[0] = cacheUsage_[1] = cacheUsage_[2] = nullptr;
    wikiState_ = nullptr;
    mcpStatus_ = nullptr;
    mcpDetail_ = nullptr;
    mcpCall_ = nullptr;
    mcpVersion_ = nullptr;
    mcpHistory_ = nullptr;
    mcpPath_ = nullptr;
    mcpUndoBtn_ = nullptr;

    auto* host = new QWidget(this);
    host->setObjectName(QStringLiteral("SettingsRoot"));
    auto* hostLay = new QVBoxLayout(host);
    hostLay->setContentsMargins(0, 0, 0, 0);
    hostLay->setSpacing(0);

    auto* body = new QWidget(host);
    auto* bodyLay = new QHBoxLayout(body);
    bodyLay->setContentsMargins(0, 0, 0, 0);
    bodyLay->setSpacing(0);
    bodyLay->addWidget(buildNav());

    scroll_ = new QScrollArea(body);
    scroll_->setObjectName(QStringLiteral("SettingsScroll"));
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);

    auto* inner = new QWidget(scroll_);
    auto* innerLay = new QVBoxLayout(inner);
    innerLay->setContentsMargins(0, 0, 0, 0);
    innerLay->setSpacing(0);

    auto* content = new QWidget(inner);
    content->setMaximumWidth(dim::size_settings_content_max_w + 2 * dim::size_settings_content_pad);
    content->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    pageLayout_ = new QVBoxLayout(content);
    pageLayout_->setContentsMargins(dim::size_settings_content_pad, dim::size_settings_content_pad,
                                    dim::size_settings_content_pad,
                                    dim::size_settings_content_pad);
    pageLayout_->setSpacing(dim::space_lg);

    innerLay->addWidget(content);
    scroll_->setWidget(inner);
    bodyLay->addWidget(scroll_, 1);

    hostLay->addWidget(body, 1);
    hostLay->addWidget(buildFooter());
    root_->addWidget(host);

    setPage(page_);
    refreshTheme();
}

QWidget* SettingsWindow::buildNav() {
    auto* nav = new Panel(ui::Current().bg_sunken, this);
    nav->setObjectName(QStringLiteral("SettingsNav"));
    nav->setFixedWidth(dim::size_settings_nav_w);

    auto* lay = new QVBoxLayout(nav);
    lay->setContentsMargins(0, dim::space_lg, 0, 0);
    lay->setSpacing(4);

    // 顺序见 docs/07 §4.8 / docs/08 §1.3：通用 / 默认程序 / 打开方式 / 百科 / 缓存 / 快捷键 / 关于
    static constexpr struct { const char* label; const char* icon; } kNav[] = {
        {"W-2", "sliders-horizontal"}, {"W-4", "app-window"}, {"OW-0", "folder-open"},
        {"MCP-0", "plug"},
        {"W-11", "book-open"}, {"W-3", "database"}, {"W-5", "keyboard"}, {"W-6", "info"},
    };
    for (int i = 0; i < int(std::size(kNav)); ++i) {
        auto* b = new NavButton(T(kNav[i].label), QString::fromLatin1(kNav[i].icon), nav);
        b->setObjectName(QStringLiteral("NavItem"));
        b->setFixedHeight(dim::size_settings_nav_item_h);
        connect(b, &QAbstractButton::clicked, this, [this, i] { setPage(i); });
        lay->addWidget(b);
        navItems_.push_back(b);
    }
    lay->addStretch(1);

    auto* ver = new QLabel(QStringLiteral(V233_VERSION_STRING), nav);
    ver->setObjectName(QStringLiteral("VersionLabel"));
    ver->setFont(UiFont(dim::font_size_caption));
    ver->setContentsMargins(15, 0, 0, dim::space_xl);
    lay->addWidget(ver);
    return nav;
}

QWidget* SettingsWindow::buildFooter() {
    footer_ = new Panel(ui::Current().bg_raised, this);
    footer_->setObjectName(QStringLiteral("SettingsFooter"));
    footer_->setFixedHeight(dim::size_settings_footer_h);
    auto* lay = new QHBoxLayout(footer_);
    lay->setContentsMargins(dim::size_settings_content_pad, 0, dim::size_settings_content_pad, 0);
    lay->setSpacing(dim::space_sm);
    lay->addStretch(1);

    auto* restore = MakeButton(footer_, T("W-7"));
    connect(restore, &QPushButton::clicked, this, [this] {
        Config& c = Config::Get();
        switch (page_) {
            case kPageGeneral:
                c.lang = Lang::Follow;
                c.theme = ThemeMode::Follow;
                c.scale = Scale::Follow;
                i18n::Set(c.lang);
                ui::SetMode(ui::Mode::System);
                break;
            case kPageCache:
                c.cacheCapMb = 512;
                break;
            case kPageMcp:
                mcpctl::SetEnabled(true);
                mcpctl::SetAllowWrite(true);
                break;
            default:
                break;
        }
        c.Save();
        if (auto* app = qobject_cast<QApplication*>(QCoreApplication::instance())) {
            ui::Apply(*app);
        }
        rebuild();
        if (onTheme_) onTheme_();
        if (onLanguage_) onLanguage_();
        showToast(T("W-9"), true);
    });
    lay->addWidget(restore);

    auto* close = MakeButton(footer_, T("W-8"), "primary");
    close->setObjectName(QStringLiteral("SettingsCloseButton"));
    close->setFixedHeight(dim::size_control_height);
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    lay->addWidget(close);
    return footer_;
}

void SettingsWindow::setPage(int index) {
    page_ = qBound(0, index, int(kPageCount) - 1);
    Config& c = Config::Get();
    c.lastPage = page_;
    c.Save();

    for (int i = 0; i < navItems_.size(); ++i) {
        if (auto* b = qobject_cast<QAbstractButton*>(navItems_[i])) b->setChecked(i == page_);
    }
    if (!pageLayout_) return;

    while (QLayoutItem* item = pageLayout_->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }
    toastHost_ = nullptr;
    defaultStatus_ = nullptr;
    defaultCurrent_ = nullptr;
    thumbStatus_ = nullptr;
    cacheUsage_[0] = cacheUsage_[1] = cacheUsage_[2] = nullptr;
    wikiState_ = nullptr;
    mcpStatus_ = nullptr;
    mcpDetail_ = nullptr;
    mcpCall_ = nullptr;
    mcpVersion_ = nullptr;
    mcpHistory_ = nullptr;
    mcpPath_ = nullptr;
    mcpUndoBtn_ = nullptr;

    QWidget* page = nullptr;
    switch (page_) {
        case kPageGeneral: page = buildPageGeneral(); break;
        case kPageDefault: page = buildPageDefault(); break;
        case kPageOpenWith: page = buildPageOpenWith(); break;
        case kPageMcp: page = buildPageMcp(); break;
        case kPageWiki: page = buildPageWiki(); break;
        case kPageCache: page = buildPageCache(); break;
        case kPageKeys: page = buildPageKeys(); break;
        default: page = buildPageAbout(); break;
    }
    pageLayout_->addWidget(page);
    pageLayout_->addStretch(1);
    if (scroll_) scroll_->verticalScrollBar()->setValue(0);
}

// ------------------------------------------------------------- 01 通用

QWidget* SettingsWindow::buildPageGeneral() {
    auto* page = new QWidget(this);
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(dim::space_lg);
    lay->addWidget(MakeHeader(page, T("W-2"), T("W-2s")));

    // 语言
    QFrame* c1 = MakeCard(page);
    auto* sel = new Select(c1);
    sel->addItem(T("LANG-1o1"), int(Lang::Follow));
    sel->addItem(i18n::NativeName(Lang::ZhHans), int(Lang::ZhHans));
    sel->addItem(i18n::NativeName(Lang::ZhHant), int(Lang::ZhHant));
    sel->addItem(i18n::NativeName(Lang::Ja), int(Lang::Ja));
    sel->addItem(i18n::NativeName(Lang::En), int(Lang::En));
    sel->addItem(i18n::NativeName(Lang::It), int(Lang::It));
    sel->setCurrentIndex(int(Config::Get().lang));
    connect(sel, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this, sel](int i) { applyLanguageChoice(i); });

    QString langDesc = T("LANG-1d");
    if (Config::Get().lang == Lang::Follow) {
        langDesc += FillBracket(T("LANG-1c"), i18n::NativeName(i18n::Current()));
    }
    CardLayout(c1)->addWidget(MakeRow(c1, T("LANG-1"), langDesc, sel));
    lay->addWidget(c1);

    // 主题
    QFrame* c2 = MakeCard(page);
    auto* themeBlock = new QWidget(c2);
    auto* tb = new QVBoxLayout(themeBlock);
    tb->setContentsMargins(0, 0, 0, 0);
    tb->setSpacing(dim::space_xs);

    auto* themeLabel = new QLabel(T("AP-1"), themeBlock);
    themeLabel->setObjectName(QStringLiteral("RowLabel"));
    themeLabel->setFont(UiFont(dim::font_size_body_lg, QFont::DemiBold));
    tb->addWidget(themeLabel);

    auto* themeDesc = new QLabel(T("AP-1d"), themeBlock);
    themeDesc->setObjectName(QStringLiteral("RowDesc"));
    themeDesc->setFont(UiFont(dim::font_size_caption));
    themeDesc->setWordWrap(true);
    tb->addWidget(themeDesc);
    tb->addSpacing(dim::space_sm);

    auto* picker = new ThemePicker(themeBlock);
    picker->setSelected(int(Config::Get().theme));
    picker->onPick = [this](int i) { applyThemeChoice(i); };
    tb->addWidget(picker, 0, Qt::AlignLeft);
    CardLayout(c2)->addWidget(themeBlock);
    lay->addWidget(c2);

    // 界面缩放
    QFrame* c3 = MakeCard(page);
    auto* scale = new Select(c3);
    scale->addItem(T("LANG-1o1"), int(Scale::Follow));
    scale->addItem(QStringLiteral("100%"), int(Scale::S100));
    scale->addItem(QStringLiteral("125%"), int(Scale::S125));
    scale->addItem(QStringLiteral("150%"), int(Scale::S150));
    scale->setCurrentIndex(int(Config::Get().scale));
    connect(scale, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int i) {
        Config& c = Config::Get();
        c.scale = Scale(i);
        c.Save();
        rebuild();
    });

    const int pct = Config::Get().scale == Scale::S100   ? 100
                    : Config::Get().scale == Scale::S125 ? 125
                    : Config::Get().scale == Scale::S150 ? 150
                                                         : 100;
    QString scaleDesc = T("AP-2d");
    scaleDesc.replace(QStringLiteral("[125%]"), QStringLiteral("%1%").arg(pct));
    // 去掉描述里自带的「· 重启后生效」，把这段单独高亮显示，避免看漏
    const QString warnPhrase = QStringLiteral("\u00b7 ") + T("AP-2r");
    scaleDesc.remove(warnPhrase);
    scaleDesc = scaleDesc.trimmed();
    if (scaleDesc.endsWith(QLatin1Char(' '))) scaleDesc.chop(1);

    CardLayout(c3)->addWidget(MakeRow(c3, T("AP-2"), scaleDesc, scale, T("AP-2r")));
    lay->addWidget(c3);

    return page;
}

void SettingsWindow::applyThemeChoice(int index) {
    Config& c = Config::Get();
    c.theme = static_cast<ThemeMode>(index);
    c.Save();
    ui::SetMode(c.theme);
    if (auto* app = qobject_cast<QApplication*>(QCoreApplication::instance())) ui::Apply(*app);
    if (onTheme_) onTheme_();
    rebuild();
}

void SettingsWindow::applyLanguageChoice(int index) {
    Config& c = Config::Get();
    c.lang = Lang(index);
    c.Save();
    i18n::Set(c.lang);
    rebuild();
    if (onLanguage_) onLanguage_();
}

// --------------------------------------------------------- 02 默认程序

QWidget* SettingsWindow::buildPageDefault() {
    auto* page = new QWidget(this);
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(dim::space_lg);
    lay->addWidget(MakeHeader(page, T("W-4"), T("DF-0s")));

    // 卡片 1：设为默认
    QFrame* c1 = MakeCard(page, T("DF-1"));
    defaultStatus_ = new QLabel(c1);
    defaultStatus_->setFont(UiFont(dim::font_size_body_lg, QFont::DemiBold));
    CardLayout(c1)->addWidget(defaultStatus_);

    defaultCurrent_ = MakeNote(c1, T("DF-1d"), "RowDesc");
    defaultCurrent_->setObjectName(QStringLiteral("RowDesc"));
    CardLayout(c1)->addWidget(defaultCurrent_);

    auto* btnRow = new QHBoxLayout();
    btnRow->setSpacing(dim::space_sm);
    auto* setDefault = MakeButton(c1, deflt::RegisteredWithWindows() ? T("DF-2") : T("DF-2u"),
                                  "primary");
    connect(setDefault, &QPushButton::clicked, this, [this] {
        if (!deflt::RegisteredWithWindows()) deflt::RegisterAsHandler();
        deflt::OpenDefaultAppsSettings();
    });
    btnRow->addWidget(setDefault);
    auto* refresh = MakeButton(c1, T("FA-2"));
    connect(refresh, &QPushButton::clicked, this, [this] {
        refreshDefaultState();
        rebuild();
    });
    btnRow->addWidget(refresh);
    btnRow->addStretch(1);
    CardLayout(c1)->addSpacing(dim::space_xs);
    CardLayout(c1)->addLayout(btnRow);
    lay->addWidget(c1);

    // 卡片 2：九种格式当前打开方式
    QFrame* c2 = MakeCard(page, T("FA-0"));
    auto* table = new QWidget(c2);
    auto* grid = new QGridLayout(table);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(dim::space_md);
    grid->setVerticalSpacing(2);
    grid->setColumnStretch(1, 1);

    auto header = [&](const QString& text, int col, bool right) {
        auto* h = new QLabel(text, table);
        h->setObjectName(QStringLiteral("TableHeader"));
        h->setFont(UiFont(dim::font_size_caption, QFont::DemiBold));
        if (right) h->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        grid->addWidget(h, 0, col);
    };
    header(T("FA-0a"), 0, false);
    header(T("FA-0b"), 1, false);
    header(T("FA-0c"), 2, true);

    int row = 1;
    for (const auto& f : deflt::ProbeFormats()) {
        auto* ext = new QLabel(f.ext, table);
        ext->setObjectName(QStringLiteral("TableMono"));
        ext->setFixedWidth(76);

        auto* app = new QLabel(f.appName.isEmpty() ? QStringLiteral("\u2014") : f.appName, table);
        app->setObjectName(QStringLiteral("TableValue"));
        app->setFont(UiFont(dim::font_size_body));

        QString stateText;
        QString glyph;
        const char* obj = "TableNone";
        switch (f.state) {
            case deflt::AppState::Ours:
                stateText = StripGlyph(T("FA-ok"));
                obj = "TableOk";
                glyph = QStringLiteral("\u2713 ");
                break;
            case deflt::AppState::Other:
                stateText = StripGlyph(T("FA-other"));
                obj = "TableOther";
                glyph = QStringLiteral("\u25b3 ");
                break;
            case deflt::AppState::None:
            default:
                stateText = StripGlyph(T("FA-none"));
                obj = "TableNone";
                glyph = QStringLiteral("\u25c7 ");
                break;
        }
        auto* st = new QLabel(glyph + stateText, table);
        st->setObjectName(QString::fromLatin1(obj));
        st->setFont(UiFont(dim::font_size_caption));
        st->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        st->setFixedWidth(120);

        grid->addWidget(ext, row, 0);
        grid->addWidget(app, row, 1);
        grid->addWidget(st, row, 2);
        ++row;
    }
    CardLayout(c2)->addWidget(table);
    CardLayout(c2)->addWidget(MakeNote(c2, T("FA-note"), "RowDesc"));
    lay->addWidget(c2);

    // 卡片 3：缩略图扩展
    QFrame* c3 = MakeCard(page);
    thumbStatus_ = new QLabel(c3);
    thumbStatus_->setFont(UiFont(dim::font_size_caption));

    auto* box = new QWidget(c3);
    auto* bl = new QHBoxLayout(box);
    bl->setContentsMargins(0, 0, 0, 0);
    bl->setSpacing(dim::space_sm);
    bl->addWidget(thumbStatus_);

    const bool reg = deflt::ThumbnailRegistered();
    auto* thumbBtn = MakeButton(c3, reg ? T("FA-rb0") : T("FA-rb1"));
    connect(thumbBtn, &QPushButton::clicked, this, [this, reg] {
        if (reg) {
            ConfirmDialog dlg(this, T("D-unreg-t"), T("D-unreg-b"), T("D-unreg-ok"), true);
            if (dlg.exec() != QDialog::Accepted) return;
            deflt::UnregisterThumbnail();
            rebuild();
            showToast(T("W-9"), true);
        } else {
            if (deflt::RegisterThumbnail()) {
                rebuild();
                showToast(T("FA-rdone"), true);
            } else {
                showToast(T("FA-rerr"), false);
            }
        }
    });
    bl->addWidget(thumbBtn);
    CardLayout(c3)->addWidget(MakeRow(c3, T("FA-3"), T("FA-3d"), box));
    lay->addWidget(c3);

    refreshDefaultState();
    refreshThumbState();
    return page;
}

void SettingsWindow::refreshDefaultState() {
    if (!defaultStatus_) return;
    QString current;
    const deflt::DefaultState st = deflt::ProbeDefaultState(&current);
    const ui::Theme& t = ui::Current();

    QString glyph = QStringLiteral("\u25c7 ");
    QString text;
    QColor color = ui::C(t.text_primary);
    switch (st) {
        case deflt::DefaultState::IsDefault:
            glyph = QStringLiteral("\u2713 ");
            text = StripGlyph(T("DF-ok"));
            color = ui::C(t.state_ok);
            break;
        case deflt::DefaultState::Partial:
            glyph = QStringLiteral("\u25b3 ");
            text = StripGlyph(T("DF-part"));
            color = ui::C(t.state_warn);
            break;
        case deflt::DefaultState::NotRegistered:
            glyph = QStringLiteral("\u25b3 ");
            text = StripGlyph(T("DF-unreg"));
            color = ui::C(t.state_warn);
            break;
        case deflt::DefaultState::NotDefault:
        default:
            glyph = QStringLiteral("\u25c7 ");
            text = FillBracket(StripGlyph(T("DF-none")),
                               current.isEmpty() ? QStringLiteral("\u2014") : current);
            break;
    }
    defaultStatus_->setText(glyph + text);
    defaultStatus_->setStyleSheet(QStringLiteral("color:%1;font-size:%2px;font-weight:600;")
                                     .arg(color.name())
                                     .arg(dim::font_size_body_lg));
}

void SettingsWindow::refreshThumbState() {
    if (!thumbStatus_) return;
    const bool reg = deflt::ThumbnailRegistered();
    thumbStatus_->setText(StripGlyph(reg ? T("FA-r1") : T("FA-r0")));
    thumbStatus_->setStyleSheet(
        QStringLiteral("color:%1;font-size:%2px;")
            .arg(ui::C(reg ? ui::Current().state_ok : ui::Current().text_tertiary).name())
            .arg(dim::font_size_caption));
}

// ------------------------------------------------------------- 03 百科

void SettingsWindow::doCheckUpdate(std::function<void()> done) {
    auto* checker = new v233::updater::Checker(this);

    connect(checker, &v233::updater::Checker::upToDate, this,
            [this, checker, done](const QString& remote) {
                checker->deleteLater();
                QMessageBox::information(this, T("UP-1"),
                                         updater::VersionMessage(remote, updater::CurrentVersion()));
                done();
            });

    connect(checker, &v233::updater::Checker::failed, this,
            [this, checker, done](const QString& msg) {
                checker->deleteLater();
                QMessageBox::warning(this, T("UP-1"), msg);
                done();
            });

    connect(checker, &v233::updater::Checker::updateAvailable, this,
            [this, checker, done](const v233::updater::ReleaseInfo& info) {
                checker->deleteLater();
                const auto ret = QMessageBox::question(
                    this, T("UP-1"),
                    QStringLiteral("%1\n\n%2\n\n%3")
                        .arg(updater::VersionMessage(info.version, updater::CurrentVersion()),
                             info.notes.isEmpty() ? QString() : info.notes, T("UP-7")),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
                if (ret != QMessageBox::Yes) {
                    done();
                    return;
                }

                auto* dl = new v233::updater::Downloader(this);
                auto* prog = new QProgressDialog(T("UP-5"), QString(), 0, 100, this);
                prog->setWindowTitle(T("UP-1"));
                prog->setWindowModality(Qt::WindowModal);
                prog->setMinimumDuration(0);
                prog->setCancelButton(nullptr);
                prog->setValue(0);

                connect(dl, &v233::updater::Downloader::progress, this,
                        [prog](qint64 got, qint64 total) {
                            if (total > 0) prog->setValue(int(got * 100 / total));
                        });
                connect(dl, &v233::updater::Downloader::failed, this,
                        [this, dl, prog, done](const QString& msg) {
                            prog->close();
                            prog->deleteLater();
                            dl->deleteLater();
                            QMessageBox::warning(this, T("UP-1"), msg);
                            done();
                        });
                connect(dl, &v233::updater::Downloader::finished, this,
                        [this, dl, prog, done](const QString& path) {
                            prog->close();
                            prog->deleteLater();
                            dl->deleteLater();
                            QString err;
                            if (!v233::updater::RunInstaller(path, &err)) {
                                QMessageBox::warning(this, T("UP-1"), err);
                                done();
                                return;
                            }
                            QMessageBox::information(this, T("UP-1"), T("UP-6"));
                            done();
                            // 退出主程序，安装包才能覆盖 exe（Inno 会等进程结束）
                            QCoreApplication::quit();
                        });
                dl->start(info);
            });

    checker->check(branding::Get().updateUrl);
}

QWidget* SettingsWindow::buildPageOpenWith() {    auto* page = new QWidget(this);
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(dim::space_lg);
    lay->addWidget(MakeHeader(page, T("OW-0"), T("OW-0s")));
    lay->addWidget(MakeNote(page, T("OW-note"), "Caption"));

    QFrame* card = MakeCard(page);

    // 表头：格式 / 当前程序 / 操作
    auto* head = new QWidget(card);
    auto* hl = new QHBoxLayout(head);
    hl->setContentsMargins(0, 0, 0, 0);
    hl->setSpacing(dim::space_md);
    auto* h1 = new QLabel(T("OW-fmt"), head);
    h1->setObjectName(QStringLiteral("FieldLabel"));
    h1->setFixedWidth(72);
    hl->addWidget(h1);
    auto* h2 = new QLabel(T("OW-cur"), head);
    h2->setObjectName(QStringLiteral("FieldLabel"));
    hl->addWidget(h2, 1);
    hl->addSpacing(176);
    CardLayout(card)->addWidget(head);

    // 每种格式一行：程序名（或"未安装"）+ 更改… / 恢复自动
    for (const QString& ext : v233::openwith::SupportedExtensions()) {
        auto* row = new QWidget(card);
        auto* rl = new QHBoxLayout(row);
        rl->setContentsMargins(0, 0, 0, 0);
        rl->setSpacing(dim::space_md);

        auto* extLabel = new QLabel(ext, row);
        extLabel->setObjectName(QStringLiteral("TableMono"));
        extLabel->setFixedWidth(72);
        rl->addWidget(extLabel);

        auto* prog = new QLabel(row);
        prog->setObjectName(QStringLiteral("TableValue"));
        prog->setFont(UiFont(dim::font_size_body));
        const auto ed = v233::openwith::Find(ext);
        if (ed.exePath.isEmpty()) {
            prog->setText(T("OW-none"));
            prog->setStyleSheet(QStringLiteral("color:%1;")
                                    .arg(ui::C(ui::Current().text_secondary).name()));
        } else {
            prog->setText(ed.displayName);
            prog->setToolTip(ed.exePath);
        }
        rl->addWidget(prog, 1);

        auto* change = MakeButton(row, T("OW-change"));
        change->setMinimumWidth(80);
        connect(change, &QPushButton::clicked, this, [this, ext, change] {
            QString file;
            const QVector<v233::openwith::EditorCandidate> cands =
                v233::openwith::CandidatesDetailed(ext);
            if (cands.size() >= 2) {
                QMenu menu(this);
                for (const auto& c : cands) {
                    QAction* a = menu.addAction(c.displayName);
                    a->setToolTip(c.exePath);
                    a->setData(c.exePath);
                }
                menu.addSeparator();
                QAction* browse = menu.addAction(T("OW-change"));
                QAction* picked =
                    menu.exec(change->mapToGlobal(change->rect().bottomLeft()));
                if (!picked) return;
                if (picked == browse) {
                    file = QFileDialog::getOpenFileName(this, T("OW-change"), QString(),
                                                        QStringLiteral("*.exe"));
                } else {
                    file = picked->data().toString();
                }
            } else {
                file = QFileDialog::getOpenFileName(this, T("OW-change"), QString(),
                                                    QStringLiteral("*.exe"));
            }
            if (file.isEmpty()) return;
            v233::openwith::SetUserOverride(ext, file);
            setPage(page_);  // 重建当前页
        });
        rl->addWidget(change);

        auto* autoBtn = MakeButton(row, T("OW-auto"), "flat");
        autoBtn->setMinimumWidth(80);
        autoBtn->setEnabled(!v233::openwith::UserOverride(ext).isEmpty());
        connect(autoBtn, &QPushButton::clicked, this, [this, ext] {
            v233::openwith::ClearUserOverride(ext);
            setPage(page_);
        });
        rl->addWidget(autoBtn);

        CardLayout(card)->addWidget(row);
    }
    lay->addWidget(card);

    auto* redetect = MakeButton(page, T("OW-detect"));
    connect(redetect, &QPushButton::clicked, this, [this] { setPage(page_); });
    lay->addWidget(redetect);

    return page;
}

QWidget* SettingsWindow::buildPageMcp() {
    auto* page = new QWidget(this);
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(dim::space_lg);
    lay->addWidget(MakeHeader(page, T("MCP-0"), T("MCP-0s")));

    // ---- 连接状态
    QFrame* stCard = MakeCard(page, T("MCP-st-title"));
    mcpStatus_ = new QLabel(stCard);
    mcpStatus_->setFont(UiFont(dim::font_size_body_lg, QFont::DemiBold));
    mcpStatus_->setWordWrap(true);
    CardLayout(stCard)->addWidget(mcpStatus_);
    mcpDetail_ = MakeNote(stCard, QString(), "RowDesc");
    mcpCall_ = MakeNote(stCard, QString(), "RowDesc");
    mcpVersion_ = MakeNote(stCard, QString(), "Footnote");
    CardLayout(stCard)->addWidget(mcpDetail_);
    CardLayout(stCard)->addWidget(mcpCall_);
    CardLayout(stCard)->addWidget(mcpVersion_);
    {
        auto* row = new QHBoxLayout();
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(dim::space_sm);
        auto* refresh = MakeButton(stCard, T("MCP-refresh"));
        connect(refresh, &QPushButton::clicked, this, [this] { refreshMcpState(); });
        row->addWidget(refresh);
        row->addStretch(1);
        CardLayout(stCard)->addLayout(row);
    }
    lay->addWidget(stCard);

    // ---- 接入客户端
    QFrame* access = MakeCard(page, T("MCP-access-title"));
    CardLayout(access)->addWidget(MakeNote(access, T("MCP-access-steps"), "RowDesc"));

    auto configText = [] {
        QJsonObject server;
        server.insert(QStringLiteral("command"),
                      QDir::toNativeSeparators(mcpctl::McpExePath()));
        QJsonObject servers;
        servers.insert(QStringLiteral("233view"), server);
        QJsonObject root;
        root.insert(QStringLiteral("mcpServers"), servers);
        return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Indented));
    };
    auto copyConfig = [this, configText] {
        QGuiApplication::clipboard()->setText(configText());
        showToast(T("MCP-copied"), true);
    };
    auto* grid = new QGridLayout();
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(dim::space_sm);
    grid->setVerticalSpacing(dim::space_sm);
    auto* copyClaude = MakeButton(access, T("MCP-copy-claude"));
    connect(copyClaude, &QPushButton::clicked, this, copyConfig);
    auto* copyCursor = MakeButton(access, T("MCP-copy-cursor"));
    connect(copyCursor, &QPushButton::clicked, this, copyConfig);
    auto* copyGeneric = MakeButton(access, T("MCP-copy-generic"));
    connect(copyGeneric, &QPushButton::clicked, this, copyConfig);
    auto* copyPrompt = MakeButton(access, T("MCP-copy-prompt"));
    connect(copyPrompt, &QPushButton::clicked, this, [this] {
        QGuiApplication::clipboard()->setText(T("MCP-prompt"));
        showToast(T("MCP-prompt-copied"), true);
    });
    grid->addWidget(copyClaude, 0, 0);
    grid->addWidget(copyCursor, 0, 1);
    grid->addWidget(copyGeneric, 1, 0);
    grid->addWidget(copyPrompt, 1, 1);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(1, 1);
    CardLayout(access)->addLayout(grid);
    {
        auto* pathRow = new QWidget(access);
        auto* pl = new QHBoxLayout(pathRow);
        pl->setContentsMargins(0, 0, 0, 0);
        pl->setSpacing(dim::space_sm);
        auto* pathTitle = new QLabel(T("MCP-path"), pathRow);
        pathTitle->setObjectName(QStringLiteral("RowDesc"));
        pathTitle->setFont(UiFont(dim::font_size_caption));
        mcpPath_ = new QLabel(QDir::toNativeSeparators(mcpctl::McpExePath()), pathRow);
        mcpPath_->setObjectName(QStringLiteral("TableMono"));
        mcpPath_->setFont(UiFont(dim::font_size_caption));
        mcpPath_->setWordWrap(true);
        mcpPath_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        pl->addWidget(pathTitle);
        pl->addWidget(mcpPath_, 1);
        CardLayout(access)->addWidget(pathRow);
    }
    lay->addWidget(access);

    // ---- 能力说明
    QFrame* toolsCard = MakeCard(page, T("MCP-tools-title"));
    CardLayout(toolsCard)->addWidget(MakeNote(toolsCard, T("MCP-tools-body"), "RowDesc"));
    lay->addWidget(toolsCard);

    // ---- 权限开关
    QFrame* perm = MakeCard(page, T("MCP-switches-title"));
    auto* cbEnabled = new QCheckBox(perm);
    cbEnabled->setChecked(mcpctl::Enabled());
    cbEnabled->setFont(UiFont(dim::font_size_body));
    cbEnabled->setAccessibleName(T("MCP-enabled"));
    connect(cbEnabled, &QCheckBox::toggled, this, [this](bool on) {
        mcpctl::SetEnabled(on);
        showToast(T("MCP-saved"), true);
        refreshMcpState();
    });
    CardLayout(perm)->addWidget(
        MakeRow(perm, T("MCP-enabled"), T("MCP-enabled-desc"), cbEnabled));

    auto* cbWrite = new QCheckBox(perm);
    cbWrite->setChecked(mcpctl::AllowWrite());
    cbWrite->setFont(UiFont(dim::font_size_body));
    cbWrite->setAccessibleName(T("MCP-write"));
    connect(cbWrite, &QCheckBox::toggled, this, [this](bool on) {
        mcpctl::SetAllowWrite(on);
        showToast(T("MCP-saved"), true);
        refreshMcpState();
    });
    CardLayout(perm)->addWidget(
        MakeRow(perm, T("MCP-write"), T("MCP-write-desc"), cbWrite));
    lay->addWidget(perm);

    // ---- 最近改动
    QFrame* recent = MakeCard(page, T("MCP-recent-title"));
    mcpHistory_ = new QLabel(recent);
    mcpHistory_->setObjectName(QStringLiteral("RowDesc"));
    mcpHistory_->setFont(UiFont(dim::font_size_caption));
    mcpHistory_->setWordWrap(true);
    mcpHistory_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    CardLayout(recent)->addWidget(mcpHistory_);
    {
        auto* row = new QHBoxLayout();
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(dim::space_sm);
        mcpUndoBtn_ = MakeButton(recent, T("MCP-undo"));
        connect(mcpUndoBtn_, &QPushButton::clicked, this, [this] {
            QString summary;
            QString err;
            if (mcpctl::UndoLast(&summary, &err)) {
                reloadFromSettings();
                showToast(T("MCP-undo-done"), true);
            } else {
                showToast(FillBracket(T("MCP-undo-fail"), err), false);
            }
        });
        row->addWidget(mcpUndoBtn_);
        row->addStretch(1);
        CardLayout(recent)->addLayout(row);
    }
    lay->addWidget(recent);

    // ---- 常见问题
    QFrame* faq = MakeCard(page, T("MCP-faq-title"));
    CardLayout(faq)->addWidget(MakeNote(faq, T("MCP-faq-body"), "RowDesc"));
    lay->addWidget(faq);

    refreshMcpState();
    return page;
}

void SettingsWindow::refreshMcpState() {
    if (!mcpStatus_) return;
    const ui::Theme& th = ui::Current();
    const agentpipe::Status st = agentpipe::GetStatus();

    QString statusText;
    QString detailText;
    QColor color = ui::C(th.text_secondary);
    QString callText;

    if (!mcpctl::Enabled()) {
        statusText = T("MCP-st-disabled");
        detailText = T("MCP-st-disabled-detail");
        color = ui::C(th.text_tertiary);
    } else if (st.active > 0) {
        const QString client = st.client.isEmpty() ? QStringLiteral("AI 客户端") : st.client;
        statusText = FillBracket(T("MCP-st-connected"), client);
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const QString since = FormatSpan(now - st.connectedAtMs);
        const QString lastAgo = st.lastCallMs > 0
                                    ? FormatSpan(now - st.lastCallMs)
                                    : QStringLiteral("\u2014");
        detailText = FillBrackets(T("MCP-st-connected-detail"), {since, lastAgo});
        if (st.lastCallMs > 0) {
            callText = FillBrackets(T("MCP-st-lastcall"),
                                    {st.lastTool, FormatSpan(now - st.lastCallMs)});
        } else {
            callText = T("MCP-st-nocall");
        }
        color = ui::C(th.state_ok);
    } else {
        const QStringList clients = mcpctl::ConfiguredClients();
        if (!clients.isEmpty()) {
            statusText = T("MCP-st-configured");
            detailText = FillBracket(T("MCP-st-configured-detail"),
                                     clients.join(QStringLiteral(" / ")));
        } else {
            statusText = T("MCP-st-none");
            detailText = T("MCP-st-none-detail");
        }
        color = ui::C(th.text_tertiary);
    }

    mcpStatus_->setText(statusText);
    mcpStatus_->setStyleSheet(QStringLiteral("color:%1;font-size:%2px;font-weight:600;")
                                  .arg(color.name())
                                  .arg(dim::font_size_body_lg));
    if (mcpDetail_) mcpDetail_->setText(detailText);
    if (mcpCall_) mcpCall_->setText(callText);
    if (mcpVersion_) {
        const QString mcpVer = st.version.isEmpty() ? QStringLiteral("\u2014") : st.version;
        const QString toolCount =
            st.active > 0 ? QString::number(st.tools) : QStringLiteral("\u2014");
        mcpVersion_->setText(FillBrackets(
            T("MCP-st-version"),
            {QString::fromLatin1(V233_VERSION_STRING), mcpVer, toolCount}));
    }
    if (mcpHistory_ && mcpUndoBtn_) {
        const QVector<mcpctl::HistoryEntry> hist = mcpctl::History();
        if (hist.isEmpty()) {
            mcpHistory_->setText(T("MCP-recent-none"));
            mcpUndoBtn_->setEnabled(false);
        } else {
            const mcpctl::HistoryEntry& e = hist.last();
            const QString when =
                QDateTime::fromString(e.time, Qt::ISODate).toLocalTime().toString(
                    QStringLiteral("yyyy-MM-dd HH:mm"));
            mcpHistory_->setText(QStringLiteral("%1  %2").arg(when, e.summary));
            mcpUndoBtn_->setEnabled(true);
        }
    }
}

QWidget* SettingsWindow::buildPageWiki() {
    auto* page = new QWidget(this);
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(dim::space_lg);
    lay->addWidget(MakeHeader(page, T("W-11"), T("WK-0s")));

    QFrame* c1 = MakeCard(page);
    const bool has = wiki::Available();
    wikiState_ = MakeNote(c1, has ? T("WK-1") : T("WK-miss"), has ? "RowDesc" : "Footnote");
    wikiState_->setObjectName(has ? QStringLiteral("RowDesc") : QStringLiteral("RowDescWarn"));
    wikiState_->setStyleSheet(QStringLiteral("color:%1;font-size:%2px;")
                                  .arg(ui::C(has ? ui::Current().text_secondary
                                                 : ui::Current().state_danger).name())
                                  .arg(dim::font_size_caption));
    CardLayout(c1)->addWidget(wikiState_);

    auto* btnRow = new QHBoxLayout();
    btnRow->setSpacing(dim::space_sm);
    auto* open = MakeButton(c1, T("WK-2"), "primary");
    connect(open, &QPushButton::clicked, this, [this] {
        if (!wiki::OpenIndex()) {
            rebuild();
            showToast(T("WK-miss"), false);
        }
    });
    btnRow->addWidget(open);
    auto* folder = MakeButton(c1, T("WK-3"));
    connect(folder, &QPushButton::clicked, this, [this] {
        if (!wiki::OpenFolder()) {
            rebuild();
            showToast(T("WK-miss"), false);
        }
    });
    btnRow->addWidget(folder);
    btnRow->addStretch(1);
    CardLayout(c1)->addSpacing(dim::space_xs);
    CardLayout(c1)->addLayout(btnRow);
    lay->addWidget(c1);

    // 九条格式卡（两列）
    QFrame* c2 = MakeCard(page);
    auto* grid = new QGridLayout();
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(dim::space_lg);
    grid->setVerticalSpacing(2);

    static const char* kFmt[9][2] = {{"PS", "psd"},  {"PSB", "psb"}, {"AI", "ai"},
                                     {"PDF", "pdf"}, {"EPS", "eps"}, {"SVG", "svg"},
                                     {"ASE", "ase"}, {"SAI", "sai"}, {"FBX", "fbx"}};
    for (int i = 0; i < 9; ++i) {
        const badge::FormatStyle* style = FormatStyleFor(kFmt[i][0]);
        const uint32_t fg = style ? style->fg : 0xFFE8E8EAu;
        const uint32_t bg = style ? style->bg : 0xFF2E2E34u;

        auto* rowW = new QWidget(c2);
        rowW->setObjectName(QStringLiteral("FormatRow"));
        rowW->setAttribute(Qt::WA_StyledBackground, true);
        auto* rl = new QHBoxLayout(rowW);
        rl->setContentsMargins(0, 8, 10, 8);
        rl->setSpacing(dim::space_sm);
        rl->addWidget(new Badge(QString::fromLatin1(kFmt[i][0]), fg, bg, rowW));

        auto* textCol = new QVBoxLayout();
        textCol->setContentsMargins(0, 0, 0, 0);
        textCol->setSpacing(2);
        auto* name = new QLabel(QString::fromLatin1(kFmt[i][0]), rowW);
        name->setObjectName(QStringLiteral("FormatName"));
        name->setFont(UiFont(dim::font_size_body_lg, QFont::DemiBold));
        textCol->addWidget(name);
        auto* use = new QLabel(T(kFmt[i][0]), rowW);
        use->setWordWrap(true);
        use->setObjectName(QStringLiteral("FormatUse"));
        use->setFont(UiFont(dim::font_size_caption));
        textCol->addWidget(use);
        rl->addLayout(textCol, 1);

        auto* link = new LinkLabel(T("WK-view") + QStringLiteral(" \u203a"), rowW);
        const QString ext = QString::fromLatin1(kFmt[i][1]);
        link->onClick = [this, ext] {
            if (!wiki::OpenPage(ext)) showToast(T("WK-miss"), false);
        };
        rl->addWidget(link, 0, Qt::AlignVCenter);

        grid->addWidget(rowW, i / 2, i % 2);
    }
    CardLayout(c2)->addLayout(grid);
    CardLayout(c2)->addSpacing(dim::space_xs);
    CardLayout(c2)->addWidget(MakeNote(c2, T("WK-foot"), "Footnote"));
    lay->addWidget(c2);
    return page;
}

// ------------------------------------------------------------- 04 缓存

QWidget* SettingsWindow::buildPageCache() {
    auto* page = new QWidget(this);
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(dim::space_lg);
    lay->addWidget(MakeHeader(page, T("W-3"), T("W-3s")));

    auto* shell = MakeCard(page);
    auto* row = new QHBoxLayout();
    row->setSpacing(dim::space_lg);
    auto* text = new QVBoxLayout();
    text->setSpacing(4);
    auto* title = MakeNote(shell, T("CA-ex-title"), "RowLabel");
    title->setFont(UiFont(dim::font_size_body_lg, QFont::DemiBold));
    text->addWidget(title);
    text->addWidget(MakeNote(shell, T("CA-ex-note"), "RowDesc"));
    row->addLayout(text, 1);
    explorerButton_ = MakeButton(shell, T("CA-ex-btn"), "primary");
    explorerButton_->setObjectName(QStringLiteral("RefreshExplorerThumbnails"));
    explorerButton_->setAutoDefault(false);
    explorerButton_->setAccessibleDescription(T("CA-ex-note"));
    connect(explorerButton_, &QPushButton::clicked, this, &SettingsWindow::startExplorerRefresh);
    row->addWidget(explorerButton_, 0, Qt::AlignVCenter);
    CardLayout(shell)->addLayout(row);
    explorerMessage_ = MakeNote(shell, QString(), "ExplorerRefreshStatus");
    CardLayout(shell)->addWidget(explorerMessage_);
    updateExplorerRefreshUi();
    lay->addWidget(shell);

    // 位置
    QFrame* c1 = MakeCard(page);
    auto* box = new QWidget(c1);
    auto* bl = new QHBoxLayout(box);
    bl->setContentsMargins(0, 0, 0, 0);
    bl->setSpacing(dim::space_sm);
    auto* path = new QLineEdit(QDir::toNativeSeparators(Config::CacheDir()), box);
    path->setReadOnly(true);
    path->setObjectName(QStringLiteral("PathField"));
    path->setFixedHeight(dim::size_control_height);
    path->setFont(UiFont(dim::font_size_caption));
    bl->addWidget(path, 1);
    auto* openDir = MakeButton(box, T("CA-1b"));
    connect(openDir, &QPushButton::clicked, this, [] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(Config::CacheDir()));
    });
    bl->addWidget(openDir);
    CardLayout(c1)->addWidget(MakeRow(c1, T("CA-1"), T("CA-1d"), box, {}, true));
    lay->addWidget(c1);

    // 占用
    QFrame* c2 = MakeCard(page);
    auto* grid = new QGridLayout();
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(dim::space_md);
    grid->setVerticalSpacing(6);
    grid->setColumnStretch(0, 1);

    const char* labels[3] = {"CA-2", "CA-3", "CA-4"};
    for (int i = 0; i < 3; ++i) {
        auto* lbl = new QLabel(T(labels[i]), c2);
        lbl->setObjectName(QStringLiteral("RowLabel"));
        lbl->setFont(UiFont(dim::font_size_body_lg, QFont::DemiBold));
        cacheUsage_[i] = new QLabel(QStringLiteral("\u2026"), c2);
        cacheUsage_[i]->setObjectName(QStringLiteral("TableMono"));
        cacheUsage_[i]->setFont(UiFont(dim::font_size_caption));
        cacheUsage_[i]->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        grid->addWidget(lbl, i, 0);
        grid->addWidget(cacheUsage_[i], i, 1);

        if (i == 0) {
            auto* clear = MakeButton(c2, T("CA-2b"), "danger");
            connect(clear, &QPushButton::clicked, this, [this] {
                const auto usage = cache::Usage(Config::CacheDir());
                QString body = T("D-clear-b");
                body = body.replace(QStringLiteral("[37]"), QString::number(usage.second));
                body = body.replace(QStringLiteral("[128.4 MB]"), HumanSize(usage.first));
                ConfirmDialog dlg(this, T("D-clear-t"), body, T("D-clear-ok"), true);
                if (dlg.exec() != QDialog::Accepted) return;
                const auto remaining = cache::Trim(Config::CacheDir(), 0, true);
                refreshCacheUsage();
                showToast(remaining == 0 ? T("CA-done") : T("CA-busy"), remaining == 0);
            });
            grid->addWidget(clear, i, 2);
        } else if (i == 1) {
            auto* openLogs = MakeButton(c2, T("CA-3b"));
            connect(openLogs, &QPushButton::clicked, this, [] {
                // 日志目录在首条日志写出前并不存在；不补建的话
                // QDesktopServices 静默失败，按钮像"点了没反应"。
                const QString dir = Config::LogDir();
                if (!QDir(dir).exists()) QDir().mkpath(dir);
                QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
            });
            grid->addWidget(openLogs, i, 2);
        }
    }
    // 合计行上方一条细分隔线（画板里唯一的分隔线）
    auto* rule = new QFrame(c2);
    rule->setFixedHeight(1);
    rule->setStyleSheet(QStringLiteral("background:%1;").arg(ui::C(ui::Current().border_strong).name()));
    CardLayout(c2)->addLayout(grid);
    CardLayout(c2)->addWidget(rule);
    lay->addWidget(c2);

    // 自动清理上限
    QFrame* c3 = MakeCard(page);
    auto* cap = new Select(c3);
    const int caps[5] = {256, 512, 1024, 2048, 0};
    const char* capText[4] = {"256 MB", "512 MB", "1 GB", "2 GB"};
    for (int i = 0; i < 4; ++i) cap->addItem(QString::fromLatin1(capText[i]), caps[i]);
    cap->addItem(T("CA-5o5"), 0);
    const int cur = Config::Get().cacheCapMb;
    const int idx = cur == 0 ? 4 : (cur <= 256 ? 0 : cur <= 512 ? 1 : cur <= 1024 ? 2 : 3);
    cap->setCurrentIndex(idx);
    connect(cap, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, cap](int i) {
        Config& c = Config::Get();
        c.cacheCapMb = cap->itemData(i).toInt();
        c.Save();
        rebuild();  // refreshCacheUsage trims and measures on a worker.
    });
    CardLayout(c3)->addWidget(MakeRow(c3, T("CA-5"), T("CA-5d"), cap, {}, true));
    if (cur == 0) {
        auto* warn = MakeNote(c3, T("CA-5w"), "RowDescWarn");
        warn->setObjectName(QStringLiteral("RowDescWarn"));
        warn->setStyleSheet(QStringLiteral("color:%1;font-size:%2px;")
                                .arg(ui::C(ui::Current().state_warn).name())
                                .arg(dim::font_size_caption));
        CardLayout(c3)->addWidget(warn);
    }
    lay->addWidget(c3);

    refreshCacheUsage();
    return page;
}

void SettingsWindow::startExplorerRefresh() {
    if (explorerResult_.state == explorer::State::Running) return;
    explorerResult_ = {explorer::State::Running};
    updateExplorerRefreshUi();

    // The page can be rebuilt while the worker is running (theme/language changes).
    // Only the window owns the watcher. No widget crosses the thread boundary.
    auto* task = new QFutureWatcher<explorer::Result>(this);
    connect(task, &QFutureWatcher<explorer::Result>::finished, this, [this, task] {
        explorerResult_ = task->result();
        task->deleteLater();
        updateExplorerRefreshUi();
        log::Info(QStringLiteral("explorer-cache"),
                  QStringLiteral("state=%1 hr=%2 bytesBefore=%3 refreshed=%4")
                      .arg(int(explorerResult_.state)).arg(quint32(explorerResult_.error), 8, 16, QLatin1Char('0'))
                      .arg(explorerResult_.bytesBefore).arg(explorerResult_.viewsRefreshed));
    });
    task->setFuture(QtConcurrent::run(&explorer::ClearAndRefresh));
}

void SettingsWindow::updateExplorerRefreshUi() {
    if (!explorerButton_ || !explorerMessage_) return;
    using State = explorer::State;
    const auto state = explorerResult_.state;
    const bool running = state == State::Running;
    explorerButton_->setEnabled(!running);
    explorerButton_->setText(T(running ? "CA-ex-wait" : "CA-ex-btn"));

    QString message;
    switch (state) {
        case State::Complete: message = T("CA-ex-ok"); break;
        case State::RefreshManually: message = T("CA-ex-manual"); break;
        case State::Busy: message = T("CA-ex-busy"); break;
        case State::Failed:
            message = FillBracket(T("CA-ex-fail"), QStringLiteral("0x%1").arg(
                quint32(explorerResult_.error), 8, 16, QLatin1Char('0')));
            break;
        default: break;
    }
    const auto& palette = ui::Current();
    const auto color = state == State::Complete ? palette.state_ok :
                       state == State::Failed ? palette.state_danger : palette.state_warn;
    explorerMessage_->setStyleSheet(QStringLiteral("color:%1;").arg(ui::C(color).name()));
    explorerMessage_->setText(message);
    explorerMessage_->setVisible(!message.isEmpty());
}

void SettingsWindow::refreshCacheUsage() {
    if (!cacheUsage_[0]) return;
    for (auto* l : cacheUsage_) {
        if (l) l->setText(T("CA-s1"));
    }
    if (cacheWatcher_) {
        cacheWatcher_->disconnect(this);
        cacheWatcher_->deleteLater();
    }
    cacheWatcher_ = new QFutureWatcher<QPair<qint64, int>>(this);
    connect(cacheWatcher_, &QFutureWatcher<QPair<qint64, int>>::finished, this, [this] {
        if (!cacheUsage_[0] || !cacheWatcher_) return;
        const auto usage = cacheWatcher_->result();
        const auto logs = DirUsage(Config::LogDir());
        const auto fill = [](QString tmpl, qint64 bytes, int files) {
            tmpl.replace(QStringLiteral("[37]"), QString::number(files));
            tmpl.replace(QStringLiteral("[128.4 MB]"), HumanSize(bytes));
            return tmpl;
        };
        cacheUsage_[0]->setText(fill(T("CA-2v"), usage.first, usage.second));
        cacheUsage_[1]->setText(fill(T("CA-2v"), logs.first, logs.second));
        cacheUsage_[2]->setText(HumanSize(usage.first + logs.first));
    });
    const QString root = Config::CacheDir();
    const int limit = Config::Get().cacheCapMb;
    cacheWatcher_->setFuture(QtConcurrent::run([root, limit] {
        if (limit > 0) cache::Trim(root, qint64(limit) * 1024 * 1024);
        return cache::Usage(root);
    }));
}

// ----------------------------------------------------------- 05 快捷键

QWidget* SettingsWindow::buildPageKeys() {
    auto* page = new QWidget(this);
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(dim::space_lg);
    lay->addWidget(MakeHeader(page, T("W-5"), T("W-5s")));

    QFrame* card = MakeCard(page);
    QVBoxLayout* col = CardLayout(card);
    for (const ShortcutGroup& g : shortcuts_) {
        auto* title = new QLabel(T(g.titleId.toUtf8().constData()), card);
        title->setObjectName(QStringLiteral("TableHeader"));
        title->setFont(UiFont(dim::font_size_caption, QFont::DemiBold));
        col->addWidget(title);

        for (const ShortcutRow& r : g.rows) {
            auto* w = new QWidget(card);
            auto* rl = new QHBoxLayout(w);
            rl->setContentsMargins(0, 0, 0, 0);
            rl->setSpacing(dim::space_xs);
            auto* name = new QLabel(T(r.nameId.toUtf8().constData()), w);
            name->setObjectName(QStringLiteral("TableValue"));
            name->setFont(UiFont(dim::font_size_body));
            rl->addWidget(name, 1);
            const QStringList parts = r.keys.split(QLatin1Char('+'), Qt::SkipEmptyParts);
            for (const QString& p : parts) rl->addWidget(MakeKbd(w, p.trimmed()));
            col->addWidget(w);
        }
        col->addSpacing(dim::space_sm);
    }
    col->addWidget(MakeNote(card, T("KS-note"), "Footnote"));
    lay->addWidget(card);
    return page;
}

// ------------------------------------------------------------- 06 关于

QWidget* SettingsWindow::buildPageAbout() {
    auto* page = new QWidget(this);
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(dim::space_lg);
    lay->addWidget(MakeHeader(page, T("W-6"), QString()));

    // 版本块
    auto* head = new QWidget(page);
    auto* hl = new QHBoxLayout(head);
    hl->setContentsMargins(0, 0, 0, 0);
    hl->setSpacing(dim::space_lg);

    // 应用图标：之前这里是个写着 "233" 的圆角方块占位，没有用真正的 app 图标
    auto* icon = new QLabel(head);
    icon->setFixedSize(52, 52);
    icon->setAlignment(Qt::AlignCenter);
    icon->setPixmap(v233::ui::AppPixmap(52));
    icon->setScaledContents(true);
    hl->addWidget(icon);

    auto* nameCol = new QVBoxLayout();
    nameCol->setContentsMargins(0, 0, 0, 0);
    nameCol->setSpacing(2);
    auto* name = new QLabel(branding::Get().productName, head);
    name->setObjectName(QStringLiteral("AboutName"));
    name->setFont(UiFont(18, QFont::DemiBold));
    nameCol->addWidget(name);

    // 版本号直接格式化，不再依赖文案里的占位符。
    // 原来靠 replace("[1.0.0]") / replace("[20261211]")，构建号是硬编码在
    // i18n 文案里的常量，只要 CMake 没重新配置就不会变，用户看到的就是旧构建号。
    const QString ver = tr("版本 %1（构建 %2）")
                            .arg(QStringLiteral(V233_VERSION_STRING),
                                 QStringLiteral(V233_BUILD_ID));
    auto* verLabel = new QLabel(ver, head);
    verLabel->setObjectName(QStringLiteral("AboutVer"));
    verLabel->setFont(UiFont(dim::font_size_caption));
    nameCol->addWidget(verLabel);
    hl->addLayout(nameCol, 1);
    lay->addWidget(head);

    // 作者 / 邮箱 / 版权
    QFrame* info = MakeCard(page);
    auto kv = [&](const QString& key, QWidget* value, QWidget* action) {
        auto* w = new QWidget(info);
        auto* rl = new QHBoxLayout(w);
        rl->setContentsMargins(0, 0, 0, 0);
        rl->setSpacing(dim::space_md);
        auto* k = new QLabel(key, w);
        k->setObjectName(QStringLiteral("FieldLabel"));
        k->setFixedWidth(84);
        rl->addWidget(k);
        rl->addWidget(value, 1);
        if (action) rl->addWidget(action);
        CardLayout(info)->addWidget(w);
    };

    auto* author = new QLabel(branding::Get().author, info);
    author->setObjectName(QStringLiteral("FieldValue"));
    kv(T("AB-author"), author, nullptr);

    // 鸣谢
    auto* thanks = new QLabel(QStringLiteral("Cindy"), info);
    thanks->setObjectName(QStringLiteral("FieldValue"));
    kv(T("AB-thanks"), thanks, nullptr);

    auto* copyr = new QLabel(branding::Get().copyright, info);
    copyr->setObjectName(QStringLiteral("FieldValue"));
    kv(T("AB-right"), copyr, nullptr);
    lay->addWidget(info);

    // 第三方许可
    QFrame* lic = MakeCard(page);
    auto* licHead = new QWidget(lic);
    auto* lh = new QHBoxLayout(licHead);
    lh->setContentsMargins(0, 0, 0, 0);
    auto* lt = new QLabel(T("AB-lic"), licHead);
    lt->setObjectName(QStringLiteral("RowLabel"));
    lt->setFont(UiFont(dim::font_size_body, QFont::DemiBold));
    lh->addWidget(lt);
    lh->addStretch(1);
    auto* licLink = new LinkLabel(T("AB-lic-all"), licHead);
    licLink->onClick = [] {
        const QString dir = QCoreApplication::applicationDirPath() + QStringLiteral("/licenses");
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo::exists(dir)
                                                          ? dir
                                                          : QCoreApplication::applicationDirPath()));
    };
    lh->addWidget(licLink);
    CardLayout(lic)->addWidget(licHead);

    struct LicRow {
        const char* name;
        const char* lic;
    };
    static const LicRow kLic[] = {
        {"Qt 6", "LGPL-3.0"}, {"PDFium", "BSD-3-Clause"}, {"miniz", "MIT"}, {"ufbx", "MIT"},
        {"Lucide", "ISC / MIT"}};
    auto licRow = [&](const QString& name, const QString& value) {
        auto* w = new QWidget(lic);
        auto* rl = new QHBoxLayout(w);
        rl->setContentsMargins(0, 0, 0, 0);
        auto* n = new QLabel(name, w);
        n->setObjectName(QStringLiteral("TableValue"));
        n->setFont(UiFont(dim::font_size_body));
        rl->addWidget(n, 1);
        auto* l = new QLabel(value, w);
        l->setObjectName(QStringLiteral("TableMono"));
        rl->addWidget(l, 0, Qt::AlignRight);
        CardLayout(lic)->addWidget(w);
    };
    for (const auto& r : kLic) licRow(QString::fromLatin1(r.name), QString::fromLatin1(r.lic));
    licRow(T("AB-self"), branding::Get().licenseLine.isEmpty()
                             ? QStringLiteral("MIT")
                             : branding::Get().licenseLine);
    lay->addWidget(lic);

    // 位置
    QFrame* loc = MakeCard(page, T("AB-loc"));
    struct PathRow {
        const char* id;
        QString path;
        bool isFile;
    };
    const PathRow kPaths[] = {{"AB-loc1", Config::IniPath(), true},
                              {"AB-loc2", Config::CacheDir(), false},
                              {"AB-loc3", Config::LogDir(), false}};
    for (const auto& p : kPaths) {
        auto* w = new QWidget(loc);
        auto* rl = new QHBoxLayout(w);
        rl->setContentsMargins(0, 0, 0, 0);
        rl->setSpacing(dim::space_md);
        auto* k = new QLabel(T(p.id), w);
        k->setObjectName(QStringLiteral("FieldLabel"));
        k->setFixedWidth(64);
        rl->addWidget(k);
        auto* v = new QLabel(QDir::toNativeSeparators(p.path), w);
        v->setObjectName(QStringLiteral("TableMono"));
        v->setFont(UiFont(dim::font_size_caption));
        v->setTextInteractionFlags(Qt::TextSelectableByMouse);
        rl->addWidget(v, 1);
        auto* open = MakeButton(w, T("AB-open"));
        open->setMinimumWidth(56);
        const QString target = p.isFile ? QFileInfo(p.path).absolutePath() : p.path;
        connect(open, &QPushButton::clicked, this, [target, this] {
            // 目录不存在时 QDesktopServices 静默失败，用户看起来就是"按钮失灵"。
            // 三行路径都是懒创建的（配置要等第一次改设置、日志要等第一次写日志），
            // 首测就踩过：必须先把目录补出来再开，且 isFile 行（取 dirname）同样要建。
            if (!QDir(target).exists()) QDir().mkpath(target);
            if (!QDir(target).exists()) {
                showToast(QStringLiteral("目录不存在，也无法创建"), false);
                return;
            }
            if (!QDesktopServices::openUrl(QUrl::fromLocalFile(target))) {
                showToast(QStringLiteral("系统未能打开这个位置"), false);
            }
        });
        rl->addWidget(open);
        CardLayout(loc)->addWidget(w);
    }
    lay->addWidget(loc);

    // 更新日志 / 诊断
    auto* acts = new QWidget(page);
    auto* al = new QHBoxLayout(acts);
    al->setContentsMargins(0, 0, 0, 0);
    al->setSpacing(dim::space_sm);

    auto* newver = MakeButton(acts, T("AB-newver"));
    connect(newver, &QPushButton::clicked, this, [] {
        QDesktopServices::openUrl(QUrl(branding::Get().releasesUrl));
    });
    al->addWidget(newver);

    // LightAH 只在用户点击时查询专属更新清单。
    if (!branding::Get().updateUrl.isEmpty()) {
        auto* checkUpd = MakeButton(acts, T("UP-1") + QStringLiteral(" · LightAH"));
        connect(checkUpd, &QPushButton::clicked, this, [this, checkUpd] {
            checkUpd->setEnabled(false);
            checkUpd->setText(T("UP-4"));
            // Switching languages or themes may rebuild the page mid-request.
            doCheckUpdate([button = QPointer<QPushButton>(checkUpd)] {
                if (!button) return;
                button->setEnabled(true);
                button->setText(T("UP-1") + QStringLiteral(" · LightAH"));
            });
        });
        al->addWidget(checkUpd);
    }

    auto* changelog = MakeButton(acts, T("AB-log"));
    connect(changelog, &QPushButton::clicked, this, [] {
        const QString p = QCoreApplication::applicationDirPath() + QStringLiteral("/CHANGELOG.md");
        if (QFileInfo::exists(p)) QDesktopServices::openUrl(QUrl::fromLocalFile(p));
    });
    al->addWidget(changelog);

    auto* diag = MakeButton(acts, T("AB-diag"));
    connect(diag, &QPushButton::clicked, this, [this, diag] {
        QStringList lines;
        lines << QStringLiteral("%1 %2 (%3)").arg(branding::Get().productName,
                                                  QStringLiteral(V233_VERSION_STRING),
                                                  QStringLiteral(V233_BUILD_ID));
        lines << QStringLiteral("%1 %2 (%3)")
                     .arg(QSysInfo::prettyProductName(), QSysInfo::productVersion(),
                          QSysInfo::currentCpuArchitecture());
        lines << QStringLiteral("%1 %2").arg(T("AB-loc1"), QDir::toNativeSeparators(Config::IniPath()));
        lines << QStringLiteral("%1 %2").arg(T("AB-loc2"), QDir::toNativeSeparators(Config::CacheDir()));
        lines << QStringLiteral("%1 %2").arg(T("AB-loc3"), QDir::toNativeSeparators(Config::LogDir()));
        QGuiApplication::clipboard()->setText(lines.join(QStringLiteral("\r\n")));
        diag->setText(T("AB-copied"));
        QTimer::singleShot(2000, diag, [this, diag] { diag->setText(T("AB-diag")); });
    });
    al->addWidget(diag);
    al->addStretch(1);
    lay->addWidget(acts);

    QString footText = T("AB-foot");
    if (!branding::Get().footnote.isEmpty()) {
        footText += QStringLiteral("\n") + branding::Get().footnote;
    }
    auto* foot = MakeNote(page, footText, "Footnote");
    foot->setAlignment(Qt::AlignHCenter);
    lay->addWidget(foot);
    return page;
}

void SettingsWindow::showToast(const QString& text, bool ok) {
    if (!pageLayout_) return;
    if (toastHost_) {
        toastHost_->deleteLater();
        toastHost_ = nullptr;
    }
    auto* banner = new QLabel(text, this);
    banner->setObjectName(ok ? QStringLiteral("BannerOk") : QStringLiteral("BannerDanger"));
    banner->setFont(UiFont(dim::font_size_caption));
    banner->setWordWrap(true);
    banner->setMargin(12);
    banner->setStyleSheet(
        QStringLiteral("background:%1;color:%2;border-radius:4px;padding:12px;font-size:%3px;")
            .arg(ui::C(ok ? ui::Current().accent_subtle : ui::Current().bg_sunken).name(),
                 ui::C(ok ? ui::Current().state_ok : ui::Current().state_danger).name())
            .arg(dim::font_size_caption));
    pageLayout_->insertWidget(0, banner);
    toastHost_ = banner;
    QTimer::singleShot(3000, banner, [banner] {
        banner->hide();
        banner->deleteLater();
    });
}

}  // namespace v233
