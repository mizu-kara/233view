// theme.cpp — 由 tokens.h 驱动的样式表
//
// 这里只做"把 token 变成 QSS"，不放任何设计判断。
// 改颜色/尺寸 = 改 docs/art/tokens.json → tools/gen-tokens.ps1 → 重编译。
#include "theme.h"
#include "../settings_data.h"

#include <QApplication>
#include <QFont>
#include <QGuiApplication>
#include <QPalette>
#include <QStyleHints>

namespace v233 {
namespace ui {
namespace {

Mode g_mode = Mode::System;

QString Hex(uint32_t argb) {
    return QStringLiteral("#%1").arg(argb & 0x00FFFFFFu, 6, 16, QChar('0'));
}

QString Rgba(uint32_t argb) {
    const int a = static_cast<int>((argb >> 24) & 0xFF);
    if (a == 255) return Hex(argb);
    return QStringLiteral("rgba(%1,%2,%3,%4)")
        .arg(static_cast<int>((argb >> 16) & 0xFF))
        .arg(static_cast<int>((argb >> 8) & 0xFF))
        .arg(static_cast<int>(argb & 0xFF))
        .arg(a / 255.0, 0, 'f', 3);
}

}  // namespace

Mode CurrentMode() { return g_mode; }

bool IsDark() {
    switch (g_mode) {
        case Mode::Dark: return true;
        case Mode::Light:
        case Mode::Pink: return false;
        case Mode::System:
        default:
            // Qt 6.5+ 的 colorScheme 已经跟系统「应用模式」联动；
            // 未知时按暗色（本项目的默认观感）
            return QGuiApplication::styleHints()->colorScheme() != Qt::ColorScheme::Light;
    }
}

void SetMode(Mode mode) { g_mode = mode; }

void SetMode(cfg::ThemeMode preference) {
    switch (preference) {
        case cfg::ThemeMode::Follow: SetMode(Mode::System); break;
        case cfg::ThemeMode::Dark: SetMode(Mode::Dark); break;
        case cfg::ThemeMode::Light: SetMode(Mode::Light); break;
        case cfg::ThemeMode::Pink: SetMode(Mode::Pink); break;
    }
}

void ToggleMode() { g_mode = IsDark() ? Mode::Light : Mode::Dark; }

const Theme& Current() {
    if (CurrentMode() == Mode::Pink) return kPink;
    return IsDark() ? kDark : kLight;
}

QString StyleSheet() {
    const Theme& t = Current();

    const QString bgBase = Hex(t.bg_base);
    const QString bgRaised = Hex(t.bg_raised);
    const QString bgSunken = Hex(t.bg_sunken);
    const QString bgHover = Hex(t.bg_hover);
    const QString bgActive = Hex(t.bg_active);
    const QString borderSubtle = Hex(t.border_subtle);
    const QString borderStrong = Hex(t.border_strong);
    const QString textPrimary = Hex(t.text_primary);
    const QString textSecondary = Hex(t.text_secondary);
    const QString textTertiary = Hex(t.text_tertiary);
    const QString warn = Hex(t.state_warn);
    const QString danger = Hex(t.state_danger);

    const int rControl = dim::radius_control;
    const int rPanel = dim::radius_panel;
    const int rDialog = dim::radius_dialog;
    const int sbH = dim::size_statusbar_height;
    const int sidePad = dim::size_sidebar_padding;

    return QStringLiteral(R"QSS(
QWidget {
    background: transparent;
    color: %TEXT_PRIMARY%;
    font-family: "Segoe UI Variable Text", "Segoe UI", "Microsoft YaHei UI";
    font-size: %BODY%px;
}
QMainWindow, QDialog { background: %BG_BASE%; }

/* ---------------- toolbar ---------------- */
#MainToolbar {
    background: %BG_RAISED%;
}
#ToolbarSeparator {
    background: %BORDER_TOOLBAR%;
}
QToolButton {
    background: transparent;
    border: none;
    border-radius: %R_CONTROL%px;
    padding: 0;
}
#MainToolbar QToolButton {
    background: %BG_RAISED%;
}
#MainToolbar QToolButton:hover { background: %BG_HOVER%; }
#MainToolbar QToolButton:checked { background: %BG_ACTIVE%; }
#MainToolbar QToolButton:checked:hover { background: %BG_HOVER%; }
#MainToolbar QToolButton:pressed { background: %BG_ACTIVE%; }
QToolButton:hover { background: %BG_HOVER%; }
QToolButton:pressed { background: %BG_ACTIVE%; }
/* 选中态用中性色：侧栏开着并不代表"当前是某个模式"，
   用 accent 蓝会让面板开关看起来像高亮操作，与设计意图不符 */
QToolButton:checked { background: %BG_ACTIVE%; }
QToolButton:checked:hover { background: %BG_HOVER%; }
QToolButton:disabled { color: %TEXT_TERTIARY%; }

/* 窗口按钮（最小化/最大化/关闭）：比工具按钮更紧凑，关闭态悬停用危险色 */
#MainToolbar #CaptionButton {
    background: transparent;
    border: none;
    color: %TEXT_SECONDARY%;
    font-size: 12px;
    padding: 0;
}
#MainToolbar #CaptionButton:hover { background: %BG_HOVER%; }
#MainToolbar #CaptionButton:pressed { background: %BG_ACTIVE%; }
#MainToolbar #CloseButton {
    background: transparent;
    border: none;
    color: %TEXT_SECONDARY%;
    font-size: 13px;
    padding: 0;
}
#MainToolbar #CloseButton:hover { background: %DANGER%; color: #FFFFFF; }
#MainToolbar #CloseButton:pressed { background: %DANGER%; color: #FFFFFF; }
#CaptionBar { background: transparent; }

