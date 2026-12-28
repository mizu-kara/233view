// main.cpp — 233View 主窗口
//
// 布局严格按设计稿（docs/art/handoff/figma/01-main-dark.svg）：
//   工具栏 44 | 画布 + 侧栏 280 | 胶片条 104 | 状态栏 24
// 颜色与尺寸全部来自 ui/tokens.h，本文件不出现任何硬编码色值。
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "cache_store.h"
#include <windows.h>
#include <objbase.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <tlhelp32.h>

#include <QAbstractButton>
#include <QAction>
#include <QCache>
#include <QApplication>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QPointer>
#include <QThreadPool>
#include <atomic>
#include <memory>
#include <QMap>
#include <QtConcurrent/QtConcurrentRun>
#include <QGraphicsOpacityEffect>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMainWindow>
#include <QStyleHints>
#include <QVector>
#include <QMenu>
#include <QMovie>
#include <QMimeData>
#include <QPainter>
#include <QPropertyAnimation>
#include <QProcess>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

#include "canvas_widget.h"
#include "file_session.h"
#include "file_actions.h"
#include <QDialog>
#include <QScopedValueRollback>
#include <QMessageBox>
#include "agent_pipe.h"
#include "edge_overlay.h"
#include "open_with.h"
#include "v233/scene3d.h"
#include "i18n.h"
#include "image_loader.h"
#include "log.h"
#include "settings_data.h"
#include "settings_window.h"
#include "ui/icons.h"
#include "ui/theme.h"
#include "ui/tokens.h"
#include "v233/ai_convert.h"
#include "v233/pdf.h"
#include "v233/version.h"

namespace dim = v233::ui::dim;

namespace {

QStringList ImageFilters() {
    return {QStringLiteral("*.png"),  QStringLiteral("*.jpg"),  QStringLiteral("*.jpeg"),
            QStringLiteral("*.bmp"),  QStringLiteral("*.gif"),  QStringLiteral("*.webp"),
            QStringLiteral("*.tif"),  QStringLiteral("*.tiff"), QStringLiteral("*.psd"),
            QStringLiteral("*.psb"),  QStringLiteral("*.svg"),  QStringLiteral("*.ai"),
            QStringLiteral("*.pdf"),  QStringLiteral("*.eps"),  QStringLiteral("*.ico"),
            QStringLiteral("*.heic"), QStringLiteral("*.avif"), QStringLiteral("*.jxl"),
            QStringLiteral("*.tga"),  QStringLiteral("*.dds"), QStringLiteral("*.fbx"),
            QStringLiteral("*.glb"), QStringLiteral("*.gltf"), QStringLiteral("*.obj"),
            QStringLiteral("*.stl")};
}

// 侧栏与胶片条用的格式键（小写、无点），与 resources/icons/files/*.svg 对应
QString FormatKey(const QString& path) {
    const QString s = QFileInfo(path).suffix().toLower();
    if (s == QLatin1String("jpeg")) return QStringLiteral("jpg");
    if (s == QLatin1String("tif")) return QStringLiteral("tiff");
    if (s == QLatin1String("heif")) return QStringLiteral("heic");
    return s;
}

bool HasFormatIcon(const QString& key) {
    static const QStringList kKnown = {
        QStringLiteral("psd"),  QStringLiteral("psb"),  QStringLiteral("ai"),
        QStringLiteral("pdf"),  QStringLiteral("eps"),  QStringLiteral("svg"),
        QStringLiteral("png"),  QStringLiteral("jpg"),  QStringLiteral("gif"),
        QStringLiteral("bmp"),  QStringLiteral("webp"), QStringLiteral("tiff"),
        QStringLiteral("ico"),  QStringLiteral("heic"), QStringLiteral("avif"),
        QStringLiteral("raw"),  QStringLiteral("cr2"),  QStringLiteral("nef"),
        QStringLiteral("arw"),  QStringLiteral("dng"),  QStringLiteral("dds"),
        QStringLiteral("jxl"),  QStringLiteral("jxr"),  QStringLiteral("tga"),
        QStringLiteral("ase"),  QStringLiteral("sai"),  QStringLiteral("fbx")};
    return kKnown.contains(key);
}

uint32_t TextPrimary() { return v233::ui::Current().text_primary; }
uint32_t TextSecondary() { return v233::ui::Current().text_secondary; }

}  // namespace

// 胶片条单项：圆角格式图标 + 文件名
class StripItem : public QWidget {
public:
    static constexpr int widthPx = 88;
    explicit StripItem(const QString& path, QWidget* parent)
        : QWidget(parent), path_(path) {
        setObjectName(QStringLiteral("StripItem"));
        // QWidget 子类默认不绘制 QSS 背景，必须显式打开这个属性，
        // 否则 #StripItemCurrent 的底色和边框完全不生效。
        setAttribute(Qt::WA_StyledBackground, true);
        setFixedSize(widthPx, 92);
        setCursor(Qt::PointingHandCursor);
        setToolTip(QFileInfo(path).fileName());

        auto* lay = new QVBoxLayout(this);
        lay->setContentsMargins(0, 6, 0, 4);
        lay->setSpacing(4);

        icon_ = new QLabel(this);
        icon_->setAlignment(Qt::AlignCenter);
        icon_->setFixedHeight(56);

        // 先放格式图标占位：立即可见，真缩略图稍后异步替换
        {
            const QString key = FormatKey(path);
            if (HasFormatIcon(key)) {
                icon_->setPixmap(v233::ui::FormatPixmap(key, 40));
            } else {
                icon_->setText(QFileInfo(path).suffix().toUpper().left(4));
            }
        }
        lay->addWidget(icon_);

        name_ = new QLabel(this);
        name_->setObjectName(QStringLiteral("StripName"));
        name_->setAlignment(Qt::AlignCenter);
        name_->setFixedWidth(84);
        const QString fn = QFileInfo(path).completeBaseName();
        name_->setText(fontMetrics().elidedText(fn, Qt::ElideMiddle, 80));
        lay->addWidget(name_);
    }

    QString path() const { return path_; }

    // 解码完成后填入真缩略图；空图保持占位不动
    bool loaded = false;
    void setThumb(const QPixmap& pm) {
        loaded = true;
        if (pm.isNull()) return;
        icon_->setPixmap(pm.scaled(56, 56, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }

    void setCurrent(bool on) {
        // 直接给控件设样式，不走 QSS 的 objectName 选择器：
        // 动态换 objectName + unpolish/polish 在已显示的控件上不可靠，
        // 实测底色和边框都不重绘。
        // 注意必须用 #id 选择器限定到自身，否则样式会级联到子标签上，
        // 文件名和图标各套一个框，很难看。
        setObjectName(on ? QStringLiteral("StripItemCurrent") : QStringLiteral("StripItem"));
        if (!on) {
            setStyleSheet(QString());
            return;
        }
        const v233::ui::Theme& t = v233::ui::Current();
        // 同 theme.cpp：#StripItemCurrent 的边框要用 border/focus
        // （浅色主题下 accent 亮黄作线条看不见）
        setStyleSheet(QStringLiteral("#StripItemCurrent{background:%1;border:2px solid %2;"
                                     "border-radius:%3px;}")
                          .arg(v233::ui::C(t.bg_active).name())
                          .arg(v233::ui::C(t.border_focus).name())
                          .arg(dim::radius_control));
    }

protected:
    // 鼠标事件一律忽略，让它冒泡到画廊的 viewport 统一处理：
    // 那边要区分「点击选中」和「按住拖拽平移」，子控件自己吃掉就没法判定了。
    void mousePressEvent(QMouseEvent* e) override { e->ignore(); }
    void mouseReleaseEvent(QMouseEvent* e) override { e->ignore(); }
    void mouseDoubleClickEvent(QMouseEvent* e) override { e->ignore(); }

public:
    // 由画廊在判定为「点击」时调用
    void activate() { emitClicked(); }

private:
    void emitClicked();

public:
    std::function<void(const QString&)> onClicked;

private:
    QString path_;
    QLabel* icon_ = nullptr;
    QLabel* name_ = nullptr;
};

void StripItem::emitClicked() {
    if (onClicked) onClicked(path_);
}

// ---------------------------------------------------------------- window


// 缩放的半透明提示：自己画圆角底 + 百分比。
// 试过 QLabel + QSS，#ZoomHud 的背景在这条路径上不稳定（QLabel 走 QSS 背景、
// 又叠了 QGraphicsOpacityEffect），干脆自绘，行为确定。
class ZoomHud : public QWidget {
public:
    explicit ZoomHud(QWidget* parent) : QWidget(parent) {
        // 必须穿透鼠标，否则挡住画布的拖拽和滚轮
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setAttribute(Qt::WA_NoSystemBackground, true);
        QFont f = font();
        f.setPixelSize(18);
        f.setWeight(QFont::DemiBold);
        setFont(f);
    }

    void setPercent(int pct) {
        pct_ = pct;
        const QString text = QStringLiteral("%1%").arg(pct_);
        const QFontMetrics fm(font());
        const int w = fm.horizontalAdvance(text) + dim::space_2xl;
        const int h = fm.height() + dim::space_md;
        setFixedSize(w, h);
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        const v233::ui::Theme& t = v233::ui::Current();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        QColor bg = v233::ui::C(t.bg_raised);
        bg.setAlpha(220);  // 半透明
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        p.setBrush(bg);
        p.setPen(QPen(v233::ui::C(t.border_strong), 1));
        p.drawRoundedRect(r, dim::radius_panel, dim::radius_panel);

        p.setPen(v233::ui::C(t.text_primary));
        p.setFont(font());
        p.drawText(rect(), Qt::AlignCenter, QStringLiteral("%1%").arg(pct_));
    }

private:
    int pct_ = 100;
};

struct DecodeResult {
    QImage image;
    ImageMeta meta;
    QString error;
    bool ok = false;
};

// Keep plugin calls serialized. No widget or QPixmap may cross this boundary.
DecodeResult decodeImage(const QString& path, int page, uint32_t target) {
    DecodeResult result;
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(hr)) {
        result.error = QStringLiteral("COM initialization failed");
        return result;
    }
    struct Cleanup { ~Cleanup() { CoUninitialize(); } } cleanup;
    try {
        result.ok = LoadImageFile(path, page, result.image, result.meta, result.error, target);
    } catch (...) {
        result.error = QStringLiteral("Image decoder failed");
    }
    return result;
}

class MainWindow : public QMainWindow {
public:
    explicit MainWindow(v233::viewer::FileSession& session) : session_(session) {
        decodePool_.setMaxThreadCount(1);
        // 去标题栏的做法：保留窗口框架（DWM 的阴影/圆角/吸附都靠它），
        // 只在 WM_NCCALCSIZE 里把非客户区让出来，见 nativeEvent。
        // 不用 Qt::FramelessWindowHint——那会变成 WS_POPUP，DWM 就不给阴影了。
        setWindowFlags(Qt::Window | Qt::WindowMinMaxButtonsHint | Qt::WindowSystemMenuHint);
        // 窗口/任务栏图标：用打包进去的黑底黄星
        setWindowIcon(QIcon(v233::ui::AppPixmap(64)));
        buildUi();
        retranslate();
        applyTheme();
        setEmptyMode(true);
        resize(dim::size_window_default_width, dim::size_window_default_height);
        setMinimumSize(dim::size_window_min_width, dim::size_window_min_height);
        canvas_->setFocus();

        // 诊断钩子：V233_DUMP_TOOLBAR=1 把工具栏各按钮的矩形写进剪贴板，
        // 方便排查"点击命中哪个控件"（剪贴板不涉及写盘）
        if (qEnvironmentVariableIsSet("V233_DUMP_TOOLBAR")) {
            QTimer::singleShot(1200, this, [this] {
                QString dump;
                if (toolbar_) {
                    for (QToolButton* w : toolbar_->findChildren<QToolButton*>(Qt::FindDirectChildrenOnly)) {
                        const QRect g(w->mapTo(this, QPoint(0, 0)), w->size());
                        dump += QStringLiteral("%1 btn=%2 vis=%3 rect=%4,%5 %6x%7  text=%8\n")
                                    .arg(w->metaObject()->className())
                                    .arg(1)
                                    .arg(w->isVisible() ? 1 : 0)
                                    .arg(g.x()).arg(g.y()).arg(g.width()).arg(g.height())
                                    .arg(w->text());
                    }
                }
                QGuiApplication::clipboard()->setText(dump);
            });
        }

        // 验证用：V233_HUD_DEMO=137 会在启动后直接弹出缩放提示。
        // 交互截不到（滚轮注入不稳定），这个钩子让外观可复现。
        if (qEnvironmentVariableIsSet("V233_HUD_DEMO")) {
            const int pct = qEnvironmentVariableIntValue("V233_HUD_DEMO");
            QTimer::singleShot(600, this, [this, pct] { showZoomHud(pct / 100.0); });
        }

        cacheTimer_.setSingleShot(true);
        connect(&cacheTimer_, &QTimer::timeout, this, [] {
            v233::cache::Schedule(v233::cfg::Config::Get().cacheCapMb);
        });
        cacheTimer_.start(1800);
        // 本机状态通道：接受 233View.Mcp 的连接，设置页显示连接状态
        v233::agentpipe::StartServer();
        v233::agentpipe::SetSettingsChangedHook([this] {
            QMetaObject::invokeMethod(
                this, [this] { onExternalSettingsChanged(); }, Qt::QueuedConnection);
        });
    }

