// Refresh previously cached 233View thumbnails for local files, non-recursively.
// No writes to images, no global cache removal or process termination.
#include <windows.h>
#include <shlobj.h>
#include <thumbcache.h>
#include <wrl/client.h>
#include <filesystem>
#include <cstdio>
#include <string>
#include <set>

using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

static bool Eligible(const fs::path& file) {
    DWORD flags = GetFileAttributesW(file.c_str());
    if (flags == INVALID_FILE_ATTRIBUTES ||
        flags & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE |
                 FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN)) return false;
    const auto ext = file.extension().wstring();
    if (ext.empty() || ext.size() > 12) return false;
    const auto key = L"Software\\Classes\\" + ext + L"\\ShellEx\\{e357fccd-a995-4576-b01f-234630154e96}";
    wchar_t clsid[64]{};
    DWORD cb = sizeof clsid;
    return RegGetValueW(HKEY_CURRENT_USER, key.c_str(), nullptr, RRF_RT_REG_SZ,
                        nullptr, clsid, &cb) == ERROR_SUCCESS &&
           !_wcsicmp(clsid,L"{7F3B2C91-6E4D-4A85-9C1E-2B8D5F70A3C4}");
}

struct Refresh {
    ComPtr<IThumbnailCache> cache;
    int checked = 0, updated = 0, failed = 0;
    void file(const fs::path& path) {
        if (!Eligible(path)) return;
        ++checked;
        ComPtr<IShellItem> item;
        if (FAILED(SHCreateItemFromParsingName(path.c_str(),nullptr,IID_PPV_ARGS(&item)))) {
            ++failed;
            return;
        }
        std::set<UINT> sizes;
        for (UINT size : {32u,48u,96u,256u,768u,1024u}) {
            ComPtr<ISharedBitmap> bitmap;
            WTS_CACHEFLAGS state{};
            if (SUCCEEDED(cache->GetThumbnail(item.Get(),size,WTS_INCACHEONLY,
                                              &bitmap,&state,nullptr)) && bitmap) {
                SIZE actual{};
                if (SUCCEEDED(bitmap->GetSize(&actual)) && actual.cx > 0 && actual.cy > 0) {
                    const UINT edge = static_cast<UINT>(std::max(actual.cx,actual.cy));
                    if (edge <= 1024) sizes.insert(edge);
                }
            }
        }
        bool changed = false;
        for (UINT size : sizes) {
            ComPtr<ISharedBitmap> bitmap;
            if (SUCCEEDED(cache->GetThumbnail(item.Get(),size,WTS_FORCEEXTRACTION,
                                              &bitmap,nullptr,nullptr)) && bitmap) changed = true;
            else ++failed;
        }
        if (changed) {
            ++updated;
            SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW | SHCNF_FLUSHNOWAIT, path.c_str(), nullptr);
        }
    }
    void run(const fs::path& path) {
        if (path.empty() || !path.is_absolute() || path.root_name().wstring().size() != 2 ||
            GetDriveTypeW(path.root_path().c_str()) != DRIVE_FIXED || path == path.root_path()) return;
        DWORD flags = GetFileAttributesW(path.c_str());
        if (flags == INVALID_FILE_ATTRIBUTES || flags & (FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_OFFLINE)) return;
        if (flags & FILE_ATTRIBUTE_DIRECTORY) {
            std::error_code ec;
            fs::directory_iterator it(path, fs::directory_options::skip_permission_denied, ec);
            for (; !ec && it != fs::directory_iterator(); it.increment(ec)) file(it->path());
        } else file(path);
    }
};

int wmain(int argc, wchar_t** argv) {
    if (argc < 2 || FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    int result = 0;
    {
        Refresh work;
        if (FAILED(CoCreateInstance(CLSID_LocalThumbnailCache, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&work.cache)))) result = 2;
        else {
            for (int i=1; i<argc; ++i) work.run(fs::path(argv[i]));
            std::printf("Checked %d files, refreshed %d cached files, %d failed size requests.\n",
                        work.checked,work.updated,work.failed);
            if (work.failed) result = 3;
        }
    }
    CoUninitialize();
    return result;
}