/* ---------------- canvas ---------------- */
#CanvasHost { background: %BG_CANVAS%; }
#EmptyTitle { font-size: 20px; font-weight: 600; color: %TEXT_PRIMARY%; }
#EmptySubtitle { color: %TEXT_SECONDARY%; }
#EmptyOpenButton { background: %BG_HOVER%; }
#EmptyOpenButton:hover { background: %BG_ACTIVE%; }

/* ---------------- sidebar ---------------- */
#Sidebar {
    background: %BG_RAISED%;
    border-left: 1px solid %BORDER_SUBTLE%;
}
#SidebarTitle {
    color: %TEXT_PRIMARY%;
    font-size: %TITLE%px;
    font-weight: 600;
}
#PreviewBox {
    background: %BG_SUNKEN%;
    border: 1px solid %BORDER_SUBTLE%;
    border-radius: %R_CONTROL%px;
}
#FieldLabel { color: %TEXT_SECONDARY%; font-size: %CAPTION%px; }
#FieldValue { color: %TEXT_PRIMARY%; font-size: %BODY%px; }
#HintBox {
    background: %ACCENT_SUBTLE%;
    border-radius: %R_CONTROL%px;
    color: %WARN%;
    font-size: %CAPTION%px;
}


/* ---------------- filmstrip ---------------- */
#Filmstrip {
    background: %BG_SUNKEN%;
    border-top: 1px solid %BORDER_SUBTLE%;
}
#StripItem {
    background: transparent;
    border: 2px solid transparent;
    border-radius: %R_CONTROL%px;
}
#StripItem:hover { background: %BG_HOVER%; }
#StripItemCurrent {
    background: %BG_ACTIVE%;
    border: 2px solid %BORDER_FOCUS%;
    border-radius: %R_CONTROL%px;
}
#StripName { color: %TEXT_SECONDARY%; font-size: %CAPTION%px; }

/* ---------------- status bar ---------------- */
QStatusBar {
    background: %BG_RAISED%;
    border-top: 1px solid %BORDER_SUBTLE%;
    min-height: %SBH%px;
    max-height: %SBH%px;
    color: %TEXT_SECONDARY%;
}
QStatusBar::item { border: none; }
#StatusInfo { color: %TEXT_SECONDARY%; font-size: %CAPTION%px; }
#StatusZoom { color: %TEXT_SECONDARY%; font-family: "Cascadia Mono", Consolas, monospace; font-size: %CAPTION%px; }
#StatusError { color: %DANGER%; }