    ~MainWindow() override {
        if (request_) request_->store(false);
        decodePool_.waitForDone();
        session_.clear();
    }

    void onExternalSettingsChanged() {
        if (settingsWin_) {
            settingsWin_->reloadFromSettings();
        } else {
            v233::cfg::Config::Get().Load();
            v233::i18n::Set(v233::cfg::Config::Get().lang);
            v233::ui::SetMode(v233::cfg::Config::Get().theme);
            applyTheme();
            retranslate();
        }
    }

    // 验收钩子（V233_OPEN_SETTINGS=1）：启动后直接拉起设置窗口，便于截图走查
    void openSettingsForTest() { showSettings(); }

    void showEvent(QShowEvent* e) override {
        QMainWindow::showEvent(e);
        if (!dwmApplied_) {
            dwmApplied_ = true;
            enableDwmFrame();
        }
    }

    // Win11 圆角（Win10 上调用会失败，忽略即可）
    void enableDwmFrame() {
        HWND hwnd = reinterpret_cast<HWND>(winId());
        const DWORD build = [] {
            DWORD v = 0;
            using Fn = LONG(WINAPI*)(RTL_OSVERSIONINFOW*);
            if (HMODULE nt = GetModuleHandleW(L"ntdll.dll")) {
                if (auto fn = reinterpret_cast<Fn>(
                        reinterpret_cast<void*>(GetProcAddress(nt, "RtlGetVersion")))) {
                    RTL_OSVERSIONINFOW vi{};
                    vi.dwOSVersionInfoSize = sizeof(vi);
                    if (fn(&vi) == 0) v = vi.dwBuildNumber;
                }
            }
            return v;
        }();

        if (build >= 22000) {
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND 2
#endif
            const int pref = DWMWCP_ROUND;
            DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &pref, sizeof(pref));
        }

        // 深色标题栏：让系统绘制的边框/阴影跟随主题
        BOOL dark = (v233::ui::CurrentMode() == v233::ui::Mode::Dark) ? TRUE : FALSE;
        DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
        DwmSetWindowAttribute(hwnd, 19 /*旧值，兼容 1809*/, &dark, sizeof(dark));
    }

    bool claimFile(const QString& path) {
        return session_.claim(this, path, [this] {
            if (isMinimized()) setWindowState(windowState() & ~Qt::WindowMinimized);
            QWidget* target = QApplication::activeModalWidget();
            if (!target) target = this;
            target->raise();
            target->activateWindow();
            SetForegroundWindow(reinterpret_cast<HWND>(target->winId()));
            if (busy_ || request_ || target != this || current_.isEmpty()) return;
            if (v233::viewer::stamp(current_) != loadedStamp_) loadPath(current_, pageIndex_);
        }) != v233::viewer::FileSession::Result::Existing;
    }

    void loadPath(QString path, int pageIndex = -1) {
        if (busy_ || path.isEmpty() || !claimFile(path)) return;
        QScopedValueRollback<bool> guard(busy_, true);
        if (request_) request_->store(false);
        request_.reset();
        loadingPath_.clear();
        path = QFileInfo(path).absoluteFilePath();
        ++statusGeneration_;
        flashing_ = false;
        loadedStamp_ = v233::viewer::stamp(path);
        failedPath_.clear();
        stopAnimation();
        v233::log::Info(QStringLiteral("load"),
                         QStringLiteral("开始 %1  page=%2").arg(path).arg(pageIndex));

        // 3D 模型走独立渲染路径：加载 Scene -> 光栅化 -> 走 3D 交互模式
        {
            static const QStringList k3dExts = {QStringLiteral("fbx"), QStringLiteral("glb"),
                                                QStringLiteral("gltf"), QStringLiteral("obj"),
                                                QStringLiteral("stl")};
            const QString suffix = QFileInfo(path).suffix().toLower();
            if (k3dExts.contains(suffix)) {
                if (tryEnter3DMode(path)) {
                    current_ = QFileInfo(path).absoluteFilePath();
                    pageCount_ = 1;
                    pageIndex_ = 0;
                    meta_ = ImageMeta{};
                    meta_.formatName = QString::fromStdString(scene3d_.format);
                    meta_.layerCount = int(scene3d_.meshes.size());
                    meta_.note = QString::fromStdString(scene3d_.note);
                    currentNote_ = meta_.note;
                    boundsHint_ = scene3d_.referenceMesh ? currentNote_ : QString();
                    if (edgeOverlay_) edgeOverlay_->clearCenter();
                    setEmptyMode(false);  // 关键：切到画布页，否则一直显示空状态
                    updateFileLabel();
                    refreshSidebar();
                    refreshFilmstrip();
                    setWindowTitle(tr("233View"));
                    titleLabel_->setFullText(QFileInfo(path).fileName());
                    updateOpenWithAction();
                    QStringList bits;
                    bits << meta_.formatName;
                    bits << tr("%1 三角形").arg(scene3d_.triangle_count);
                    bits << tr("%1 网格").arg(scene3d_.meshes.size());
                    if (scene3d_.missing_textures > 0) {
                        bits << tr("%1 张贴图未找到").arg(scene3d_.missing_textures);
                    }
                    infoLabel_->setObjectName(QStringLiteral("StatusInfo"));
                    infoLabel_->setText(bits.join(QStringLiteral(" · ")));
                    v233::log::Info(QStringLiteral("3d"),
                                    QStringLiteral("已进入 3D 视图 %1").arg(path));
                    return;
                }
            }
            leave3DMode();
        }

        // 只对预估慢的文件挂「正在解码」，
        // 小文件瞬间完成——闪一下反而比没有更糟（06 §5.7 的 200ms 意图）。
        const bool slowGuess = QFileInfo(path).size() > 24LL * 1024 * 1024;
        if (edgeOverlay_) {
            edgeOverlay_->hideDegraded();
            if (slowGuess) {
                edgeOverlay_->showLoading(tr("正在解码…"));
            } else {
                edgeOverlay_->clearCenter();
            }
        }
        // 矢量格式（PDF / AI / EPS / SVG）默认按 1pt = 1px 光栅化，
        // 240pt 的 AI 只出 240px，显示时放大会糊。这里按画布尺寸要分辨率，
        // 留 1.5 倍余量（用户常放大一点看细节），上限 4096 控制内存。
        // 位图格式仍用原始分辨率（targetLongest = 0），
        // 否则大 PSD 会被无谓地降采样。
        static const QStringList kVectorExts = {QStringLiteral("pdf"), QStringLiteral("ai"),
                                                QStringLiteral("eps"), QStringLiteral("svg")};
        uint32_t decodeTarget = 0;
        if (kVectorExts.contains(QFileInfo(path).suffix().toLower()) && canvas_) {
            const double dpr = canvas_->devicePixelRatioF();
            const int canvasLong = qMax(canvas_->width(), canvas_->height());
            const int want = int(canvasLong * dpr * 1.5);
            // 下限 2048：加载极早时画布还没布局（尺寸是脏值），
            // 全靠这个下限保证矢量图不会按 1pt=1px 出来再被放大。
            decodeTarget = uint32_t(qBound(2048, want, 4096));
        }
        loadingPath_ = path;
        loadingPage_ = pageIndex;
        const auto token = request_ = std::make_shared<std::atomic_bool>(true);
        auto* job = new QFutureWatcher<DecodeResult>(this);
        connect(job, &QFutureWatcher<DecodeResult>::finished, this, [this, job, path, token] {
            job->deleteLater();
            if (token != request_) return;
            request_.reset();
            loadingPath_.clear();
            QScopedValueRollback<bool> guard(busy_, true);
            finishLoad(path, job->result());
        });
        job->setFuture(QtConcurrent::run(&decodePool_, [path, pageIndex, decodeTarget, token] {
            if (!token->load()) return DecodeResult{};
            return decodeImage(path, pageIndex, decodeTarget);
        }));
    }

    void finishLoad(const QString& path, const DecodeResult& result) {
        const auto& img = result.image;
        const auto& meta = result.meta;
        const auto& error = result.error;
        const bool ok = result.ok;
        if (!ok) {
            v233::log::Error(QStringLiteral("load"),
                             QStringLiteral("失败 %1：%2").arg(path, error));
            resetDocument();
            failedPath_ = path;
            showLoadError(path, error);
            return;
        }

        if (edgeOverlay_) edgeOverlay_->clearCenter();

        current_ = QFileInfo(path).absoluteFilePath();
        pageCount_ = meta.pageCount;
        pageIndex_ = meta.pageIndex;
        meta_ = meta;
        // GIF 走 QMovie 播放；其余格式还是走静态图
        const bool animated = meta.formatName.compare(QStringLiteral("GIF"), Qt::CaseInsensitive) == 0 &&
                              startAnimation(path);
        if (!animated) {
            canvas_->setImage(img);
        }
        setEmptyMode(false);
        // 画布刚从 QStackedWidget 切出来时尺寸还没生效，直接 fit 会算出 2%。
        // 等这一轮布局走完再适应窗口。
        if (!animated) {
            QTimer::singleShot(0, canvas_, &CanvasWidget::fitToWindow);
        }

        QStringList bits;
        bits << meta.formatName;
        if (!meta.colorMode.isEmpty()) {
            bits << QStringLiteral("%1 / %2 bit").arg(meta.colorMode).arg(meta.bitDepth);
        } else if (meta.bitDepth > 0) {
            bits << QStringLiteral("%1 bit").arg(meta.bitDepth);
        }
        if (meta.pageCount > 1) {
            if (meta.isArtboardOverview) {
                bits << tr("全部 %1 板").arg(meta.pageCount);
            } else {
                bits << tr("%1/%2 页").arg(meta.pageIndex + 1).arg(meta.pageCount);
            }
        }
        if (meta.layerCount > 0) bits << tr("%1 层").arg(meta.layerCount);
        if (meta.hasAlpha) bits << tr("含透明");
        bits << QStringLiteral("%1 ms").arg(meta.loadMs);
        infoLabel_->setObjectName(QStringLiteral("StatusInfo"));
        infoLabel_->setText(bits.join(QStringLiteral(" · ")));

        currentNote_ = meta.note;
        // 超大图降级提示：右下角浮条（06 §5.7 的 10 号帧）
        if (edgeOverlay_ && !meta.note.isEmpty() &&
            (meta.note.contains(QStringLiteral("降采样")) ||
             meta.note.contains(QStringLiteral("大幅图")))) {
            edgeOverlay_->showDegraded(meta.note);
        }
        boundsHint_.clear();
        updateFileLabel();
        refreshSidebar();
        refreshFilmstrip();
        // 标题栏只留应用名，文件名放工具栏——两处都写就成了重复信息
        setWindowTitle(tr("233View"));
        titleLabel_->setFullText(QFileInfo(path).fileName());
        updateOpenWithAction();
        v233::log::Info(QStringLiteral("load"),
                         QStringLiteral("成功 %1x%2 格式=%3 模式=%4/%5位 层=%6 页=%7/%8 %9ms%10")
                             .arg(img.width())
                             .arg(img.height())
                             .arg(meta.formatName)
                             .arg(meta.colorMode.isEmpty() ? QStringLiteral("?") : meta.colorMode)
                             .arg(meta.bitDepth)
                             .arg(meta.layerCount)
                             .arg(meta.pageIndex)
                             .arg(meta.pageCount)
                             .arg(meta.loadMs)
                             .arg(meta.note.isEmpty() ? QString() : QStringLiteral("  [%1]").arg(meta.note)));

        if (meta.formatName == QStringLiteral("AI")) {
            // 常驻防呆：AI 的预览只渲染画板内的内容，画板外放的东西在预览里
            // 根本不存在。先给一句温和的说明，startBoundsProbe 探到具体超出量
            // 会把它覆盖成更明确的提示。
            boundsHint_ = tr("只显示画板内内容，画板外若有元素需在 Illustrator 中查看");
            updateFileLabel();
            refreshSidebar();
            startBoundsProbe(current_);
        }
    }

    // ---------------------------------------------------------- 3D（V2.0）
    // 3D 不走向量/位图解码，而是：加载 Scene -> 每次视角变化重渲染成图。
    // 拖拽时降分辨率保证跟手，松手出全分辨率（docs/16 §5）。
    bool is3d_ = false;
    v233::scene3d::Scene scene3d_;
    v233::scene3d::Camera cam3d_;
    v233::scene3d::ShadeMode shadeMode_ = v233::scene3d::ShadeMode::Material;

    // 左下角的「材质 / 白模 / 网格」按钮：由画布自绘 + hit-test。
    // 不走 QPushButton —— QStackedWidget 的页会抢走子控件的事件，
    // 按钮画得出来却点不中（实测点击穿透到画布、把模型转了）。
    void updateShadeLabel() {
        if (!canvas_) return;
        QString text;
        switch (shadeMode_) {
            case v233::scene3d::ShadeMode::Clay: text = tr("白模"); break;
            case v233::scene3d::ShadeMode::Wireframe: text = tr("网格"); break;
            default: text = tr("材质"); break;
        }
        canvas_->setShadeLabel(is3d_ ? text : QString());
    }

    void cycleShadeMode() {
        switch (shadeMode_) {
            case v233::scene3d::ShadeMode::Material:
                shadeMode_ = v233::scene3d::ShadeMode::Clay;
                break;
            case v233::scene3d::ShadeMode::Clay:
                shadeMode_ = v233::scene3d::ShadeMode::Wireframe;
                break;
            default:
                shadeMode_ = v233::scene3d::ShadeMode::Material;
                break;
        }
        updateShadeLabel();
        renderScene3D(false);
    }

