#include "default_app.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QSettings>
#include <QStringList>

#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>

namespace v233 {
namespace deflt {
namespace {

// 检测用：这四种决定了「双击图片能不能用 233VIEW 打开」
const QStringList kImageExts = {QStringLiteral(".png"), QStringLiteral(".jpg"),
                                QStringLiteral(".jpeg"), QStringLiteral(".webp")};

// 表格 + 注册用的九种格式（顺序与 docs/08 §3 一致）
const QStringList kKnownExts = {QStringLiteral(".psd"), QStringLiteral(".psb"),
                                QStringLiteral(".ai"),  QStringLiteral(".pdf"),
                                QStringLiteral(".eps"), QStringLiteral(".svg"),
                                QStringLiteral(".png"), QStringLiteral(".jpg"),
                                QStringLiteral(".webp")};

QString ExePath() { return QDir::toNativeSeparators(QCoreApplication::applicationFilePath()); }

QString ProgIdFor(const QString& ext) {
    QSettings s(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\") + ext +
                    QStringLiteral("\\UserChoice"),
                QSettings::NativeFormat);
    return s.value(QStringLiteral("ProgId")).toString();
}

// 从 ProgId / 已知名字里推断一个给人看的程序名
QString FriendlyFromProgId(const QString& progId, const QString& ext) {
    if (progId.isEmpty()) return QString();
    if (progId.startsWith(QStringLiteral("233VIEW"), Qt::CaseInsensitive)) return QStringLiteral("233VIEW");

    // UserChoice 只给 ProgId，真正的 FriendlyAppName 一般在 Applications 或 ProgId 下
    QSettings app(QStringLiteral("HKEY_CURRENT_USER\\Software\\Classes\\") + progId, QSettings::NativeFormat);
    const QString friendly = app.value(QStringLiteral("FriendlyTypeName")).toString();
    if (!friendly.isEmpty()) return friendly;

    const QString lower = progId.toLower();
    if (lower.contains(QStringLiteral("photoshop")) || lower.contains(QStringLiteral("photoshop.image"))) {
        return QStringLiteral("Photoshop");
    }
    if (lower.contains(QStringLiteral("illustrator"))) return QStringLiteral("Illustrator");
    if (lower.contains(QStringLiteral("acrobat")) || lower.contains(QStringLiteral("pdf"))) {
        return QStringLiteral("Acrobat");
    }
    if (lower.contains(QStringLiteral("photos")) || lower == QStringLiteral("appxq0fevzme2pys62n3e0fbqa7peapykr8v") ||
        lower.contains(QStringLiteral("microsoft.photos"))) {
        return QStringLiteral("Photos");
    }
    if (lower.contains(QStringLiteral("chrome"))) return QStringLiteral("Chrome");
    if (lower.contains(QStringLiteral("edge"))) return QStringLiteral("Edge");
    if (lower.startsWith(QStringLiteral("applications\\"))) {
        return QFileInfo(progId.mid(13)).completeBaseName();
    }
    Q_UNUSED(ext);
    return progId;
}

bool RegSetString(HKEY root, const std::wstring& subKey, const wchar_t* valueName,
                  const std::wstring& data) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(root, subKey.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) !=
        ERROR_SUCCESS) {
        return false;
    }
    const DWORD bytes = static_cast<DWORD>((data.size() + 1) * sizeof(wchar_t));
    const LONG rc = RegSetValueExW(key, valueName, 0, REG_SZ,
                                   reinterpret_cast<const BYTE*>(data.c_str()), bytes);
    RegCloseKey(key);
    return rc == ERROR_SUCCESS;
}

bool RegDeleteTree(HKEY root, const std::wstring& subKey) {
    return RegDeleteTreeW(root, subKey.c_str()) == ERROR_SUCCESS;
}

std::wstring W(const QString& s) { return s.toStdWString(); }

}  // namespace

QString Clsid_233Thumb() { return QStringLiteral("{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}"); }

bool RegisteredWithWindows() {
    QSettings s(QStringLiteral("HKEY_CURRENT_USER\\Software\\RegisteredApplications"),
                QSettings::NativeFormat);
    return s.contains(QStringLiteral("233VIEW"));
}