/* ---------------- misc ---------------- */
QScrollBar:horizontal { background: transparent; height: 6px; margin: 0; }
QScrollBar::handle:horizontal { background: %BORDER_STRONG%; border-radius: 3px; min-width: 24px; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar:vertical { background: transparent; width: 6px; margin: 0; }
QScrollBar::handle:vertical { background: %BORDER_STRONG%; border-radius: 3px; min-height: 24px; }
QSplitter::handle { background: %BORDER_SUBTLE%; }
QMenu {
    background: %BG_RAISED%;
    border: 1px solid %BORDER_STRONG%;
    border-radius: %R_PANEL%px;
    padding: 4px;
}
QMenu::item { padding: 6px 24px 6px 12px; border-radius: %R_CONTROL%px; }
QMenu::separator { height: 1px; margin: 4px 8px; background: %BORDER_SUBTLE%; }
QMenu::item:disabled { color: %TEXT_TERTIARY%; }
QMenu::item:selected { background: %BG_HOVER%; }
QToolTip {
    background: %BG_RAISED%;
    color: %TEXT_PRIMARY%;
    border: 1px solid %BORDER_STRONG%;
    border-radius: %R_CONTROL%px;
    padding: 4px 8px;
}
)QSS")
        .replace(QStringLiteral("%BG_BASE%"), bgBase)
        .replace(QStringLiteral("%BG_RAISED%"), bgRaised)
        .replace(QStringLiteral("%BG_SUNKEN%"), bgSunken)
        .replace(QStringLiteral("%BG_HOVER%"), bgHover)
        .replace(QStringLiteral("%BG_ACTIVE%"), bgActive)
        .replace(QStringLiteral("%BG_CANVAS%"), Hex(t.bg_canvas))
        .replace(QStringLiteral("%BORDER_SUBTLE%"), borderSubtle)
        .replace(QStringLiteral("%BORDER_TOOLBAR%"), Hex(t.border_toolbar))
        .replace(QStringLiteral("%BORDER_FOCUS%"), Hex(t.border_focus))
        .replace(QStringLiteral("%ACCENT_SUBTLE%"), Hex(t.accent_subtle))
        .replace(QStringLiteral("%BORDER_STRONG%"), borderStrong)
        .replace(QStringLiteral("%TEXT_PRIMARY%"), textPrimary)
        .replace(QStringLiteral("%TEXT_SECONDARY%"), textSecondary)
        .replace(QStringLiteral("%TEXT_TERTIARY%"), textTertiary)
        .replace(QStringLiteral("%WARN%"), warn)
        .replace(QStringLiteral("%DANGER%"), danger)
        .replace(QStringLiteral("%R_CONTROL%"), QString::number(rControl))
        .replace(QStringLiteral("%R_PANEL%"), QString::number(rPanel))
        .replace(QStringLiteral("%R_DIALOG%"), QString::number(rDialog))
        .replace(QStringLiteral("%SBH%"), QString::number(sbH))
        .replace(QStringLiteral("%PAD%"), QString::number(sidePad))
        .replace(QStringLiteral("%CAPTION%"), QString::number(dim::font_size_caption))
        .replace(QStringLiteral("%BODY%"), QString::number(dim::font_size_body))
        .replace(QStringLiteral("%TITLE%"), QString::number(dim::font_size_title));
}