    void renderScene3D(bool interactive) {
        if (!is3d_) return;
        const QSize sz = canvas_->size();
        if (sz.width() < 16 || sz.height() < 16) return;
        const double dpr = canvas_->devicePixelRatioF();
        const double k = interactive ? 0.55 : 1.0;
        const uint32_t w = uint32_t(qMax(64, int(sz.width() * dpr * k)));
        const uint32_t h = uint32_t(qMax(64, int(sz.height() * dpr * k)));

        v233::scene3d::RenderOptions opt;
        opt.width = w;
        opt.height = h;
        opt.bg_rgba = nullptr;  // 透明底，画布会画棋盘格
        opt.shade = shadeMode_;
        std::vector<uint8_t> bgra;
        std::string err;
        if (!v233::scene3d::Render(scene3d_, cam3d_, opt, bgra, &err)) {
            v233::log::Warn(QStringLiteral("3d"), QString::fromStdString(err));
            return;
        }
        // Qt 的 ARGB32 在小端机上内存布局正好是 BGRA，直接拷
        QImage img(int(w), int(h), QImage::Format_ARGB32);
        std::memcpy(img.bits(), bgra.data(), size_t(w) * size_t(h) * 4);

        // 交互时是按 0.55 倍分辨率渲染的，必须放大回画布尺寸再交给画布——
        // 否则图片尺寸变小而 fitMode 的 scale 还是旧值，模型会缩到左上角一角
        // （2026-12-13 实测：按 R 后画布只占 555×376）。
        const int fullW = qMax(64, int(sz.width() * dpr));
        const int fullH = qMax(64, int(sz.height() * dpr));
        if (img.width() != fullW || img.height() != fullH) {
            img = img.scaled(fullW, fullH, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        }
        img.setDevicePixelRatio(dpr);
        canvas_->updateFrame(img);
    }

    // 尝试进入 3D 模式；不是 3D 或不支持则返回 false
    bool tryEnter3DMode(const QString& path) {
        std::string serr;
        scene3d_.clear();
        if (!v233::scene3d::LoadScene(path.toStdWString().c_str(), scene3d_, &serr)) {
            v233::log::Warn(QStringLiteral("3d"),
                            QStringLiteral("%1: %2").arg(path, QString::fromStdString(serr)));
            return false;
        }
        is3d_ = true;
        canvas_->setImage({});
        cam3d_ = v233::scene3d::Camera{};
        canvas_->set3DMode(true);
        updateShadeLabel();
        // 画布此刻还没完成布局（尺寸是旧值），延迟一拍再取景与渲染，
        // 否则会按 100x64 这种脏尺寸出图（和普通图片"fit 算出 2%"同源）。
        QTimer::singleShot(0, this, [this] {
            if (!is3d_) return;
            const float aspect = canvas_->height() > 0
                                     ? float(canvas_->width()) / float(canvas_->height())
                                     : 1.0f;
            v233::scene3d::FrameScene(scene3d_, cam3d_, aspect);
            renderScene3D(false);
            refreshSidebar();
        });
        return true;
    }

    void leave3DMode() {
        if (!is3d_) return;
        is3d_ = false;
        scene3d_.clear();
        canvas_->set3DMode(false);
        canvas_->setShadeLabel(QString());  // 非 3D 不显示模式按钮
    }

    // 「用编辑器打开」：按当前文件后缀找对应编辑器并启动。
    // 探测与启动都在 open_with 里，这里只负责 UI 反馈。
    void openWithEditor() {
        if (request_ || current_.isEmpty()) return;
        const QFileInfo fi(current_);
        const QString ext = QLatin1Char('.') + fi.suffix().toLower();
        QString err;
        if (v233::openwith::Launch(ext, current_, &err)) {
            flashStatus(tr("已用编辑器打开：%1").arg(fi.fileName()));
        } else {
            flashStatus(err, true);
        }
    }

    // 按钮是否可用 + 提示文案（本机有没有能打开这个格式的编辑器）
    void updateOpenWithAction() {
        if (!openWithAct_ && !openWithBtn_) return;
        if (current_.isEmpty()) {
            if (openWithAct_) openWithAct_->setEnabled(false);
            if (openWithBtn_) {
                openWithBtn_->setEnabled(false);
                openWithBtn_->setText(tr("用编辑器打开"));
                openWithBtn_->setToolTip(QString());
            }
            return;
        }
        const QString ext = QLatin1Char('.') + QFileInfo(current_).suffix().toLower();
        // 打开图片的同步路径绝不能扫盘：只读用户覆盖 / 设置页扫描留下的缓存 / App Paths
        const auto ed = v233::openwith::FindFast(ext);
        const bool has = !ed.exePath.isEmpty();
        if (openWithAct_) {
            openWithAct_->setEnabled(has);
            openWithAct_->setToolTip(has ? tr("用 %1 打开 (Ctrl+E)").arg(ed.displayName)
                                         : tr("本机没有能打开 %1 的编辑器").arg(ext));
        }
        if (openWithBtn_) {
            openWithBtn_->setEnabled(has);
            // 有编辑器就把名字写进按钮——用户一眼知道会打开什么
            openWithBtn_->setText(has ? tr("用 %1 打开").arg(ed.displayName)
                                      : tr("未找到编辑器"));
            openWithBtn_->setToolTip(has ? ed.exePath
                                         : tr("本机没有能打开 %1 的编辑器").arg(ext));
        }
    }

    // 状态栏中间段临时显示一条消息，2 秒后恢复
    void flashStatus(const QString& text, bool danger = false) {
        if (!infoLabel_) return;
        const auto generation = ++statusGeneration_;
        if (!flashing_) {
            normalStatus_ = infoLabel_->text();
            normalStatusName_ = infoLabel_->objectName();
            flashing_ = true;
        }
        infoLabel_->setObjectName(danger ? QStringLiteral("StatusError")
                                         : QStringLiteral("StatusInfo"));
        infoLabel_->setText(text);
        infoLabel_->style()->unpolish(infoLabel_);
        infoLabel_->style()->polish(infoLabel_);
        QTimer::singleShot(2000, infoLabel_, [this, generation] {
            if (generation != statusGeneration_) return;
            flashing_ = false;
            infoLabel_->setObjectName(normalStatusName_);
            infoLabel_->setText(normalStatus_);
            infoLabel_->style()->unpolish(infoLabel_);
            infoLabel_->style()->polish(infoLabel_);
        });
    }

    void startBoundsProbe(const QString& path) {
        const QString probePath = path;

        // 先走本地 PDFium 探测：遍历页面对象包围盒，毫秒级、不需要 Illustrator。
        // 原实现要求 AI 正在运行，没装 AI 的机器上这个防呆提示永远不出现。
        if (tryLocalBoundsProbe(probePath)) return;

        // 读旧的缓存（如果之前探测留下过结果就直接用，不发起任何外部调用）
        double overflow = 0.0, longest = 0.0;
        if (v233::AiReadCachedOverflow(probePath.toStdWString(), overflow, longest)) {
            applyOverflow(overflow, longest);
            return;
        }
        // 刻意不再调用 Illustrator：通过 COM 拉起 AI 会让 Adobe 弹出订阅授权校验，
        // 用户只是浏览一个文件就被弹窗。宁可这里只给温和的常驻说明。
        applyOverflow(0.0, 0.0);
    }

    // 本地探测 AI 的画板外内容（PDFium 遍历页面对象）。
    // 返回 true 表示"已经得出结论并应用"（包括"没有超出"），调用方不必再找 Illustrator。
    bool tryLocalBoundsProbe(const QString& path) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) return false;
        const qint64 limit = 96LL * 1024 * 1024;   // 超大文件跳过，别为了提示读几百 MB
        const QByteArray bytes = f.read(limit);
        f.close();
        if (bytes.size() < 64) return false;

        double over = 0.0, longest = 0.0;
        if (!v233::PdfContentOverflow(reinterpret_cast<const uint8_t*>(bytes.constData()),
                                      size_t(bytes.size()), 0, over, longest)) {
            return false;  // 不是 PDF 兼容格式 / pdfium 缺编辑 API → 交给上层回退
        }
        // 关键：AI 导出 PDF 兼容文件时会把画板外内容裁掉，PDF 层永远看不到。
        // 探测到超出可以直接用（快）；探测不到**不能**当成"没有"——
        // 必须继续走 Illustrator，只有它知道画板外放了什么。
        if (over <= 0.5) return false;
        applyOverflow(over, longest);
        return true;
    }

    void applyOverflow(double overflowPt, double artboardLongestPt) {
        if (overflowPt <= 0.5) {
            // 探测不到具体超出量 ≠ 一定没有（Illustrator 的可见边界只算画板内），
            // 所以退回温和的常驻说明，而不是把提示清空。
            boundsHint_ = tr("只显示画板内内容，画板外若有元素需在 Illustrator 中查看");
        } else {
            const double ratio = (artboardLongestPt > 1.0) ? overflowPt / artboardLongestPt : 0.0;
            if (ratio >= 0.05) {
                boundsHint_ = tr("画板外还有内容（超出约 %1 个画板），需在 Illustrator 中查看")
                                  .arg(ratio, 0, 'f', ratio < 1.0 ? 1 : 0);
            } else {
                boundsHint_ =
                    tr("画板外还有内容（约 %1 pt），需在 Illustrator 中查看").arg(static_cast<int>(overflowPt + 0.5));
            }
        }
        updateFileLabel();
        refreshSidebar();
    }

    void updatePageHint() {
        using v233::i18n::T;
        const bool multi = !current_.isEmpty() && pageCount_ > 1;
        const bool boards = multi && meta_.formatName == QStringLiteral("AI");
        pageUpAct_->setEnabled(multi);
        pageDownAct_->setEnabled(multi);
        artboardsAct_->setEnabled(boards);
        pageHint_->setText(multi ? T(boards ? "KS-turn-boards" : "KS-turn-pages") : QString());
        pageHint_->setVisible(multi);
    }

    void updateFileLabel() {
        updatePageHint();
        if (fileLabel_->objectName() != QStringLiteral("StatusInfo")) {
            fileLabel_->setObjectName(QStringLiteral("StatusInfo"));
            fileLabel_->style()->unpolish(fileLabel_);
            fileLabel_->style()->polish(fileLabel_);
        }
        // 文件名已经放在工具栏，状态栏左侧只留提示/错误，避免两处重复
        if (current_.isEmpty()) {
            fileLabel_->clear();
            return;
        }
        fileLabel_->setText(boundsHint_.isEmpty() ? QString()
                                                  : QStringLiteral("⚠ %1").arg(boundsHint_));
    }

    void stepPage(int delta) {
        if (current_.isEmpty() || pageCount_ <= 1) return;
        // Wrap pages in both directions. The AI overview is a separate view (0).
        if (request_ && loadingPath_ != current_) return;
        const int page = request_ ? loadingPage_ : pageIndex_;
        const int next = page < 0 ? (delta > 0 ? 0 : pageCount_ - 1)
                                        : (page + delta + pageCount_) % pageCount_;
        loadPath(current_, next);
    }

    void showAllArtboards() {
        if (request_ || current_.isEmpty() || pageCount_ <= 1) return;
        loadPath(current_, -1);
    }

    void step(int delta) {
        const auto& base = request_ ? loadingPath_ : current_;
        if (base.isEmpty()) return;
        const QDir dir = QFileInfo(base).absoluteDir();
        const QStringList files = stripDir_ == dir.absolutePath() && !stripFiles_.isEmpty() &&
                                  QFileInfo(stripDir_).lastModified() == stripModified_
            ? stripFiles_ : dir.entryList(ImageFilters(), QDir::Files, QDir::Name);
        int idx = files.indexOf(QFileInfo(base).fileName());
        if (idx < 0) return;
        idx = (idx + delta) % files.size();
        if (idx < 0) idx += files.size();
        loadPath(dir.absoluteFilePath(files.at(idx)));
    }

    void resetDocument() {
        ++statusGeneration_;
        flashing_ = false;
        session_.clear();
        current_.clear();
        currentNote_.clear();
        boundsHint_.clear();
        meta_ = {};
        pageIndex_ = 0;
        pageCount_ = 1;
        stopAnimation();
        leave3DMode();
        canvas_->setImage({});
        ++stripGeneration_;
        stripScanning_ = false;
        stripDir_.clear();
        clearStrip();
        edgeOverlay_->clearCenter();
        pageHint_->hide();
        setEmptyMode(true);
        updateOpenWithAction();
    }

    void deleteCurrent(v233::viewer::DeleteMode mode) {
        using namespace v233::viewer;
        using v233::i18n::T;
        if (busy_ || request_ || current_.isEmpty()) return;
        const bool permanent = mode == DeleteMode::Permanent;
        const auto title = T(permanent ? "FI-permanent" : "FI-delete");
        const QString path = current_;
        const QDir dir = QFileInfo(path).absoluteDir();
        QString next;
        {
            QScopedValueRollback<bool> guard(busy_, true);
            if (!loadedStamp_.valid || stamp(path) != loadedStamp_) {
                QMessageBox::warning(this, title, T("FI-changed"));
                return;
            }
            if (!confirmDelete(this, path, canvas_->image(), pageCount_ > 1, mode)) return;
            const bool animated = movie_ != nullptr;
            if (animated) {
                // QMovie may keep a file handle until destruction. Release before shell access.
                delete movie_;
                movie_ = nullptr;
            }
            const bool removed = permanent ? deletePermanently(path, loadedStamp_)
                                           : recycle(this, path, loadedStamp_);
            if (!removed) {
                if (animated && stamp(path) == loadedStamp_) startAnimation(path);
                QMessageBox::warning(this, title, stamp(path) == loadedStamp_
                    ? T(permanent ? "FI-permanentFailed" : "FI-failed") : T("FI-changed"));
                return;
            }
            const QString name = QFileInfo(path).fileName();
            const int index = stripFiles_.indexOf(name);
            if (index >= 0) {
                next = stripFiles_.value(index + 1);
                if (next.isEmpty()) next = stripFiles_.value(index - 1);
            }
            if (next.isEmpty() || !QFileInfo::exists(dir.filePath(next))) {
                const auto files = dir.entryList(ImageFilters(), QDir::Files, QDir::Name);
                next = files.value(0);
                for (const auto& file : files) {
                    next = file;
                    if (file.compare(name, Qt::CaseInsensitive) > 0) break;
                }
            }
            stripCache_.clear();
            resetDocument();
        }
        if (!next.isEmpty()) loadPath(dir.absoluteFilePath(next));
    }

    void fileMenu(QPoint screen) {
        using namespace v233::viewer;
        using v233::i18n::T;
        if (busy_ || request_ || current_.isEmpty() || canvas_->image().isNull()) return;
        QMenu menu(this);
        QAction* save = menu.addAction(T("FI-export"));
        QAction* copy = menu.addAction(T("FI-copy"));
        QAction* path = menu.addAction(T("FI-path"));
        menu.addSeparator();
        menu.addAction(openWithAct_);
        QAction* folder = menu.addAction(T("FI-folder"));
        menu.addSeparator();
        menu.addAction(deleteAct_);
        QAction* permanent = menu.addAction(T("FI-permanent"));
        QAction* picked = menu.exec(screen);
        if (!picked || picked == deleteAct_ || picked == openWithAct_) return;
        if (picked == permanent) {
            deleteCurrent(DeleteMode::Permanent);
        } else if (picked == folder) {
            if (!QProcess::startDetached(QStringLiteral("explorer.exe"),
                    {QStringLiteral("/select,"), QDir::toNativeSeparators(current_)}))
                flashStatus(T("FI-folderFail"), true);
        } else if (picked == copy || picked == path) {
            if (picked == copy) QApplication::clipboard()->setImage(canvas_->image());
            else QApplication::clipboard()->setText(QDir::toNativeSeparators(current_));
            flashStatus(T("AB-copied"));
        } else if (picked == save) {
            QScopedValueRollback<bool> guard(busy_, true);
            ExportSource source{current_, canvas_->image(), meta_.formatName, pageIndex_,
                                canvas_->rotation(), loadedStamp_, {}};
            if (is3d_) {
                source.renderModel = modelRenderer(scene3d_, cam3d_, shadeMode_);
            }
            if (exportFile(this, source)) flashStatus(T("FI-saved"));
        }
    }

    void toggleSidebar() {
        v233::log::Info(QStringLiteral("ui"),
                         QStringLiteral("侧栏 %1").arg(sidebarVisible_ ? QStringLiteral("隐藏") : QStringLiteral("显示")));
        sidebarVisible_ = !sidebarVisible_;
        sidebar_->setVisible(sidebarVisible_ && !current_.isEmpty());
    }

    void applyTheme() {
        const v233::ui::Theme& t = v233::ui::Current();
        // 工具栏图标按当前前景色重新着色（设计稿要求浅色/深色各一套）
        const uint32_t iconColor = t.text_secondary;
        auto setIcon = [&](QAction* a, const char* name) {
            a->setIcon(v233::ui::ToolbarIcon(QString::fromLatin1(name),
                                             dim::size_toolbar_icon, iconColor));
        };
        setIcon(openAct_, "open");
        setIcon(fitAct_, "fit");
        setIcon(actualAct_, "actual");
        setIcon(zoomOutAct_, "zoom-out");
        setIcon(zoomInAct_, "zoom-in");
        setIcon(rotateAct_, "rotate");
        setIcon(fullAct_, "fullscreen");
        setIcon(prevAct_, "prev");
        setIcon(nextAct_, "next");
        setIcon(pageUpAct_, "page-up");
        setIcon(pageDownAct_, "page-down");
        setIcon(artboardsAct_, "artboards");
        setIcon(sidebarAct_, "sidebar");
        setIcon(settingsAct_, "settings");
        setIcon(deleteAct_, "trash");
        minBtn_->setIcon(captionIcon(QStringLiteral("minimize")));
        closeBtn_->setIcon(captionIcon(QStringLiteral("close")));
        updateMaximizeGlyph();

        appPixmapLabel_->setPixmap(v233::ui::AppPixmap(24));
        emptyOpenButton_->setIcon(QIcon(v233::ui::ToolbarPixmap(QStringLiteral("open"), 18,
                                                                 t.text_secondary)));
        v233::ui::Apply(*qApp);
        canvas_->update();
        refreshSidebar();
        refreshFilmstrip();
    }

