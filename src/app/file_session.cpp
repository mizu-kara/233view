#include "file_session.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QWidget>
#include <QWinEventNotifier>
#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <wrl/client.h>

namespace v233::viewer {
namespace {
QString keyFor(const QString& path) {
    QFileInfo file(path);
    QString key = file.canonicalFilePath();
    if (key.isEmpty()) key = file.absoluteFilePath();
    return QStringLiteral("233VIEW.File.") +
        QCryptographicHash::hash(key.toCaseFolded().toUtf8(), QCryptographicHash::Sha256).toHex();
}

BOOL CALLBACK grantFocus(HWND window, LPARAM data) {
    if (!GetPropW(window, reinterpret_cast<LPCWSTR>(data))) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    AllowSetForegroundWindow(pid);
    return FALSE;
}
}

struct FileSession::State {
    QString key;
    HWND hwnd = nullptr;
    HANDLE event = nullptr;
    std::unique_ptr<QWinEventNotifier> notifier;
    ~State() {
        if (hwnd) RemovePropW(hwnd, reinterpret_cast<LPCWSTR>(key.utf16()));
        notifier.reset();
        if (event) CloseHandle(event);
    }
};
FileSession::FileSession() = default;
FileSession::~FileSession() = default;
void FileSession::clear() { state_.reset(); }

FileSession::Result FileSession::reserve(const QString& path) {
    const QString key = keyFor(path);
    if (state_ && state_->key == key) return Result::Same;
    // Local isolates Windows sessions. Auto-reset coalesces bursts of double clicks.
    const auto name = (QStringLiteral("Local\\") + key).toStdWString();
    HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, name.c_str());
    if (ev && GetLastError() == ERROR_ALREADY_EXISTS) {
        EnumWindows(grantFocus, reinterpret_cast<LPARAM>(key.utf16()));
        SetEvent(ev);
        CloseHandle(ev);
        return Result::Existing;
    }
    clear();
    if (!ev) return Result::Claimed; // Never block opening a document on IPC failure.
    state_ = std::make_unique<State>();
    state_->key = key;
    state_->event = ev;
    return Result::Claimed;
}

FileSession::Result FileSession::claim(QWidget* window, const QString& path,
                                       std::function<void()> reactivate) {
    const auto result = reserve(path);
    if (result == Result::Existing || !state_ || state_->notifier) return result;
    const auto& key = state_->key;
    state_->hwnd = reinterpret_cast<HWND>(window->winId());
    SetPropW(state_->hwnd, reinterpret_cast<LPCWSTR>(key.utf16()), reinterpret_cast<HANDLE>(1));
    state_->notifier = std::make_unique<QWinEventNotifier>(state_->event);
    QObject::connect(state_->notifier.get(), &QWinEventNotifier::activated, state_->notifier.get(),
                     [fn = std::move(reactivate)] { fn(); }, Qt::QueuedConnection);
    return Result::Claimed;
}

static FileStamp handleStamp(HANDLE h) {
    BY_HANDLE_FILE_INFORMATION f{};
    if (!GetFileInformationByHandle(h, &f) || (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return {};
    auto join = [](DWORD hi, DWORD lo) { return (quint64(hi) << 32) | lo; };
    return {join(f.nFileIndexHigh, f.nFileIndexLow),
            join(f.ftLastWriteTime.dwHighDateTime, f.ftLastWriteTime.dwLowDateTime),
            join(f.nFileSizeHigh, f.nFileSizeLow), f.dwVolumeSerialNumber, true};
}

FileStamp stamp(const QString& path) {
    const auto native = QDir::toNativeSeparators(path).toStdWString();
    HANDLE h = CreateFileW(native.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    const auto result = handleStamp(h);
    CloseHandle(h);
    return result;
}

bool deletePermanently(const QString& path, FileStamp expected) {
    if (!expected.valid) return false;
    const auto native = QDir::toNativeSeparators(path).toStdWString();
    wchar_t root[MAX_PATH]{};
    if (!GetVolumePathNameW(native.c_str(), root, MAX_PATH) || GetDriveTypeW(root) != DRIVE_FIXED)
        return false;
    // Check and delete the same open file, even if the path changed during confirmation.
    HANDLE h = CreateFileW(native.c_str(), DELETE | FILE_READ_ATTRIBUTES, FILE_SHARE_READ,
                           nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    FILE_DISPOSITION_INFO disposition{TRUE};
    const bool ok = handleStamp(h) == expected &&
        SetFileInformationByHandle(h, FileDispositionInfo, &disposition, sizeof(disposition));
    CloseHandle(h);
    return ok;
}

bool recycle(QWidget* owner, const QString& path, FileStamp expected) {
    using Microsoft::WRL::ComPtr;
    if (!expected.valid || !QFileInfo(path).isFile()) return false;
    const auto native = QDir::toNativeSeparators(path).toStdWString();
    wchar_t root[MAX_PATH]{};
    if (!GetVolumePathNameW(native.c_str(), root, MAX_PATH) || GetDriveTypeW(root) != DRIVE_FIXED)
        return false;
    ComPtr<IFileOperation> op;
    ComPtr<IShellItem> item;
    BOOL aborted = TRUE;
    // Explicit recycle only. Never retry by unlinking or silently accepting a permanent delete.
    constexpr DWORD flags = FOFX_RECYCLEONDELETE | FOFX_EARLYFAILURE | FOF_WANTNUKEWARNING |
                            FOF_NOERRORUI | FOF_SILENT | FOF_NOCONFIRMATION | FOF_NO_CONNECTED_ELEMENTS;
    return SUCCEEDED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(&op))) &&
           SUCCEEDED(op->SetOwnerWindow(reinterpret_cast<HWND>(owner->winId()))) &&
           SUCCEEDED(op->SetOperationFlags(flags)) &&
           SUCCEEDED(SHCreateItemFromParsingName(native.c_str(), nullptr, IID_PPV_ARGS(&item))) &&
           SUCCEEDED(op->DeleteItem(item.Get(), nullptr)) &&
           stamp(path) == expected && SUCCEEDED(op->PerformOperations()) &&
           SUCCEEDED(op->GetAnyOperationsAborted(&aborted)) && !aborted && !QFileInfo::exists(path);
}
}