QString SettingsStyleSheet() {
    const Theme& t = Current();
    const int cap = dim::font_size_caption;
    const int body = dim::font_size_body;
    const int bodyLg = dim::font_size_body_lg;
    const int h2 = dim::font_size_h2;
    const int rControl = dim::radius_control;
    const int rPanel = dim::radius_panel;
    const int pad = dim::size_settings_card_pad;
    const int navW = dim::size_settings_nav_w;
    const int navItemH = dim::size_settings_nav_item_h;

    return QStringLiteral(R"QSS(
/* ================= 设置窗口（独立页面，900×604 客户区） ================= */
QDialog#SettingsWindow, QWidget#SettingsRoot { background: %BG_BASE%; }
#SettingsNav { background: %BG_SUNKEN%; }
#NavItem {
    background: transparent; border: none; border-radius: %R_CONTROL%px;
    text-align: left; padding-left: 40px;
    font-size: %BODY_LG%px; color: %TEXT_SECONDARY%; min-height: %NAV_ITEM%px; max-height: %NAV_ITEM%px;
}
#NavItem:hover { background: %BG_HOVER%; color: %TEXT_PRIMARY%; }
#NavItem:checked { background: %ACCENT%; color: %ON_ACCENT%; font-weight: 600; }
#VersionLabel { color: %TEXT_SECONDARY%; font-size: %CAPTION%px;
                font-family: "Cascadia Mono", Consolas, monospace; }
#SettingsFooter { background: %BG_RAISED%; border-top: 1px solid %BORDER_SUBTLE%; }
#SettingsScroll, #SettingsScroll > QWidget > QWidget { background: transparent; border: none; }

#PageTitle { font-size: %H2%px; font-weight: 600; color: %TEXT_PRIMARY%; }
#PageSub   { font-size: %BODY%px; color: %TEXT_SECONDARY%; }
#Card { background: %BG_RAISED%; border-radius: %R_PANEL%px; }
#CardTitle { font-size: %BODY%px; font-weight: 600; color: %TEXT_SECONDARY%; }
#RowLabel { font-size: %BODY_LG%px; font-weight: 600; color: %TEXT_PRIMARY%; }
#RowDesc { font-size: %CAPTION%px; color: %TEXT_SECONDARY%; }
#RowDescWarn { font-size: %CAPTION%px; color: %WARN%; }
#FieldLabel { font-size: %BODY%px; color: %TEXT_SECONDARY%; }
#FieldValue { font-size: %CAPTION%px; color: %TEXT_PRIMARY%; }
#PathField {
    background: %BG_SUNKEN%; border: 1px solid %BORDER_SUBTLE%; border-radius: %R_CONTROL%px;
    padding: 0 8px; color: %TEXT_SECONDARY%;
    font-family: "Cascadia Mono", Consolas, monospace; font-size: %CAPTION%px;
}
#KbdChip {
    border: 1px solid %BORDER_STRONG%; border-radius: %R_CONTROL%px; background: %BG_SUNKEN%;
    padding: 1px 6px; color: %TEXT_PRIMARY%;
    font-family: "Cascadia Mono", Consolas, monospace; font-size: %CAPTION%px;
}
#FormatRow { border-radius: %R_CONTROL%px; }
#FormatRow:hover { background: %BG_HOVER%; }
#FormatName { font-size: %BODY_LG%px; font-weight: 600; color: %TEXT_PRIMARY%; }
#FormatUse  { font-size: %CAPTION%px; color: %TEXT_SECONDARY%; }
#Link { color: %TEXT_ACCENT%; font-size: %CAPTION%px; }
#TableHeader { font-size: %CAPTION%px; font-weight: 600; color: %TEXT_SECONDARY%; }
#TableValue  { font-size: %BODY%px; color: %TEXT_PRIMARY%; }
#TableMono   { font-family: "Cascadia Mono", Consolas, monospace; font-size: %CAPTION%px; color: %TEXT_PRIMARY%; }
#TableOk     { font-size: %CAPTION%px; color: %OK%; }
#TableNone   { font-size: %CAPTION%px; color: %TEXT_TERTIARY%; }
#TableOther  { font-size: %CAPTION%px; color: %WARN%; }
#AboutName { font-size: 18px; font-weight: 600; color: %TEXT_PRIMARY%; }
#AboutVer  { font-size: %CAPTION%px; color: %TEXT_SECONDARY%; }
#Footnote  { font-size: %CAPTION%px; color: %TEXT_TERTIARY%; }
#StatusOk   { font-size: %BODY_LG%px; font-weight: 600; color: %TEXT_PRIMARY%; }
#Banner { border-radius: %R_CONTROL%px; padding: 12px; font-size: %CAPTION%px; }
#BannerDanger { background: %BG_SUNKEN%; border-left: 3px solid %DANGER%; color: %DANGER%; }
#BannerOk { background: %ACCENT_SUBTLE%; color: %OK%; }
#BannerWarn { background: %ACCENT_SUBTLE%; color: %WARN%; }
#ConfirmRoot { background: %BG_BASE%; }
#ConfirmTitle { font-size: 15px; font-weight: 600; color: %TEXT_PRIMARY%; }
#FileDialog QLineEdit {
    color: %TEXT_PRIMARY%; background: %BG_SUNKEN%; border: 1px solid %BORDER_STRONG%;
    border-radius: %R_CONTROL%px; padding: 5px 8px; min-height: 18px;
    selection-background-color: %ACCENT%; selection-color: %ON_ACCENT%;
}
#FileDialog QLineEdit:focus { border-color: %BORDER_FOCUS%; }
#FileDialog QPushButton:checked { color: %TEXT_ACCENT%; border-color: %TEXT_ACCENT%; background: %BG_ACTIVE%; }
#FileDialog QSlider::groove:horizontal { height: 4px; background: %BORDER_STRONG%; border-radius: 2px; }
#FileDialog QSlider::sub-page:horizontal { background: %ACCENT%; border-radius: 2px; }
#FileDialog QSlider::handle:horizontal {
    width: 14px; margin: -5px 0; background: %ACCENT%; border-radius: 7px;
}
#ConfirmBody { font-size: %BODY%px; color: %TEXT_SECONDARY%; }