protected:
    void dragEnterEvent(QDragEnterEvent* e) override {
        // 不做任何视觉反馈（需求方明确不要拖放描边/遮罩）：直接接受即可。
        if (e->mimeData()->hasUrls()) e->acceptProposedAction();
    }
    void dropEvent(QDropEvent* e) override {
        const auto urls = e->mimeData()->urls();
        if (!urls.isEmpty()) {
            v233::log::Info(QStringLiteral("drop"),
                             QStringLiteral("拖入 %1").arg(urls.first().toLocalFile()));
            loadPath(urls.first().toLocalFile());
            e->acceptProposedAction();
        }
    }

private:
    // ------------------------------------------------------------ 构建
    void buildUi() {
        auto* central = new QWidget(this);
        auto* root = new QVBoxLayout(central);
        root->setContentsMargins(0, 0, 0, 0);
        root->setSpacing(0);

        // 内容区：画布（或空状态） + 侧栏
        // 注意：画布必须在 buildToolbar() **之前**建好 ——
        // 适应窗口 / 1:1 / 放大 / 缩小 这几个 action 直接 connect 到 canvas_，
        // 早建的话 canvas_ 还是 nullptr，connect 会静默失败（按钮点了没反应）。
        auto* contentRow = new QHBoxLayout();
        contentRow->setContentsMargins(0, 0, 0, 0);
        contentRow->setSpacing(0);

        content_ = new QStackedWidget(central);
        content_->setObjectName(QStringLiteral("CanvasHost"));
        content_->addWidget(buildEmptyPage());
        canvas_ = new CanvasWidget(content_);
        content_->addWidget(canvas_);
        contentRow->addWidget(content_, 1);

        buildToolbar();

        // 边缘状态覆盖层（06 §5.7）：加载中 / 文件损坏 / 拖放悬停 / 超大图降级
        // 浮在 content_ 上，尺寸跟随 content_
        edgeOverlay_ = new v233::EdgeOverlay(content_);
        edgeOverlay_->setGeometry(content_->rect());
        content_->installEventFilter(this);
        if (canvas_) canvas_->installEventFilter(this);
        connect(edgeOverlay_, &v233::EdgeOverlay::retryRequested, this, [this] {
            if (!failedPath_.isEmpty()) loadPath(failedPath_);
            else if (!current_.isEmpty()) loadPath(current_, pageIndex_);
        });
        connect(edgeOverlay_, &v233::EdgeOverlay::browseRequested, this,
                [this] { openFileDialog(); });

        // 缩放提示：叠在画布上，只在滚轮缩放时出现
        zoomHud_ = new ZoomHud(canvas_);
        zoomHud_->hide();
        zoomHudFx_ = new QGraphicsOpacityEffect(zoomHud_);
        zoomHudFx_->setOpacity(0.0);
        zoomHud_->setGraphicsEffect(zoomHudFx_);

        zoomHudFade_ = new QPropertyAnimation(zoomHudFx_, "opacity", this);
        zoomHudHide_ = new QTimer(this);
        zoomHudHide_->setSingleShot(true);
        // 默认 1.1s；V233_HUD_MS 可覆盖（验证截图用，停留太短就抓不到）
        const int hudMs = qEnvironmentVariableIntValue("V233_HUD_MS");
        zoomHudHide_->setInterval(hudMs > 0 ? hudMs : 1100);
        connect(zoomHudHide_, &QTimer::timeout, this, [this] { fadeZoomHud(); });
        connect(canvas_, &CanvasWidget::wheelZoomed, this, [this](double s) { showZoomHud(s); });

        // 3D 交互：拖拽旋转 / 滚轮推拉（都只在 is3d_ 时发出）
        connect(canvas_, &CanvasWidget::orbitRequested, this,
                [this](float dYaw, float dPitch) {
                    if (!is3d_) return;
                    cam3d_.yaw += dYaw * 3.14159265f / 180.0f;
                    cam3d_.pitch += dPitch * 3.14159265f / 180.0f;
                    // 限制俯仰，避免翻到背面后上下颠倒
                    const float lim = 1.45f;
                    cam3d_.pitch = qBound(-lim, cam3d_.pitch, lim);
                    renderScene3D(true);  // 拖拽中降分辨率
                });
        connect(canvas_, &CanvasWidget::dollyRequested, this, [this](float factor) {
            if (!is3d_) return;
            cam3d_.distance *= factor;
            const float r = scene3d_.bounds.radius();
            cam3d_.distance = qBound(r * 0.25f, cam3d_.distance, r * 40.0f);
            renderScene3D(true);
        });
        connect(canvas_, &CanvasWidget::orbitFinished, this, [this] {
            if (is3d_) renderScene3D(false);  // 松手出全分辨率
        });
        connect(canvas_, &CanvasWidget::shadeButtonClicked, this, [this] {
            if (is3d_) cycleShadeMode();
        });

        sidebar_ = buildSidebar(central);
        contentRow->addWidget(sidebar_);

        root->addLayout(contentRow, 1);

        filmstrip_ = buildFilmstrip(central);
        root->addWidget(filmstrip_);

        thumbPump_ = new QTimer(this);
        thumbPump_->setSingleShot(false);
        thumbPump_->setInterval(0);
        connect(thumbPump_, &QTimer::timeout, this, [this] { pumpOneThumb(); });

        setCentralWidget(central);

        buildStatusBar();
    }

    QWidget* buildEmptyPage() {
        auto* page = new QWidget(this);
        auto* lay = new QVBoxLayout(page);
        lay->setContentsMargins(0, 0, 0, 0);
        lay->addStretch(1);

        auto* title = new QLabel(v233::i18n::T("E-1"), page);
        emptyTitle_ = title;
        title->setAlignment(Qt::AlignCenter);
        title->setObjectName(QStringLiteral("EmptyTitle"));
        lay->addWidget(title);

        auto* sub = new QLabel(v233::i18n::T("E-2"), page);
        emptySub_ = sub;
        sub->setAlignment(Qt::AlignCenter);
        sub->setObjectName(QStringLiteral("EmptySubtitle"));
        lay->addSpacing(6);
        lay->addWidget(sub);

        auto* btn = new QToolButton(page);
        emptyOpenButton_ = btn;
        btn->setObjectName(QStringLiteral("EmptyOpenButton"));
        btn->setCursor(Qt::PointingHandCursor);
        btn->setFixedSize(34, 30);
        btn->setIconSize(QSize(18, 18));
        connect(btn, &QToolButton::clicked, this, [this] { openFileDialog(); });

        auto* row = new QHBoxLayout();
        row->addStretch(1);
        row->addWidget(btn);
        row->addStretch(1);
        lay->addSpacing(10);
        lay->addLayout(row);

        lay->addStretch(1);
        return page;
    }

    void buildToolbar() {
        auto* bar = new QWidget(this);
        toolbar_ = bar;
        bar->setObjectName(QStringLiteral("MainToolbar"));
        bar->setAttribute(Qt::WA_StyledBackground);
        bar->setFixedHeight(dim::size_toolbar_height);
        setMenuWidget(bar);
        auto* row = new QHBoxLayout(bar);
        row->setContentsMargins(dim::size_toolbar_group_gap, 0, dim::size_toolbar_group_gap, 0);
        row->setSpacing(0);

        const auto addTool = [&](const QString& text) {
            auto* action = new QAction(text, bar);
            addAction(action);
            auto* button = new QToolButton(bar);
            button->setDefaultAction(action);
            button->setFixedSize(dim::size_toolbar_button, dim::size_toolbar_button);
            button->setIconSize(QSize(dim::size_toolbar_icon, dim::size_toolbar_icon));
            row->addWidget(button, 0, Qt::AlignVCenter);
            row->addSpacing(dim::size_toolbar_gap);
            connect(action, &QAction::triggered, this, [action] {
                const QString key = action->shortcut().toString();
                v233::log::Action(action->text(),
                                 key.isEmpty() ? QString() : QStringLiteral("(%1)").arg(key));
            });
            return action;
        };
        const auto addSeparator = [&] {
            row->addSpacing(dim::size_toolbar_group_gap - dim::size_toolbar_gap);
            auto* line = new QWidget(bar);
            line->setObjectName(QStringLiteral("ToolbarSeparator"));
            line->setAttribute(Qt::WA_StyledBackground);
            line->setFixedSize(1, dim::size_toolbar_separator_h);
            row->addWidget(line, 0, Qt::AlignVCenter);
            row->addSpacing(dim::size_toolbar_group_gap);
        };

        // 品牌区：App 图标 + 名称
        auto* brand = new QWidget(bar);
        auto* brandLay = new QHBoxLayout(brand);
        brandLay->setContentsMargins(0, 0, 0, 0);
        brandLay->setSpacing(6);
        appPixmapLabel_ = new QLabel(brand);
        appPixmapLabel_->setFixedSize(24, 24);
        appPixmapLabel_->setScaledContents(true);
        titleLabel_ = new FileNameLabel(brand);
        titleLabel_->setFullText(QStringLiteral("233View"));
        brandLay->addWidget(appPixmapLabel_);
        brandLay->addWidget(titleLabel_);
        brand->setFixedWidth(dim::size_toolbar_brand_w);
        row->addWidget(brand, 0, Qt::AlignVCenter);
        row->addSpacing(dim::size_toolbar_group_gap);

        openAct_ = addTool(tr("打开"));
        openAct_->setShortcut(QKeySequence::Open);
        openAct_->setToolTip(tr("打开 (Ctrl+O)"));
        connect(openAct_, &QAction::triggered, this, [this] { openFileDialog(); });

        addSeparator();

        fitAct_ = addTool(tr("适应窗口"));
        fitAct_->setCheckable(true);
        fitAct_->setShortcut(Qt::Key_F);
        fitAct_->setToolTip(tr("适应窗口 (F)"));
        connect(fitAct_, &QAction::triggered, this, [this] {
            canvas_->fitToWindow();
            fitAct_->setChecked(!current_.isEmpty() && canvas_->isFitMode());
        });

        actualAct_ = addTool(tr("1:1"));
        actualAct_->setShortcut(Qt::Key_1);
        actualAct_->setToolTip(tr("实际大小 (1)"));
        connect(actualAct_, &QAction::triggered, canvas_, &CanvasWidget::zoomToActual);

        zoomOutAct_ = addTool(tr("缩小"));
        zoomOutAct_->setShortcut(Qt::Key_Minus);
        zoomOutAct_->setToolTip(tr("缩小 (−)"));
        connect(zoomOutAct_, &QAction::triggered, canvas_, &CanvasWidget::zoomOut);

        zoomInAct_ = addTool(tr("放大"));
        zoomInAct_->setShortcut(Qt::Key_Plus);
        zoomInAct_->setToolTip(tr("放大 (+)"));
        connect(zoomInAct_, &QAction::triggered, canvas_, &CanvasWidget::zoomIn);

        rotateAct_ = addTool(tr("旋转"));
        rotateAct_->setShortcut(Qt::Key_R);
        rotateAct_->setToolTip(tr("旋转 90° (R)；3D 模型下为绕 X 轴修正姿态"));
        connect(rotateAct_, &QAction::triggered, this, [this] {
            if (is3d_) {
                // 3D 下 R 不是"转图片"，而是绕 X 轴修正模型姿态：
                // FBX 的坐标轴声明不可靠（Blender 导出会声明 Y-up 但数据是 Z-up），
                // 自动判断会误伤扁平模型，所以把选择权交给用户。
                // 取 -90°：数学上 Z(0,0,1) -> Y(0,1,0) 需要 θ = -90，
                // 用 +90 会转成"看到底部"（2026-12-13 实测）。
                v233::scene3d::RotateX(scene3d_, -90.0f);
                const float aspect = canvas_->height() > 0
                                         ? float(canvas_->width()) / float(canvas_->height())
                                         : 1.0f;
                v233::scene3d::FrameScene(scene3d_, cam3d_, aspect);
                renderScene3D(false);
            } else {
                canvas_->rotateBy(90);
            }
        });

        fullAct_ = addTool(tr("全屏"));
        fullAct_->setShortcut(Qt::Key_F11);
        fullAct_->setToolTip(tr("全屏 (F11)"));
        connect(fullAct_, &QAction::triggered, this, [this] {
            isFullScreen() ? showNormal() : showFullScreen();
        });

        addSeparator();

        prevAct_ = addTool(tr("上一张"));
        prevAct_->setShortcut(Qt::Key_Left);
        prevAct_->setToolTip(tr("上一张 (←)"));
        connect(prevAct_, &QAction::triggered, this, [this] { step(-1); });

        nextAct_ = addTool(tr("下一张"));
        nextAct_->setShortcut(Qt::Key_Right);
        nextAct_->setToolTip(tr("下一张 (→)"));
        connect(nextAct_, &QAction::triggered, this, [this] { step(1); });

        addSeparator();

        pageUpAct_ = addTool(tr("上一页"));
        pageUpAct_->setShortcuts({QKeySequence(Qt::Key_Up), QKeySequence(Qt::Key_PageUp)});
        connect(pageUpAct_, &QAction::triggered, this, [this] { stepPage(-1); });

        pageDownAct_ = addTool(tr("下一页"));
        pageDownAct_->setShortcuts({QKeySequence(Qt::Key_Down), QKeySequence(Qt::Key_PageDown)});
        connect(pageDownAct_, &QAction::triggered, this, [this] { stepPage(1); });

        artboardsAct_ = addTool(tr("全部画板"));
        artboardsAct_->setShortcut(QKeySequence(Qt::Key_0));
        artboardsAct_->setToolTip(tr("全部画板 (0)"));
        connect(artboardsAct_, &QAction::triggered, this, [this] { showAllArtboards(); });

        addSeparator();

        // 侧栏开关不做 checkable：设计稿里它没有常驻高亮，
        // 而且 checkable 会引入 Qt 原生选中态的配色，和设计不一致。
        sidebarAct_ = addTool(tr("侧栏"));
        sidebarAct_->setShortcut(QKeySequence(Qt::Key_Tab));
        sidebarAct_->setToolTip(tr("显示/隐藏侧栏 (Tab)"));
        connect(sidebarAct_, &QAction::triggered, this, [this] { toggleSidebar(); });

        addSeparator();
        deleteAct_ = addTool(v233::i18n::T("FI-delete"));
        deleteAct_->setShortcut(Qt::Key_Delete);
        deleteAct_->setAutoRepeat(false);
        connect(deleteAct_, &QAction::triggered, this, [this] { deleteCurrent(v233::viewer::DeleteMode::Recycle); });
        canvas_->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(canvas_, &QWidget::customContextMenuRequested, this, [this](QPoint pos) {
            fileMenu(canvas_->mapToGlobal(pos));
        });

        settingsAct_ = addTool(tr("设置"));
        settingsAct_->setShortcut(QKeySequence(QStringLiteral("Ctrl+,")));
        settingsAct_->setToolTip(tr("设置 (Ctrl+,)"));
        connect(settingsAct_, &QAction::triggered, this, [this] { showSettings(); });

        // 「用编辑器打开」的入口在侧栏底部的按钮上（贴当前文件信息），
        // 工具栏不再放一份。这里只挂 QAction 让 Ctrl+E 继续可用。
        openWithAct_ = new QAction(this);
        openWithAct_->setShortcut(QKeySequence(QStringLiteral("Ctrl+E")));
        openWithAct_->setEnabled(false);
        addAction(openWithAct_);
        connect(openWithAct_, &QAction::triggered, this, [this] { openWithEditor(); });

        // 把功能区推到左边，窗口按钮贴右
        row->addStretch(1);
        row->addWidget(buildCaptionButtons(bar), 0, Qt::AlignVCenter);
    }


