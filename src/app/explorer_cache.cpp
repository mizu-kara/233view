#include "explorer_cache.h"

#include <windows.h>
#include <emptyvc.h>
#include <exdisp.h>
#include <shlobj.h>
#include <shlguid.h>
#include <wrl.h>

namespace v233::explorer {
namespace {
using namespace Microsoft::WRL;

// Limit the operation to the Windows Disk Cleanup "Thumbnail Cache" handler.
// Never run other cleanup categories, remove icon databases or terminate Explorer.
constexpr wchar_t kKey[] =
    L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer\\VolumeCaches\\Thumbnail Cache";
constexpr CLSID kThumbnailCleanup =
    {0x889900c3, 0x59f3, 0x4c2f, {0xae, 0x21, 0xa4, 0x09, 0xea, 0x01, 0xe6, 0x05}};

class Progress final : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IEmptyVolumeCacheCallBack> {
public:
    HRESULT STDMETHODCALLTYPE ScanProgress(DWORDLONG, DWORD, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PurgeProgress(DWORDLONG, DWORDLONG, DWORD, LPCWSTR) override { return S_OK; }
};

struct Key {
    HKEY handle = nullptr;
    ~Key() { if (handle) RegCloseKey(handle); }
};

HRESULT PurgeThumbnails(std::uint64_t& bytes) {
    Key key;
    auto status = RegOpenKeyExW(HKEY_LOCAL_MACHINE, kKey, 0, KEY_READ, &key.handle);
    if (status != ERROR_SUCCESS) return HRESULT_FROM_WIN32(status);
    wchar_t className[64]{};
    DWORD size = sizeof(className);
    status = RegGetValueW(key.handle, nullptr, nullptr, RRF_RT_REG_SZ, nullptr, className, &size);
    if (status != ERROR_SUCCESS) return HRESULT_FROM_WIN32(status);
    CLSID registered{};
    if (FAILED(IIDFromString(className, &registered)) || registered != kThumbnailCleanup)
        return REGDB_E_CLASSNOTREG;

    PWSTR appData = nullptr;
    HRESULT hr = SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &appData);
    if (FAILED(hr)) return hr;
    wchar_t root[MAX_PATH]{};
    if (!GetVolumePathNameW(appData, root, MAX_PATH)) hr = HRESULT_FROM_WIN32(GetLastError());
    CoTaskMemFree(appData);
    if (FAILED(hr)) return hr;

    ComPtr<IEmptyVolumeCache2> cleaner;
    hr = CoCreateInstance(kThumbnailCleanup, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&cleaner));
    if (FAILED(hr)) return hr;
    auto progress = Make<Progress>();
    if (!progress) return E_OUTOFMEMORY;

    DWORD flags = 0;
    PWSTR name = nullptr, description = nullptr, button = nullptr;
    hr = cleaner->InitializeEx(key.handle, root, L"Thumbnail Cache", &name, &description, &button, &flags);
    CoTaskMemFree(name);
    CoTaskMemFree(description);
    CoTaskMemFree(button);
    // InitializeEx returns S_FALSE when there are no cached files to delete.
    if (hr == S_FALSE) return S_OK;
    if (hr != S_OK) return hr;
    DWORDLONG used = 0;
    hr = cleaner->GetSpaceUsed(&used, progress.Get());
    if (hr == S_OK) {
        bytes = used;
        hr = cleaner->Purge(~DWORDLONG{0}, progress.Get());
    }
    flags = 0;
    cleaner->Deactivate(&flags);
    return hr;
}

// Ask Explorer to refresh its open views just like F5. It will rebuild other
// thumbnails when those folders are viewed, without a disk-wide file scan.
bool RefreshViews(int& refreshed) {
    ComPtr<IShellWindows> windows;
    HRESULT hr = CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&windows));
    if (FAILED(hr)) return false;
    long count = 0;
    if (FAILED(windows->get_Count(&count))) return false;
    bool ok = true;
    for (long i = 0; i < count; ++i) {
        VARIANT index{};
        index.vt = VT_I4;
        index.lVal = i;
        ComPtr<IDispatch> entry;
        ComPtr<IServiceProvider> services;
        ComPtr<IShellBrowser> browser;
        ComPtr<IShellView> view;
        if (windows->Item(index, &entry) != S_OK || !entry || FAILED(entry.As(&services)) ||
            FAILED(services->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser))) || !browser ||
            FAILED(browser->QueryActiveShellView(&view)) || !view || FAILED(view->Refresh())) {
            ok = false;
            continue;
        }
        ++refreshed;
    }
    return ok;
}

Result Run() {
    Result result;
    result.error = PurgeThumbnails(result.bytesBefore);
    if (result.error != S_OK) {
        result.state = State::Failed;
        return result;
    }
    result.state = RefreshViews(result.viewsRefreshed) ? State::Complete : State::RefreshManually;
    return result;
}

}  // namespace

Result ClearAndRefresh() {
    // Different images may be opened in separate instances of the viewer.
    HANDLE lock = CreateMutexW(nullptr, FALSE, L"Local\\233View.ExplorerThumbnailCleanup");
    if (!lock) return {State::Failed, HRESULT_FROM_WIN32(GetLastError())};
    const DWORD wait = WaitForSingleObject(lock, 0);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
        const auto error = wait == WAIT_TIMEOUT ? ERROR_BUSY : GetLastError();
        CloseHandle(lock);
        return {wait == WAIT_TIMEOUT ? State::Busy : State::Failed, HRESULT_FROM_WIN32(error)};
    }
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const auto result = SUCCEEDED(init) || init == RPC_E_CHANGED_MODE ? Run() : Result{State::Failed, init};
    if (SUCCEEDED(init)) CoUninitialize();
    ReleaseMutex(lock);
    CloseHandle(lock);
    return result;
}
}  // namespace v233::explorer