QPushButton {
    background: transparent; border: 1px solid %BORDER_STRONG%; border-radius: %R_CONTROL%px;
    min-height: 26px; max-height: 28px; padding: 0 12px; min-width: %BTN_MIN%px;
    font-size: %BODY%px; color: %TEXT_PRIMARY%;
}
QPushButton:hover { background: %BG_HOVER%; }
QPushButton:pressed { background: %BG_ACTIVE%; }
QPushButton:disabled { color: %TEXT_TERTIARY%; border-color: %BORDER_SUBTLE%; }
QPushButton:focus { border: 2px solid %BORDER_FOCUS%; }
QPushButton[kind="primary"] { background: %ACCENT%; border-color: %ACCENT%; color: %ON_ACCENT%; font-weight: 600; }
QPushButton[kind="primary"]:hover, QPushButton[kind="primary"]:pressed { background: %ACCENT_HOVER%; border-color: %ACCENT_HOVER%; }
QPushButton[kind="primary"]:focus { border-color: %ON_ACCENT%; }
QPushButton[kind="primary"]:disabled { background: %BG_ACTIVE%; border-color: %BG_ACTIVE%; color: %TEXT_TERTIARY%; }
#SettingsCloseButton {
    background: %ACCENT%; border: 1px solid %ACCENT%; color: %ON_ACCENT%;
    font-weight: 600; padding: 0;
    min-width: %CLOSE_W%px; min-height: %CLOSE_H%px; max-height: %CLOSE_H%px;
}
#SettingsCloseButton:hover, #SettingsCloseButton:pressed { background: %ACCENT_HOVER%; }
#SettingsCloseButton:focus { border-color: %TEXT_PRIMARY%; }
QPushButton[kind="danger"] { color: %DANGER%; }
QPushButton[kind="flat"] { border: none; min-width: 0; padding: 0 6px; color: %TEXT_ACCENT%; }
QPushButton[kind="flat"]:hover { background: %BG_HOVER%; }