// 文件名标签：宽度固定，超长用省略号；鼠标悬停时横向滚动显示完整名字。
// 这样工具栏布局不会因为文件名长短而整体位移（那会让按钮"跑位"）。
class FileNameLabel : public QWidget {
public:
    explicit FileNameLabel(QWidget* parent) : QWidget(parent) {
        setAttribute(Qt::WA_TransparentForMouseEvents, false);
        setCursor(Qt::ArrowCursor);
        scroll_.setInterval(40);
        connect(&scroll_, &QTimer::timeout, this, [this] {
            offset_ += 2;
            const int textW = fontMetrics().horizontalAdvance(full_);
            if (textW <= width() || offset_ > textW) offset_ = 0;
            update();
        });
    }

    void setFullText(const QString& text) {
        full_ = text;
        setToolTip(text);
        offset_ = 0;
        const int textW = fontMetrics().horizontalAdvance(text);
        if (!hovered_ && textW <= width()) scroll_.stop();
        update();
    }

    QSize sizeHint() const override { return QSize(0, fontMetrics().height() + 4); }

protected:
    void enterEvent(QEnterEvent*) override {
        hovered_ = true;
        if (fontMetrics().horizontalAdvance(full_) > width()) scroll_.start();
    }
    void leaveEvent(QEvent*) override {
        hovered_ = false;
        scroll_.stop();
        offset_ = 0;
        update();
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setPen(v233::ui::C(v233::ui::Current().text_primary));
        p.setFont(font());
        const QRect r = rect().adjusted(0, 0, 0, 0);
        const int textW = fontMetrics().horizontalAdvance(full_);
        if (textW <= width()) {
            p.drawText(r, Qt::AlignLeft | Qt::AlignVCenter, full_);
            return;
        }
        if (!hovered_) {
            // 静止态：省略号
            p.drawText(r, Qt::AlignLeft | Qt::AlignVCenter,
                       fontMetrics().elidedText(full_, Qt::ElideRight, width()));
            return;
        }
        // 悬停态：滚动
        p.setClipRect(r);
        p.drawText(QRect(-offset_, 0, textW + 8, height()), Qt::AlignLeft | Qt::AlignVCenter, full_);
    }

private:
    QString full_;
    int offset_ = 0;
    bool hovered_ = false;
    QTimer scroll_;
};