QVector<FormatStatus> ProbeFormats() {
    QVector<FormatStatus> out;
    out.reserve(kKnownExts.size());
    for (const QString& ext : kKnownExts) {
        FormatStatus st;
        st.ext = ext;
        const QString progId = ProgIdFor(ext);
        st.appName = FriendlyFromProgId(progId, ext);
        if (progId.startsWith(QStringLiteral("233VIEW"), Qt::CaseInsensitive)) {
            st.state = AppState::Ours;
            st.appName = QStringLiteral("233VIEW");
        } else if (progId.isEmpty()) {
            st.state = AppState::None;
        } else {
            st.state = AppState::Other;
        }
        out.push_back(st);
    }
    return out;
}

DefaultState ProbeDefaultState(QString* currentAppName) {
    if (!RegisteredWithWindows()) {
        if (currentAppName) currentAppName->clear();
        return DefaultState::NotRegistered;
    }
    int ours = 0;
    QString firstOther;
    for (const QString& ext : kImageExts) {
        const QString progId = ProgIdFor(ext);
        if (progId.startsWith(QStringLiteral("233VIEW"), Qt::CaseInsensitive)) {
            ++ours;
        } else if (firstOther.isEmpty() && !progId.isEmpty()) {
            firstOther = FriendlyFromProgId(progId, ext);
        }
    }
    if (ours == kImageExts.size()) {
        if (currentAppName) *currentAppName = QStringLiteral("233VIEW");
        return DefaultState::IsDefault;
    }
    if (ours > 0) {
        if (currentAppName) *currentAppName = QStringLiteral("233VIEW");
        return DefaultState::Partial;
    }
    if (currentAppName) *currentAppName = firstOther;
    return DefaultState::NotDefault;
}

bool RegisterAsHandler() {
    const std::wstring exe = W(ExePath());
    const std::wstring quoted = L"\"" + exe + L"\" \"%1\"";
    const std::wstring cls = L"Software\\Classes\\";

    bool ok = true;
    // 1. ProgID
    ok &= RegSetString(HKEY_CURRENT_USER, cls + L"233VIEW.Image", nullptr,
                       QStringLiteral("233VIEW \u56fe\u7247").toStdWString());
    ok &= RegSetString(HKEY_CURRENT_USER, cls + L"233VIEW.Image\\DefaultIcon", nullptr,
                       exe + L",0");
    ok &= RegSetString(HKEY_CURRENT_USER, cls + L"233VIEW.Image\\shell\\open\\command", nullptr,
                       quoted);

    // 2. Applications\<exe>
    const std::wstring appKey = cls + L"Applications\\" + W(QFileInfo(ExePath()).fileName());
    ok &= RegSetString(HKEY_CURRENT_USER, appKey, L"FriendlyAppName", L"233VIEW");
    ok &= RegSetString(HKEY_CURRENT_USER, appKey + L"\\shell\\open\\command", nullptr, quoted);
    for (const QString& ext : kKnownExts) {
        ok &= RegSetString(HKEY_CURRENT_USER, appKey + L"\\SupportedTypes", W(ext).c_str(), L"");
    }

    // 3. Capabilities
    ok &= RegSetString(HKEY_CURRENT_USER, L"Software\\233VIEW\\Capabilities", L"ApplicationName",
                       L"233VIEW");
    ok &= RegSetString(HKEY_CURRENT_USER, L"Software\\233VIEW\\Capabilities",
                       L"ApplicationDescription",
                       QStringLiteral("\u770b\u56fe + \u8d44\u6e90\u7ba1\u7406\u5668\u7f29\u7565\u56fe")
                           .toStdWString());
    for (const QString& ext : kKnownExts) {
        ok &= RegSetString(HKEY_CURRENT_USER, L"Software\\233VIEW\\Capabilities\\FileAssociations",
                           W(ext).c_str(), L"233VIEW.Image");
    }

    // 4. RegisteredApplications —— 这一条才让它出现在「默认应用」里
    ok &= RegSetString(HKEY_CURRENT_USER, L"Software\\RegisteredApplications", L"233VIEW",
                       L"Software\\233VIEW\\Capabilities");

    NotifyShellAssocChanged();
    return ok;
}

