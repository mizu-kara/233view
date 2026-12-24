// settings_window.h — 设置窗口（独立非模态页面，六分区，五语言）
//
// 视觉依据：docs/art/handoff/settings/figma/*.svg（900×640 含 36 假标题栏；
// 我们用 Windows 原生标题栏，所以客户区高度取 640−36 = 604，其余尺寸一致）。
// 文案与行为：docs/08、09、07、10。
#pragma once

#include "explorer_cache.h"

#include <QDialog>
#include <QPointer>
#include <QFutureWatcher>
#include <QPair>
#include <QString>
#include <QVector>

#include <functional>

class QLabel;
class QPushButton;
class QScrollArea;
class QTimer;
class QVBoxLayout;
class QWidget;

namespace v233 {

// 主窗口真实绑定的一组快捷键（DSH 要求「沿用主窗实际动作绑定」，不写死文档表）
struct ShortcutRow {
    QString nameId;   // i18n id，如 KS-a2
    QString keys;     // 已格式化的键序列，如 "Ctrl+O"
};
struct ShortcutGroup {
    QString titleId;  // i18n id，如 KS-g1
    QVector<ShortcutRow> rows;
};

class SettingsWindow : public QDialog {
public:
    explicit SettingsWindow(QWidget* parent = nullptr);

    void setShortcuts(const QVector<ShortcutGroup>& groups);
    // 主题/语言变更后通知主窗口（主窗口负责 ui::Apply 与自身文案）
    void setHooks(std::function<void()> themeChanged, std::function<void()> languageChanged);

    void present();        // 显示 + 提到前台 + 刷新动态状态
    void refreshTheme();   // 外部（系统）主题变化后重画
    void reloadFromSettings();  // 外部（MCP）改了设置后重新读取并刷新

protected:
    void showEvent(QShowEvent* e) override;
    void closeEvent(QCloseEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;

private:
    struct Usage {
        qint64 bytes = 0;
        int files = 0;
    };

    void rebuild();                     // 语言/主题变化后整页重建（窗口不重建）
    void setPage(int index);
    void applyThemeChoice(int index);
    void applyLanguageChoice(int index);

    QWidget* buildNav();
    QWidget* buildFooter();
    QWidget* buildPageGeneral();
    QWidget* buildPageDefault();
    QWidget* buildPageOpenWith();
    QWidget* buildPageMcp();
    // 检查更新（V1.2）：异步，完成后调用 done 恢复按钮状态
    void doCheckUpdate(std::function<void()> done);
    QWidget* buildPageWiki();
    QWidget* buildPageCache();
    QWidget* buildPageKeys();
    QWidget* buildPageAbout();

    void refreshDefaultState();
    void refreshThumbState();
    void refreshCacheUsage();
    void startExplorerRefresh();
    void updateExplorerRefreshUi();
    void refreshMcpState();
    void showToast(const QString& text, bool ok);

    int page_ = 0;
    QVector<ShortcutGroup> shortcuts_;
    std::function<void()> onTheme_;
    std::function<void()> onLanguage_;

    QVBoxLayout* root_ = nullptr;
    QWidget* body_ = nullptr;
    QWidget* nav_ = nullptr;
    QScrollArea* scroll_ = nullptr;
    QWidget* footer_ = nullptr;
    QWidget* pageHost_ = nullptr;
    QVBoxLayout* pageLayout_ = nullptr;
    QVector<QWidget*> navItems_;
    QWidget* toastHost_ = nullptr;

    // 动态元素（每次 rebuild 后重设）
    QLabel* defaultStatus_ = nullptr;
    QLabel* defaultCurrent_ = nullptr;
    QLabel* thumbStatus_ = nullptr;
    QLabel* cacheUsage_[3] = {nullptr, nullptr, nullptr};
    QLabel* wikiState_ = nullptr;
    QLabel* mcpStatus_ = nullptr;
    QLabel* mcpDetail_ = nullptr;
    QLabel* mcpCall_ = nullptr;
    QLabel* mcpVersion_ = nullptr;
    QLabel* mcpHistory_ = nullptr;
    QLabel* mcpPath_ = nullptr;
    QPushButton* mcpUndoBtn_ = nullptr;
    QTimer* mcpTimer_ = nullptr;
    explorer::Result explorerResult_;
    QPointer<QPushButton> explorerButton_;
    QPointer<QLabel> explorerMessage_;
    QFutureWatcher<QPair<qint64, int>>* cacheWatcher_ = nullptr;
};

}  // namespace v233