// 最小化 / 最大化(还原) / 关闭：并进工具栏右侧，不再依赖系统标题栏
    static constexpr int kCaptionIconSize = 16;

    static QIcon captionIcon(const QString& name) {
        return v233::ui::ToolbarIcon(name, kCaptionIconSize, v233::ui::Current().text_primary);
    }

    QWidget* buildCaptionButtons(QWidget* parent) {
        auto* box = new QWidget(parent);
        captionBar_ = box;
        box->setObjectName(QStringLiteral("CaptionBar"));
        auto* lay = new QHBoxLayout(box);
        lay->setContentsMargins(0, 0, 0, 0);
        lay->setSpacing(2);

        const int w = 40;
        const int h = dim::size_toolbar_button;

        minBtn_ = new QToolButton(box);
        minBtn_->setObjectName(QStringLiteral("CaptionButton"));
        minBtn_->setFixedSize(w, h);
        minBtn_->setIconSize(QSize(kCaptionIconSize, kCaptionIconSize));
        minBtn_->setAccessibleName(tr("最小化"));
        minBtn_->setToolTip(tr("最小化"));
        connect(minBtn_, &QToolButton::clicked, this, &QWidget::showMinimized);

        maxBtn_ = new QToolButton(box);
        maxBtn_->setObjectName(QStringLiteral("CaptionButton"));
        maxBtn_->setFixedSize(w, h);
        maxBtn_->setIconSize(QSize(kCaptionIconSize, kCaptionIconSize));
        maxBtn_->setToolTip(tr("最大化"));
        connect(maxBtn_, &QToolButton::clicked, this, [this] { toggleMaximized(); });

        closeBtn_ = new QToolButton(box);
        closeBtn_->setObjectName(QStringLiteral("CloseButton"));
        closeBtn_->setFixedSize(w, h);
        closeBtn_->setIconSize(QSize(kCaptionIconSize, kCaptionIconSize));
        closeBtn_->setAccessibleName(tr("关闭"));
        closeBtn_->setToolTip(tr("关闭"));
        connect(closeBtn_, &QToolButton::clicked, this, &QWidget::close);

        lay->addWidget(minBtn_);
        lay->addWidget(maxBtn_);
        lay->addWidget(closeBtn_);
        updateMaximizeGlyph();
        return box;
    }

    void toggleMaximized() {
        isMaximized() ? showNormal() : showMaximized();
        updateMaximizeGlyph();
    }

    void updateMaximizeGlyph() {
        if (!maxBtn_) return;
        // 还原态用双框，最大化态用单框
        const auto label = isMaximized() ? tr("还原") : tr("最大化");
        maxBtn_->setIcon(captionIcon(isMaximized() ? QStringLiteral("restore")
                                                  : QStringLiteral("maximize")));
        maxBtn_->setToolTip(label);
        maxBtn_->setAccessibleName(label);
    }

    void changeEvent(QEvent* e) override {
        QMainWindow::changeEvent(e);
        if (e->type() == QEvent::WindowStateChange) {
            v233::log::Info(QStringLiteral("ui"),
                             QStringLiteral("窗口状态 %1").arg(isFullScreen()   ? QStringLiteral("全屏")
                                 : isMaximized()    ? QStringLiteral("最大化")
                                                    : QStringLiteral("普通")));
            updateMaximizeGlyph();
            // 最大化/还原后画布尺寸变了：如果还在"适应窗口"模式就跟过去，
            // 用户手动缩放过就别动他的视口。
            QTimer::singleShot(0, this, [this] {
                if (canvas_ && canvas_->isFitMode()) canvas_->fitToWindow();
            });
        }
    }

    // 无边框后，拖动 / 边缘缩放 / 吸附 全靠把命中测试交还给系统
    bool nativeEvent(const QByteArray& type, void* msg, qintptr* result) override {
        auto* m = static_cast<MSG*>(msg);

        // 把整个非客户区（标题栏 + 边框）收掉：内容铺满整个窗口，
        // 但窗口本身仍是普通框架窗口，所以 DWM 的阴影/圆角/吸附都保留。
        if (m->message == WM_NCCALCSIZE && m->wParam == TRUE) {
            auto* p = reinterpret_cast<NCCALCSIZE_PARAMS*>(m->lParam);
            if (isMaximized()) {
                // 最大化时让出边框厚度，否则内容会溢出到任务栏下面
                const int fx = GetSystemMetrics(SM_CXSIZEFRAME) +
                               GetSystemMetrics(SM_CXPADDEDBORDER);
                const int fy = GetSystemMetrics(SM_CYSIZEFRAME) +
                               GetSystemMetrics(SM_CXPADDEDBORDER);
                p->rgrc[0].left += fx;
                p->rgrc[0].right -= fx;
                p->rgrc[0].top += fy;
                p->rgrc[0].bottom -= fy;
            }
            *result = 0;
            return true;
        }

        if (m->message != WM_NCHITTEST) return QMainWindow::nativeEvent(type, msg, result);

        // 统一用客户区坐标：ScreenToClient 比"GetWindowRect + 手算边框"可靠，
        // DWM 会让 GetWindowRect 多出不可见的缩放边框。
        //
        // 关键：消息里的坐标是**物理像素**，而 Qt 控件矩形（mapTo/size）是
        // **逻辑像素**。直接拿物理坐标去比逻辑矩形，显示缩放 ≠100% 的机器上
        // 整排错位 —— 落点明明在按钮上，HitInteractive 却判 false，
        // 点击被当成拖窗口（HTCAPTION），部分按钮就"点击失效"。
        // 首测反馈的根因就是它。所有比较统一换算成逻辑坐标后再做。
        POINT pt{GET_X_LPARAM(m->lParam), GET_Y_LPARAM(m->lParam)};
        ScreenToClient(reinterpret_cast<HWND>(winId()), &pt);

        RECT wr{};
        GetWindowRect(reinterpret_cast<HWND>(winId()), &wr);

        const qreal dpr = devicePixelRatioF();
        const int x = qRound(pt.x / dpr);
        const int y = qRound(pt.y / dpr);
        const int w = qRound((wr.right - wr.left) / dpr);
        const int h = qRound((wr.bottom - wr.top) / dpr);

        // 最大化时边缘不能拖动缩放
        if (!isMaximized()) {
            const int b = 6;
            const bool left = x < b, right = x >= w - b;
            const bool top = y < b, bottom = y >= h - b;
            if (top && left) { *result = HTTOPLEFT; return true; }
            if (top && right) { *result = HTTOPRIGHT; return true; }
            if (bottom && left) { *result = HTBOTTOMLEFT; return true; }
            if (bottom && right) { *result = HTBOTTOMRIGHT; return true; }
            if (left) { *result = HTLEFT; return true; }
            if (right) { *result = HTRIGHT; return true; }
            if (top) { *result = HTTOP; return true; }
            if (bottom) { *result = HTBOTTOM; return true; }
        }

        // 工具栏当标题栏：可拖动、双击最大化、右键出系统菜单。
        // 但**落点只要在按钮上就必须还给客户端**，否则点击会被当成拖窗口，
        // 所有工具栏按钮都会失灵。这里逐个比对按钮矩形。
        if (y < dim::size_toolbar_height) {
            if (HitInteractive(x, y)) return QMainWindow::nativeEvent(type, msg, result);
            *result = HTCAPTION;
            return true;
        }
        return QMainWindow::nativeEvent(type, msg, result);
    }

    // 点是否落在某个可点击控件上（工具按钮 / 窗口按钮）
    bool HitInteractive(int x, int y) const {
        const QPoint p(x, y);
        auto covers = [&](QWidget* w) {
            if (!w || !w->isVisible()) return false;
            return QRect(w->mapTo(this, QPoint(0, 0)), w->size()).contains(p);
        };

        if (covers(captionBar_)) {
            // 窗口按钮是 captionBar_ 的子控件，但它整块都属于客户端
            return true;
        }
        if (toolbar_) {
            for (QToolButton* button : toolbar_->findChildren<QToolButton*>(Qt::FindDirectChildrenOnly)) {
                if (covers(button)) return true;
            }
        }
        return false;
    }

    QWidget* buildSidebar(QWidget* parent) {
        auto* pane = new QWidget(parent);
        pane->setObjectName(QStringLiteral("Sidebar"));
        pane->setFixedWidth(dim::size_sidebar_width);

        const int pad = dim::size_sidebar_padding;
        auto* lay = new QVBoxLayout(pane);
        lay->setContentsMargins(pad, pad, pad, pad);
        lay->setSpacing(dim::space_md);

        auto* title = new QLabel(tr("文件信息"), pane);
        title->setObjectName(QStringLiteral("SidebarTitle"));
        lay->addWidget(title);

        preview_ = new QLabel(pane);
        preview_->setObjectName(QStringLiteral("PreviewBox"));
        preview_->setAlignment(Qt::AlignCenter);
        preview_->setFixedHeight(124);
        preview_->setScaledContents(false);
        lay->addWidget(preview_);

        auto* grid = new QGridLayout();
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setHorizontalSpacing(dim::space_sm);
        grid->setVerticalSpacing(0);

        static const char* kLabels[] = {"文件名", "格式", "尺寸", "色彩", "图层", "文件大小", "修改时间"};
        for (int i = 0; i < 7; ++i) {
            auto* k = new QLabel(tr(kLabels[i]), pane);
            k->setObjectName(QStringLiteral("FieldLabel"));
            k->setFixedHeight(24);
            auto* v = new QLabel(QStringLiteral("—"), pane);
            v->setObjectName(QStringLiteral("FieldValue"));
            v->setFixedHeight(24);
            v->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            v->setTextInteractionFlags(Qt::TextSelectableByMouse);
            grid->addWidget(k, i, 0);
            grid->addWidget(v, i, 1);
            fieldValues_[i] = v;
        }
        grid->setColumnStretch(1, 1);
        lay->addLayout(grid);

        hint_ = new QLabel(pane);
        hint_->setObjectName(QStringLiteral("HintBox"));
        hint_->setWordWrap(true);
        hint_->setContentsMargins(8, 6, 8, 6);
        hint_->hide();
        lay->addWidget(hint_);

        lay->addStretch(1);

        // 「用编辑器打开」放在信息区最下面：它是针对当前文件的操作，
        // 跟文件信息同属一个上下文，比塞在工具栏更贴切。
        openWithBtn_ = new QPushButton(pane);
        openWithBtn_->setObjectName(QStringLiteral("SidebarAction"));
        openWithBtn_->setCursor(Qt::PointingHandCursor);
        openWithBtn_->setMinimumHeight(dim::size_control_height);
        openWithBtn_->setText(tr("用编辑器打开"));
        openWithBtn_->setEnabled(false);
        connect(openWithBtn_, &QPushButton::clicked, this, [this] { openWithEditor(); });
        lay->addWidget(openWithBtn_);
        return pane;
    }

    QWidget* buildFilmstrip(QWidget* parent) {
        auto* strip = new QWidget(parent);
        strip->setObjectName(QStringLiteral("Filmstrip"));
        strip->setFixedHeight(dim::size_filmstrip_height);

        auto* outer = new QHBoxLayout(strip);
        outer->setContentsMargins(8, 0, 8, 0);
        outer->setSpacing(0);

        stripScroll_ = new QScrollArea(strip);
        stripScroll_->setWidgetResizable(true);
        stripScroll_->setFrameShape(QFrame::NoFrame);
        stripScroll_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        // 设计稿 §5.5：不显示滚动条，靠滚轮横向滚
        stripScroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        stripScroll_->installEventFilter(this);

        stripHost_ = new QWidget(stripScroll_);
        // 整个目录共享一个滚动范围，只有视口附近存在真实控件。
        connect(stripScroll_->horizontalScrollBar(), &QScrollBar::valueChanged,
                this, [this] { syncStripViewport(); });
        stripScroll_->setWidget(stripHost_);
        // 画廊自己处理拖拽平移和点击选中（子项忽略鼠标事件后冒泡到这里）
        stripScroll_->viewport()->installEventFilter(this);
        stripScroll_->viewport()->setCursor(Qt::OpenHandCursor);

        outer->addWidget(stripScroll_, 1);
        return strip;
    }

    void buildStatusBar() {
        fileLabel_ = new QLabel(this);
        fileLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        infoLabel_ = new QLabel(this);
        infoLabel_->setObjectName(QStringLiteral("StatusInfo"));
        zoomLabel_ = new QLabel(this);
        zoomLabel_->setObjectName(QStringLiteral("StatusZoom"));
        zoomLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        zoomLabel_->setMinimumWidth(90);

        pageHint_ = new QLabel(this);
        pageHint_->setObjectName(QStringLiteral("StatusInfo"));
        statusBar()->addWidget(pageHint_);
        statusBar()->addWidget(fileLabel_, 1);
        statusBar()->addPermanentWidget(infoLabel_);
        statusBar()->addPermanentWidget(zoomLabel_);

        connect(canvas_, &CanvasWidget::scaleChanged, this, [this](double s) {
            fitAct_->setChecked(!current_.isEmpty() && canvas_->isFitMode());
            const int pct = qRound(s * 100.0);
            zoomLabel_->setText(QStringLiteral("%1%").arg(pct));
            // 按整数百分比去重：滚轮连续缩放不会刷满日志
            if (pct != lastLoggedZoom_) {
                lastLoggedZoom_ = pct;
                v233::log::Info(QStringLiteral("zoom"), QStringLiteral("%1%").arg(pct));
            }
        });
    }

    // ------------------------------------------------------------ 刷新
    void setEmptyMode(bool empty) {
        deleteAct_->setEnabled(!empty && !current_.isEmpty());
        content_->setCurrentIndex(empty ? 0 : 1);
        sidebar_->setVisible(!empty && sidebarVisible_);
        filmstrip_->setVisible(!empty);
        if (empty) {
            titleLabel_->setFullText(QStringLiteral("233View"));
            // 空状态左下角要有明确文案（Figma 稿），原来这里是清空的，
            // 状态栏只剩一块空白，看着像坏了。
            fileLabel_->setObjectName(QStringLiteral("StatusInfo"));
            fileLabel_->setText(tr("未打开文件"));
            fileLabel_->style()->unpolish(fileLabel_);
            fileLabel_->style()->polish(fileLabel_);
            infoLabel_->clear();
            zoomLabel_->clear();
            setWindowTitle(tr("233View"));
        }
    }

    // ------------------------------------------------------------ 动画（GIF）
    // QMovie 负责解码和帧节拍；画布只负责「换像素、不动缩放」，
    // 这样播放过程中滚轮缩放、拖拽都不会被打断。
    void stopAnimation() {
        if (!movie_) return;
        movie_->stop();
        movie_->disconnect();
        movie_->deleteLater();
        movie_ = nullptr;
    }

    bool startAnimation(const QString& path) {
        auto* movie = new QMovie(path, QByteArrayLiteral("gif"), this);
        if (!movie->isValid() || movie->frameCount() < 2) {
            // 单帧 GIF 当静态图处理，免得白搭一个定时器
            delete movie;
            return false;
        }
        movie->setCacheMode(QMovie::CacheNone);
        movie_ = movie;

        connect(movie, &QMovie::frameChanged, this, [this] {
            if (!movie_) return;
            canvas_->updateFrame(movie_->currentPixmap().toImage());
        });

        // 先用第一帧把尺寸和缩放定下来，再开始播放
        if (!movie->jumpToFrame(0)) {
            stopAnimation();
            return false;
        }
        const QImage first = movie->currentPixmap().toImage();
        if (first.isNull()) {
            stopAnimation();
            return false;
        }
        canvas_->setImage(first);
        QTimer::singleShot(0, canvas_, &CanvasWidget::fitToWindow);
        movie->start();
        v233::log::Info(QStringLiteral("anim"),
                        QStringLiteral("GIF 播放 %1  帧=%2").arg(QFileInfo(path).fileName())
                            .arg(movie->frameCount()));
        return true;
    }

    void showLoadError(const QString& path, const QString& error) {
        pageHint_->hide();
        fileLabel_->setObjectName(QStringLiteral("StatusError"));
        fileLabel_->setText(tr("%1 · 打不开：%2").arg(QFileInfo(path).fileName(), error));
        fileLabel_->style()->unpolish(fileLabel_);
        fileLabel_->style()->polish(fileLabel_);
        // 画布中央也给出可操作的错误面板（06 §5.7 的 09 号帧），
        // 只改状态栏的话用户得盯着角落才发现失败。
        if (edgeOverlay_) {
            edgeOverlay_->showError(tr("这个文件解不开"), error);
        }
    }

    void refreshSidebar() {
        if (current_.isEmpty()) return;
        const QFileInfo fi(current_);

        preview_->setPixmap(QPixmap::fromImage(canvas_->image()).scaled(
            dim::size_sidebar_thumb, 120, Qt::KeepAspectRatio, Qt::SmoothTransformation));

        fieldValues_[0]->setText(fi.fileName());
        fieldValues_[0]->setToolTip(fi.fileName());
        fieldValues_[1]->setText(meta_.formatName.isEmpty() ? fi.suffix().toUpper()
                                                            : meta_.formatName);
        fieldValues_[2]->setText(QStringLiteral("%1 × %2 px")
                                     .arg(canvas_->image().width())
                                     .arg(canvas_->image().height()));
        fieldValues_[3]->setText(meta_.colorMode.isEmpty()
                                     ? QStringLiteral("—")
                                     : QStringLiteral("%1 · %2 bit")
                                           .arg(meta_.colorMode)
                                           .arg(meta_.bitDepth));
        fieldValues_[4]->setText(meta_.layerCount > 0 ? QString::number(meta_.layerCount)
                                                      : QStringLiteral("—"));
        fieldValues_[5]->setText(QLocale().formattedDataSize(fi.size()));
        fieldValues_[6]->setText(fi.lastModified().toString(QStringLiteral("yyyy-MM-dd")));

        QStringList hints;
        if (!boundsHint_.isEmpty()) hints << boundsHint_;
        if (!currentNote_.isEmpty()) hints << currentNote_;
        if (hints.isEmpty()) {
            hint_->hide();
        } else {
            hint_->setText(hints.join(QStringLiteral("\n")));
            hint_->show();
        }
    }

    static constexpr int stripPitch = StripItem::widthPx + dim::space_sm;

    void refreshFilmstrip() {
        if (current_.isEmpty()) return;
        const QString dir = QFileInfo(current_).absolutePath();
        const QDateTime modified = QFileInfo(dir).lastModified();
        if (stripDir_ == dir && stripModified_ == modified) {
            if (!stripScanning_) centerStrip();
            return;
        }
        clearStrip();
        stripDir_ = dir;
        stripModified_ = modified;
        stripScanning_ = true;
        const auto generation = ++stripGeneration_;
        auto* scan = new QFutureWatcher<QStringList>(this);
        connect(scan, &QFutureWatcher<QStringList>::finished, this, [this, scan, generation] {
            scan->deleteLater();
            if (generation != stripGeneration_) return;
            stripScanning_ = false;
            stripFiles_ = scan->result();
            stripHost_->setMinimumWidth(qMax(0, int(stripFiles_.size()) * stripPitch - dim::space_sm));
            centerStrip();
            // QScrollArea 要在下一轮布局后才有最终的滚动范围。
            QTimer::singleShot(0, this, [this, generation] {
                if (generation == stripGeneration_) centerStrip();
            });
        });
        scan->setFuture(QtConcurrent::run([dir] {
            return QDir(dir).entryList(ImageFilters(), QDir::Files, QDir::Name);
        }));
    }

    void centerStrip() {
        filmstrip_->setVisible(stripFiles_.size() > 1);
        if (stripFiles_.size() <= 1) return;
        const auto name = QFileInfo(current_).fileName();
        int index = int(stripFiles_.indexOf(name));
        if (index < 0) {
            for (int i = 0; i < stripFiles_.size(); ++i) {
                if (stripFiles_.at(i).compare(name, Qt::CaseInsensitive) == 0) { index = i; break; }
            }
        }
        const int offset = (stripScroll_->viewport()->width() - StripItem::widthPx) / 2;
        stripScroll_->horizontalScrollBar()->setValue(qMax(0, index * stripPitch - offset));
        syncStripViewport();
        for (auto it = stripItems_.begin(); it != stripItems_.end(); ++it)
            it.value()->setCurrent(it.key() == index);
    }

    void syncStripViewport() {
        if (stripFiles_.size() <= 1) return;
        const int left = stripScroll_->horizontalScrollBar()->value();
        const int right = left + stripScroll_->viewport()->width();
        const int first = qMax(0, left / stripPitch - 2);
        const int last = qMin(int(stripFiles_.size()) - 1, right / stripPitch + 2);
        if (!stripItems_.isEmpty() && stripItems_.firstKey() == first &&
            stripItems_.lastKey() == last) return;

        // 更新队列时先撤销已离开视口的任务，再回收控件。
        pendingThumbs_.clear();
        for (auto it = stripItems_.begin(); it != stripItems_.end();) {
            if (it.key() >= first && it.key() <= last) { ++it; continue; }
            it.value()->hide();
            it.value()->deleteLater();
            it = stripItems_.erase(it);
        }
        const QDir dir(stripDir_);
        for (int i = first; i <= last; ++i) {
            auto*& item = stripItems_[i];
            if (!item) {
                item = new StripItem(dir.absoluteFilePath(stripFiles_.at(i)), stripHost_);
                item->move(i * stripPitch, 4);
                item->onClicked = [this](const QString& p) { loadPath(p); };
                item->setCurrent(item->path().compare(current_, Qt::CaseInsensitive) == 0);
                item->show();
            }
            if (!item->loaded) pendingThumbs_.append(item);
        }
        const int center = (left + right) / 2;
        std::sort(pendingThumbs_.begin(), pendingThumbs_.end(), [center](auto* a, auto* b) {
            return qAbs(a->geometry().center().x() - center) < qAbs(b->geometry().center().x() - center);
        });
        if (!pendingThumbs_.isEmpty()) {
            thumbClock_.start();
            thumbPump_->start();
        }
    }

    // 缩略图缓存：先查内存，再查磁盘，最后才解码。
    // 键包含修改时间与大小，文件被改过就自动失效。
    // 磁盘这一层是关键——大文件（几百 MB 的 PSD）第一次解码慢，
    // 之后直接读 PNG，不再重复解析。所以大文件也不需要"降级成格式图标"。
    void loadThumb(StripItem* item) {
        const QString path = item->path();
        const QFileInfo fi(path);
        const QString key = QStringLiteral("%1|%2|%3|%4")
                                .arg(fi.absoluteFilePath())
                                .arg(fi.lastModified().toMSecsSinceEpoch())
                                .arg(fi.size())
                                .arg(dim::size_filmstrip_thumb);
        if (const auto* hit = stripCache_.object(key)) {
            item->setThumb(*hit);
            return;
        }
        const QString disk = ThumbCachePath(key);
        auto* job = new QFutureWatcher<QImage>(this);
        thumbActive_ = true;
        thumbPump_->stop();
        connect(job, &QFutureWatcher<QImage>::finished, this,
                [this, job, key, target = QPointer<StripItem>(item), generation = stripGeneration_] {
            job->deleteLater();
            thumbActive_ = false;
            if (target && generation == stripGeneration_ && stripItems_.values().contains(target.data())) {
                pendingThumbs_.removeAll(target.data());
                const auto pm = QPixmap::fromImage(job->result());
                stripCache_.insert(key, new QPixmap(pm), 1);
                target->setThumb(pm);
                if (!cacheTimer_.isActive()) cacheTimer_.start(3000);
            }
            thumbPump_->start();
        });
        job->setFuture(QtConcurrent::run(&decodePool_, [path, disk] {
            if (!disk.isEmpty()) {
                QImage cached(disk);
                if (!cached.isNull()) {
                    v233::cache::Touch(disk);
                    return cached;
                }
            }
            auto img = decodeImage(path, -1, dim::size_filmstrip_thumb).image;
            if (!disk.isEmpty() && !img.isNull()) {
                QDir().mkpath(QFileInfo(disk).absolutePath());
                img.save(disk, "PNG");
            }
            return img;
        }));
    }

    // 缓存文件路径：%LOCALAPPDATA%\233View\thumbs\<md5>.png
    static QString ThumbCachePath(const QString& key) {
        const QString base = v233::cache::Root();
        if (base.isEmpty()) return QString();
        const QByteArray hash =
            QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Md5).toHex();
        return base + QStringLiteral("/thumbs/") + QString::fromLatin1(hash) +
               QStringLiteral(".png");
    }

    void clearStrip() {
        thumbPump_->stop();
        pendingThumbs_.clear();
        stripFiles_.clear();
        for (auto* item : stripItems_) {
            item->hide();
            item->deleteLater();
        }
        stripItems_.clear();
        stripHost_->setMinimumWidth(0);
    }

    // 滚轮缩放时在画布正中弹一个半透明百分比，停手 700ms 后淡出
    void showZoomHud(double scale) {
        if (!zoomHud_) return;

        zoomHud_->setPercent(qRound(scale * 100.0));
        centerZoomHud();
        zoomHud_->show();
        zoomHud_->raise();

        zoomHudHide_->start();

        // 已经在显示就别重播淡入，避免连续滚轮时闪
        if (zoomHudFx_->opacity() < 0.85) {
            zoomHudFade_->stop();
            zoomHudFade_->setDuration(80);  // tokens.motion.hover
            zoomHudFade_->setStartValue(zoomHudFx_->opacity());
            zoomHudFade_->setEndValue(0.9);
            zoomHudFade_->start();
        }
    }

    void fadeZoomHud() {
        if (!zoomHud_ || !zoomHud_->isVisible()) return;
        zoomHudFade_->stop();
        zoomHudFade_->setDuration(240);
        zoomHudFade_->setStartValue(zoomHudFx_->opacity());
        zoomHudFade_->setEndValue(0.0);
        zoomHudFade_->start();
    }

    void centerZoomHud() {
        if (!zoomHud_ || !canvas_) return;
        const QSize s = zoomHud_->size();
        zoomHud_->move((canvas_->width() - s.width()) / 2,
                       (canvas_->height() - s.height()) / 2);
    }

    // 每次事件循环处理一张缩略图：整条胶片条立刻可见，真图逐渐填进来。
    // 最多保留一个胶片条任务，避免切图时积压解码。
    void pumpOneThumb() {
        if (thumbActive_) { thumbPump_->stop(); return; }
        if (pendingThumbs_.isEmpty()) {
            thumbPump_->stop();
            v233::log::Info(QStringLiteral("strip"),
                             QStringLiteral("胶片条视口填充完成，用时 %1ms，控件 %2/%3")
                                 .arg(thumbClock_.elapsed()).arg(stripItems_.size()).arg(stripFiles_.size()));
            return;
        }
        auto* item = pendingThumbs_.takeFirst();
        loadThumb(item);
    }

    // 胶片条滚轮转成横向滚动（滚动条被藏掉了，没有别的滚动方式）
    // 同时处理「按住拖拽平移」和「点击选中」——两者都在 viewport 上判定，
    // 因为 StripItem 已经忽略鼠标事件，会冒泡到这里。
    bool eventFilter(QObject* obj, QEvent* ev) override {
        if (obj == canvas_ && ev->type() == QEvent::Paint && !current_.isEmpty() && !firstPaint_) {
            firstPaint_ = true;
            v233::log::Info(QStringLiteral("firstPaint"), QStringLiteral("首张画布开始绘制"));
        }
        // 边缘状态覆盖层跟随内容区尺寸（它没有布局管理，靠这里同步）
        if (content_ && obj == content_ && ev->type() == QEvent::Resize) {
            if (edgeOverlay_) edgeOverlay_->setGeometry(content_->rect());
        }
        // 3D 视图跟随画布尺寸重渲染（窗口拉伸/侧栏开关都会触发）
        if (canvas_ && obj == canvas_ && ev->type() == QEvent::Resize && is3d_) {
            renderScene3D(false);
        }
        if (stripScroll_ && obj == stripScroll_ && ev->type() == QEvent::Wheel) {
            auto* we = static_cast<QWheelEvent*>(ev);
            QScrollBar* hb = stripScroll_->horizontalScrollBar();
            if (hb) {
                const int delta = we->angleDelta().y() != 0 ? we->angleDelta().y()
                                                            : we->angleDelta().x();
                hb->setValue(hb->value() - delta);
                return true;
            }
        }

        if (stripScroll_ && obj == stripScroll_->viewport()) {
            if (ev->type() == QEvent::Resize) syncStripViewport();
            QScrollBar* hb = stripScroll_->horizontalScrollBar();
            if (!hb) return QMainWindow::eventFilter(obj, ev);

            if (ev->type() == QEvent::MouseButtonPress) {
                auto* me = static_cast<QMouseEvent*>(ev);
                if (me->button() == Qt::LeftButton) {
                    stripDragging_ = false;
                    stripPressPos_ = me->pos();
                    stripPressValue_ = hb->value();
                }
            } else if (ev->type() == QEvent::MouseMove) {
                auto* me = static_cast<QMouseEvent*>(ev);
                if (me->buttons() & Qt::LeftButton) {
                    const int dx = me->pos().x() - stripPressPos_.x();
                    // 超过阈值才算拖拽，否则轻微抖动会把点击吃掉
                    if (!stripDragging_ && qAbs(dx) > 4) {
                        stripDragging_ = true;
                        stripScroll_->viewport()->setCursor(Qt::ClosedHandCursor);
                    }
                    if (stripDragging_) {
                        hb->setValue(stripPressValue_ - dx);
                        return true;
                    }
                }
            } else if (ev->type() == QEvent::MouseButtonRelease) {
                auto* me = static_cast<QMouseEvent*>(ev);
                if (me->button() == Qt::LeftButton) {
                    stripScroll_->viewport()->setCursor(Qt::OpenHandCursor);
                    const bool wasDrag = stripDragging_;
                    stripDragging_ = false;
                    if (!wasDrag) {
                        // 没拖动 → 当成点击：找光标下的项
                        QWidget* hit = stripScroll_->viewport()->childAt(me->pos());
                        while (hit && !dynamic_cast<StripItem*>(hit)) {
                            hit = hit->parentWidget();
                        }
                        if (auto* item = dynamic_cast<StripItem*>(hit)) item->activate();
                    }
                    return true;
                }
            }
        }
        return QMainWindow::eventFilter(obj, ev);
    }

    // ------------------------------------------------------------ 动作
    void openFileDialog() {
        const QString path = QFileDialog::getOpenFileName(
            this, tr("打开图像"), current_.isEmpty() ? QString() : QFileInfo(current_).absolutePath(),
            tr("图片与模型 (%1);;所有文件 (*.*)").arg(ImageFilters().join(QLatin1Char(' '))));
        if (!path.isEmpty()) loadPath(path);
    }

    void showSettings() {
        // 独立非模态窗口：首次创建，之后复用并提到前台（docs/08 §1）
        if (!settingsWin_) {
            settingsWin_ = new v233::SettingsWindow(this);
            settingsWin_->setShortcuts(shortcutGroups());
            settingsWin_->setHooks([this] { applyTheme(); }, [this] { retranslate(); });
        }
        settingsWin_->present();
    }

    // 设置页「快捷键」表：直接取主窗口真实绑定，不抄文档（DSH §1.4）
    QVector<v233::ShortcutGroup> shortcutGroups() const {
        auto key = [](QAction* a) { return a ? a->shortcut().toString(QKeySequence::NativeText) : QString(); };
        QVector<v233::ShortcutGroup> groups;
        {
            v233::ShortcutGroup g;
            g.titleId = QStringLiteral("KS-g1");
            g.rows.push_back({QStringLiteral("KS-a1"), key(openAct_)});
            g.rows.push_back({QStringLiteral("FI-delete"), key(deleteAct_)});
            groups.push_back(g);
        }
        {
            v233::ShortcutGroup g;
            g.titleId = QStringLiteral("KS-g2");
            g.rows.push_back({QStringLiteral("KS-a2"), key(fitAct_)});
            g.rows.push_back({QStringLiteral("KS-a3"), key(actualAct_)});
            g.rows.push_back({QStringLiteral("KS-a4"), key(zoomOutAct_)});
            g.rows.push_back({QStringLiteral("KS-a5"), key(rotateAct_)});
            g.rows.push_back({QStringLiteral("KS-a6"), key(fullAct_)});
            groups.push_back(g);
        }
        {
            v233::ShortcutGroup g;
            g.titleId = QStringLiteral("KS-g3");
            g.rows.push_back({QStringLiteral("KS-a8"), key(prevAct_)});
            g.rows.push_back({QStringLiteral("KS-a9"), QStringLiteral("↑ / ↓   ·   PgUp / PgDn")});
            g.rows.push_back({QStringLiteral("KS-a10"), key(artboardsAct_)});
            groups.push_back(g);
        }
        {
            v233::ShortcutGroup g;
            g.titleId = QStringLiteral("KS-g4");
            g.rows.push_back({QStringLiteral("KS-a11"), key(sidebarAct_)});
            g.rows.push_back({QStringLiteral("KS-a12"), key(settingsAct_)});
            groups.push_back(g);
        }
        return groups;
    }

    // 语言切换后主窗口自己的文案（动作名即 tooltip）
    void retranslate() {
        using v233::i18n::T;
        deleteAct_->setText(T("FI-delete"));
        deleteAct_->setToolTip(T("FI-delete") + QStringLiteral(" (Del)"));
        openWithAct_->setText(T("KS-a14"));
        if (openAct_) openAct_->setText(T("KS-a1"));
        if (fitAct_) fitAct_->setText(T("KS-a2"));
        if (actualAct_) actualAct_->setText(T("KS-a3"));
        if (zoomOutAct_) zoomOutAct_->setText(T("KS-a4"));
        if (zoomInAct_) zoomInAct_->setText(T("KS-a4"));
        if (rotateAct_) rotateAct_->setText(T("KS-a5"));
        if (fullAct_) fullAct_->setText(T("KS-a6"));
        if (prevAct_) prevAct_->setText(T("KS-a8"));
        if (nextAct_) nextAct_->setText(T("KS-a8"));
        pageUpAct_->setText(T("KS-prev-page"));
        pageUpAct_->setToolTip(T("KS-prev-page") + QStringLiteral(" (↑ / PgUp)"));
        pageDownAct_->setText(T("KS-next-page"));
        pageDownAct_->setToolTip(T("KS-next-page") + QStringLiteral(" (↓ / PgDn)"));
        updatePageHint();
        if (artboardsAct_) artboardsAct_->setText(T("KS-a10"));
        if (sidebarAct_) sidebarAct_->setText(T("KS-a11"));
        if (settingsAct_) {
            settingsAct_->setText(T("KS-a12"));
            settingsAct_->setToolTip(QStringLiteral("%1 (Ctrl+,)").arg(T("KS-a12")));
        }
        if (emptyTitle_) emptyTitle_->setText(T("E-1"));
        if (emptySub_) emptySub_->setText(T("E-2"));
    }

    QTimer cacheTimer_;
    CanvasWidget* canvas_ = nullptr;
    QStackedWidget* content_ = nullptr;
    QWidget* sidebar_ = nullptr;
    QWidget* filmstrip_ = nullptr;
    QLabel* preview_ = nullptr;
    QLabel* hint_ = nullptr;
    QLabel* fieldValues_[7]{};
    QLabel* appPixmapLabel_ = nullptr;
    FileNameLabel* titleLabel_ = nullptr;
    QWidget* stripHost_ = nullptr;
    QScrollArea* stripScroll_ = nullptr;
    QMap<int, StripItem*> stripItems_;
    QStringList stripFiles_;
    QString stripDir_;
    QDateTime stripModified_;
    quint64 stripGeneration_ = 0;
    bool stripScanning_ = false;
    QMovie* movie_ = nullptr;
    bool stripDragging_ = false;
    QPoint stripPressPos_;
    int stripPressValue_ = 0;
    QCache<QString, QPixmap> stripCache_{600};
    // 只排队视口及两侧各两张，滚动时移除不可见任务。
    QTimer* thumbPump_ = nullptr;
    QList<StripItem*> pendingThumbs_;
    QElapsedTimer thumbClock_;

    QWidget* toolbar_ = nullptr;
    v233::EdgeOverlay* edgeOverlay_ = nullptr;
    QPushButton* openWithBtn_ = nullptr;  // 侧栏底部：用编辑器打开
    ZoomHud* zoomHud_ = nullptr;
    QGraphicsOpacityEffect* zoomHudFx_ = nullptr;
    QPropertyAnimation* zoomHudFade_ = nullptr;
    QTimer* zoomHudHide_ = nullptr;
    int lastLoggedZoom_ = -1;
    bool dwmApplied_ = false;
    QWidget* captionBar_ = nullptr;
    QToolButton* minBtn_ = nullptr;
    QToolButton* maxBtn_ = nullptr;
    QToolButton* closeBtn_ = nullptr;

    QAction* deleteAct_ = nullptr;
    QAction* openAct_ = nullptr;
    QAction* fitAct_ = nullptr;
    QAction* actualAct_ = nullptr;
    QAction* zoomOutAct_ = nullptr;
    QAction* zoomInAct_ = nullptr;
    QAction* rotateAct_ = nullptr;
    QAction* fullAct_ = nullptr;
    QAction* prevAct_ = nullptr;
    QAction* nextAct_ = nullptr;
    QAction* pageUpAct_ = nullptr;
    QAction* pageDownAct_ = nullptr;
    QAction* artboardsAct_ = nullptr;
    QAction* sidebarAct_ = nullptr;
    QAction* settingsAct_ = nullptr;
    QAction* openWithAct_ = nullptr;

    QLabel* pageHint_ = nullptr;
    QLabel* fileLabel_ = nullptr;
    QLabel* infoLabel_ = nullptr;
    QLabel* zoomLabel_ = nullptr;

    // 设置窗口（独立非模态；复用单实例）
    v233::SettingsWindow* settingsWin_ = nullptr;
    QLabel* emptyTitle_ = nullptr;
    QLabel* emptySub_ = nullptr;
    QToolButton* emptyOpenButton_ = nullptr;

    quint64 statusGeneration_ = 0;
    bool flashing_ = false;
    QString normalStatus_, normalStatusName_;
    v233::viewer::FileSession& session_;
    v233::viewer::FileStamp loadedStamp_;
    QThreadPool decodePool_;
    std::shared_ptr<std::atomic_bool> request_;
    QString loadingPath_;
    int loadingPage_ = -1;
    bool thumbActive_ = false;
    bool busy_ = false;
    QString failedPath_;
    QString current_;
    QString currentNote_;
    QString boundsHint_;
    ImageMeta meta_;
    bool firstPaint_ = false;
    bool sidebarVisible_ = true;
    int pageCount_ = 1;
    int pageIndex_ = 0;
};