void OpenDefaultAppsSettings() {
    // Win11 22H2+ 支持按 registeredAppUser 定位；旧版会忽略参数落到主页
    const HINSTANCE rc = ShellExecuteW(nullptr, L"open",
                                       L"ms-settings:defaultapps?registeredAppUser=233VIEW",
                                       nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(rc) <= 32) {
        ShellExecuteW(nullptr, L"open", L"ms-settings:defaultapps", nullptr, nullptr, SW_SHOWNORMAL);
    }
}

bool ThumbnailRegistered() {
    QSettings user(QStringLiteral("HKEY_CURRENT_USER\\Software\\Classes\\CLSID\\") + Clsid_233Thumb() +
                       QStringLiteral("\\InprocServer32"),
                   QSettings::NativeFormat);
    if (!user.value(QStringLiteral(".")).toString().isEmpty()) return true;
    QSettings machine(QStringLiteral("HKEY_LOCAL_MACHINE\\SOFTWARE\\Classes\\CLSID\\") +
                          Clsid_233Thumb() + QStringLiteral("\\InprocServer32"),
                      QSettings::NativeFormat);
    return !machine.value(QStringLiteral(".")).toString().isEmpty();
}

bool RegisterThumbnail() {
    const QString dll = QFileInfo(QCoreApplication::applicationDirPath() +
                                  QStringLiteral("/233View.Thumb.dll"))
                            .absoluteFilePath();
    if (!QFileInfo::exists(dll)) return false;

    const std::wstring cls = L"Software\\Classes\\CLSID\\" + W(Clsid_233Thumb());
    bool ok = true;
    ok &= RegSetString(HKEY_CURRENT_USER, cls, nullptr, L"233View Thumbnail Provider");
    ok &= RegSetString(HKEY_CURRENT_USER, cls + L"\\InprocServer32", nullptr, W(QDir::toNativeSeparators(dll)));
    ok &= RegSetString(HKEY_CURRENT_USER, cls + L"\\InprocServer32", L"ThreadingModel", L"Apartment");

    const wchar_t* handler = L"{e357fccd-a995-4576-b01f-234630154e96}";
    const QStringList exts = {
        QStringLiteral(".psd"),  QStringLiteral(".psb"),  QStringLiteral(".ai"),
        QStringLiteral(".pdf"),  QStringLiteral(".eps"),  QStringLiteral(".svg"),
        QStringLiteral(".png"),  QStringLiteral(".jpg"),  QStringLiteral(".jpeg"),
        QStringLiteral(".gif"),  QStringLiteral(".bmp"),  QStringLiteral(".tif"),
        QStringLiteral(".tiff"), QStringLiteral(".ico"),  QStringLiteral(".heic"),
        QStringLiteral(".heif"), QStringLiteral(".avif"), QStringLiteral(".jxr"),
        QStringLiteral(".wdp")};
    for (const QString& ext : exts) {
        const std::wstring path = L"Software\\Classes\\" + W(ext) + L"\\ShellEx\\" + handler;
        ok &= RegSetString(HKEY_CURRENT_USER, path, nullptr, W(Clsid_233Thumb()));
    }
    NotifyShellAssocChanged();
    return ok;
}

bool UnregisterThumbnail() {
    const wchar_t* handler = L"{e357fccd-a995-4576-b01f-234630154e96}";
    const QStringList exts = {
        QStringLiteral(".psd"),  QStringLiteral(".psb"),  QStringLiteral(".ai"),
        QStringLiteral(".pdf"),  QStringLiteral(".eps"),  QStringLiteral(".svg"),
        QStringLiteral(".png"),  QStringLiteral(".jpg"),  QStringLiteral(".jpeg"),
        QStringLiteral(".gif"),  QStringLiteral(".bmp"),  QStringLiteral(".tif"),
        QStringLiteral(".tiff"), QStringLiteral(".ico"),  QStringLiteral(".heic"),
        QStringLiteral(".heif"), QStringLiteral(".avif"), QStringLiteral(".jxr"),
        QStringLiteral(".wdp")};
    for (const QString& ext : exts) {
        RegDeleteTree(HKEY_CURRENT_USER, L"Software\\Classes\\" + W(ext) + L"\\ShellEx\\" + handler);
    }
    RegDeleteTree(HKEY_CURRENT_USER, L"Software\\Classes\\CLSID\\" + W(Clsid_233Thumb()));
    NotifyShellAssocChanged();
    return true;
}

void NotifyShellAssocChanged() {
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

}  // namespace deflt
}  // namespace v233