QComboBox QAbstractItemView {
    background: %BG_RAISED%; border: 1px solid %BORDER_STRONG%; border-radius: %R_PANEL%px;
    padding: 4px; outline: none; color: %TEXT_PRIMARY%; font-size: %BODY%px;
    selection-background-color: %ACCENT%; selection-color: %ON_ACCENT%;
}
)QSS")
        .replace(QStringLiteral("%BG_BASE%"), Hex(t.bg_base))
        .replace(QStringLiteral("%BG_RAISED%"), Hex(t.bg_raised))
        .replace(QStringLiteral("%BG_SUNKEN%"), Hex(t.bg_sunken))
        .replace(QStringLiteral("%BG_HOVER%"), Hex(t.bg_hover))
        .replace(QStringLiteral("%BG_ACTIVE%"), Hex(t.bg_active))
        .replace(QStringLiteral("%BORDER_SUBTLE%"), Hex(t.border_subtle))
        .replace(QStringLiteral("%BORDER_STRONG%"), Hex(t.border_strong))
        .replace(QStringLiteral("%BORDER_FOCUS%"), Hex(t.border_focus))
        .replace(QStringLiteral("%TEXT_PRIMARY%"), Hex(t.text_primary))
        .replace(QStringLiteral("%TEXT_SECONDARY%"), Hex(t.text_secondary))
        .replace(QStringLiteral("%TEXT_TERTIARY%"), Hex(t.text_tertiary))
        .replace(QStringLiteral("%ACCENT%"), Hex(t.accent_base))
        .replace(QStringLiteral("%ACCENT_HOVER%"), Hex(t.accent_hover))
        .replace(QStringLiteral("%ON_ACCENT%"), Hex(t.text_on_accent))
        .replace(QStringLiteral("%TEXT_ACCENT%"), Hex(t.text_accent))
        .replace(QStringLiteral("%CLOSE_W%"), QString::number(dim::size_settings_btn_min_w - 2))
        .replace(QStringLiteral("%CLOSE_H%"), QString::number(dim::size_control_height - 2))
        .replace(QStringLiteral("%ACCENT_SUBTLE%"), Hex(t.accent_subtle))
        .replace(QStringLiteral("%WARN%"), Hex(t.state_warn))
        .replace(QStringLiteral("%DANGER%"), Hex(t.state_danger))
        .replace(QStringLiteral("%OK%"), Hex(t.state_ok))
        .replace(QStringLiteral("%R_CONTROL%"), QString::number(rControl))
        .replace(QStringLiteral("%R_PANEL%"), QString::number(rPanel))
        .replace(QStringLiteral("%CAPTION%"), QString::number(cap))
        .replace(QStringLiteral("%BODY%"), QString::number(body))
        .replace(QStringLiteral("%BODY_LG%"), QString::number(bodyLg))
        .replace(QStringLiteral("%H2%"), QString::number(h2))
        .replace(QStringLiteral("%NAV_ITEM%"), QString::number(navItemH))
        .replace(QStringLiteral("%NAV_W%"), QString::number(navW))
        .replace(QStringLiteral("%CARD_PAD%"), QString::number(pad))
        .replace(QStringLiteral("%BTN_MIN%"), QString::number(dim::size_settings_btn_min_w));
}

void Apply(QApplication& app) {
    const Theme& t = Current();

    QPalette p;
    p.setColor(QPalette::Window, C(t.bg_base));
    p.setColor(QPalette::WindowText, C(t.text_primary));
    p.setColor(QPalette::Base, C(t.bg_sunken));
    p.setColor(QPalette::AlternateBase, C(t.bg_raised));
    p.setColor(QPalette::Text, C(t.text_primary));
    p.setColor(QPalette::Button, C(t.bg_raised));
    p.setColor(QPalette::ButtonText, C(t.text_primary));
    p.setColor(QPalette::Highlight, C(t.accent_base));
    p.setColor(QPalette::HighlightedText, C(t.text_on_accent));
    p.setColor(QPalette::ToolTipBase, C(t.bg_raised));
    p.setColor(QPalette::ToolTipText, C(t.text_primary));
    app.setPalette(p);

    app.setStyleSheet(StyleSheet() + SettingsStyleSheet());
}

}  // namespace ui
}  // namespace v233