namespace {

// Explorer can keep showing cached AppX icons after Store apps update. The
// installer also registers a scheduled refresh; this is a no-task-scheduler
// fallback that only runs when the viewer starts and the index is stale.
void RefreshPackageLogoIndexIfStale() {
    const QString appDir = QCoreApplication::applicationDirPath();
    const QString index = appDir + QStringLiteral("/package-logos.sha256");
    const QString script = appDir + QStringLiteral("/index-package-logos.ps1");
    const QFileInfo indexInfo(index);
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const bool stale = !QFileInfo::exists(script) ? false :
        (!indexInfo.exists() || indexInfo.lastModified().toUTC().secsTo(now) > 24 * 3600);
    if (!stale) return;
    const QString powershell = QDir::toNativeSeparators(
        qEnvironmentVariable("SystemRoot", QStringLiteral("C:\\Windows")) +
        QStringLiteral("/System32/WindowsPowerShell/v1.0/powershell.exe"));
    QProcess::startDetached(powershell, {
        QStringLiteral("-NoProfile"),
        QStringLiteral("-NonInteractive"),
        QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"),
        QStringLiteral("-WindowStyle"), QStringLiteral("Hidden"),
        QStringLiteral("-File"), QDir::toNativeSeparators(script),
        QStringLiteral("-Directory"), QDir::toNativeSeparators(appDir),
    });
}

}  // namespace

int main(int argc, char** argv) {
    // 界面缩放必须在 QApplication 之前定（Qt 的高 DPI 缩放只在启动时读一次）
    const QString scaleFactor = v233::cfg::Config::PeekScaleFactor();
    if (!scaleFactor.isEmpty()) qputenv("QT_SCALE_FACTOR", scaleFactor.toUtf8());

    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("233View"));
    app.setOrganizationName(QStringLiteral("233View"));
    app.setApplicationVersion(QStringLiteral(V233_VERSION_STRING));
    app.setApplicationDisplayName(QStringLiteral(V233_PRODUCT_NAME));
    // Reserve before constructing any windows or starting background services.
    const QStringList args = app.arguments();
    const QString path = args.size() > 1 && !args.at(1).startsWith(QLatin1Char('-'))
        ? args.at(1) : QString();
    v233::viewer::FileSession session;
    if (!path.isEmpty() && session.reserve(path) == v233::viewer::FileSession::Result::Existing)
        return 0;
    v233::log::Init();
    v233::log::Info(QStringLiteral("startup"),
                    QStringLiteral("%1 %2 (%3)")
                        .arg(QStringLiteral(V233_PRODUCT_NAME),
                             QStringLiteral(V233_VERSION_STRING),
                             QStringLiteral(V233_BUILD_ID)));
    QTimer::singleShot(2000, &app, &RefreshPackageLogoIndexIfStale);

    // 设置：读 ini → 语言 → 主题（默认跟随系统）→ 全局样式
    v233::cfg::Config::Get().Load();
    v233::i18n::Set(v233::cfg::Config::Get().lang);
    // 验收钩子：V233_LANG=en|it|ja|zh-Hant|zh-Hans 临时覆盖语言（截图走查用）
    const QString envLang = qEnvironmentVariable("V233_LANG");
    if (!envLang.isEmpty()) {
        v233::i18n::Set(v233::cfg::Config::LangFromCode(envLang));
    }

    // V233_THEME=light 仍可用于验收截图（优先级高于 ini，见 docs/07 §5.5）
    const QString envTheme = qEnvironmentVariable("V233_THEME");
    if (envTheme.compare(QStringLiteral("light"), Qt::CaseInsensitive) == 0) {
        v233::ui::SetMode(v233::ui::Mode::Light);
    } else if (envTheme.compare(QStringLiteral("dark"), Qt::CaseInsensitive) == 0) {
        v233::ui::SetMode(v233::ui::Mode::Dark);
    } else if (envTheme.compare(QStringLiteral("pink"), Qt::CaseInsensitive) == 0) {
        v233::ui::SetMode(v233::ui::Mode::Pink);
    } else {
        v233::ui::SetMode(v233::cfg::Config::Get().theme);
    }

    MainWindow window(session);
    window.show();
    if (!path.isEmpty()) window.loadPath(path);

    // 跟随系统主题：Windows 改「应用模式」时立刻重上样式
    QObject::connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, &window,
                     [&window] {
                         if (v233::ui::CurrentMode() == v233::ui::Mode::System) window.applyTheme();
                     });

    // 验收钩子：V233_OPEN_SETTINGS=1 启动即打开设置窗口（截图/走查用）
    if (qEnvironmentVariableIsSet("V233_OPEN_SETTINGS")) {
        QTimer::singleShot(300, &window, [&window] { window.openSettingsForTest(); });
    }

    return app.exec();
}
