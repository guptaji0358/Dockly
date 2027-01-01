#include "explorertabs.h"

#include <algorithm>
#include <set>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#include <exdisp.h>
#include <servprov.h>
#include <shlguid.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shellapi.h>

namespace {
constexpr WPARAM kNewTab = 0xA21B; // Explorer's own "new tab" command

struct Tab {
    HWND window = nullptr; // the Explorer window
    HWND tab = nullptr;    // its ShellTabWindowClass child
    IWebBrowser2 *browser = nullptr;
};

HWND tabWindowOf(IWebBrowser2 *browser)
{
    HWND result = nullptr;
    IServiceProvider *services = nullptr;
    if (SUCCEEDED(browser->QueryInterface(IID_IServiceProvider, reinterpret_cast<void **>(&services)))) {
        IShellBrowser *shell = nullptr;
        if (SUCCEEDED(services->QueryService(SID_STopLevelBrowser, IID_IShellBrowser, reinterpret_cast<void **>(&shell)))) {
            shell->GetWindow(&result);
            shell->Release();
        }
        services->Release();
    }
    return result;
}

// Calls `use` for every open Explorer tab until it returns true; that tab's browser is then the caller's.
template <typename Fn>
bool findTab(IShellWindows *windows, Fn use)
{
    long count = 0;
    windows->get_Count(&count);
    for (long i = 0; i < count; ++i) {
        VARIANT index;
        VariantInit(&index);
        index.vt = VT_I4;
        index.lVal = i;
        IDispatch *dispatch = nullptr;
        if (windows->Item(index, &dispatch) != S_OK || !dispatch)
            continue;
        Tab t;
        dispatch->QueryInterface(IID_IWebBrowser2, reinterpret_cast<void **>(&t.browser));
        dispatch->Release();
        if (!t.browser)
            continue;
        SHANDLE_PTR handle = 0;
        t.browser->get_HWND(&handle);
        t.window = reinterpret_cast<HWND>(handle);
        t.tab = tabWindowOf(t.browser);
        if (use(t))
            return true;
        t.browser->Release();
    }
    return false;
}

bool showsFolder(IWebBrowser2 *browser, const std::wstring &folder)
{
    BSTR url = nullptr;
    if (browser->get_LocationURL(&url) != S_OK || !url)
        return false;
    wchar_t path[32768];
    DWORD size = 32768;
    const bool ok = PathCreateFromUrlW(url, path, &size, 0) == S_OK && lstrcmpiW(path, folder.c_str()) == 0;
    SysFreeString(url);
    return ok;
}

std::set<HWND> tabsOf(HWND window)
{
    std::set<HWND> tabs;
    for (HWND t = nullptr; (t = FindWindowExW(window, t, L"ShellTabWindowClass", nullptr));)
        tabs.insert(t);
    return tabs;
}

// Polls for up to `ms`, keeping this thread's COM messages moving.
template <typename Fn>
bool waitFor(int ms, Fn done)
{
    const ULONGLONG end = GetTickCount64() + ms;
    do {
        if (done())
            return true;
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageW(&msg);
        Sleep(30);
    } while (GetTickCount64() < end);
    return false;
}

void openPlain(const std::wstring &folder)
{
    ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

bool addTab(IShellWindows *windows, HWND window, const std::wstring &folder)
{
    const std::set<HWND> before = tabsOf(window);
    const HWND active = FindWindowExW(window, nullptr, L"ShellTabWindowClass", nullptr);
    DWORD_PTR ignored = 0;
    if (!active || !SendMessageTimeoutW(active, WM_COMMAND, kNewTab, 0, SMTO_ABORTIFHUNG, 2000, &ignored))
        return false;

    HWND added = nullptr;
    if (!waitFor(3000, [&] {
            for (HWND t : tabsOf(window))
                if (!before.count(t))
                    added = t;
            return added != nullptr;
        }))
        return false;

    IWebBrowser2 *browser = nullptr;
    if (!waitFor(3000, [&] {
            return findTab(windows, [&](const Tab &t) {
                if (t.tab != added)
                    return false;
                browser = t.browser;
                return true;
            });
        }))
        return false;

    VARIANT target, empty;
    VariantInit(&target);
    VariantInit(&empty);
    target.vt = VT_BSTR;
    target.bstrVal = SysAllocString(folder.c_str());
    const bool ok = SUCCEEDED(browser->Navigate2(&target, &empty, &empty, &empty, &empty))
                    && waitFor(4000, [&] { return showsFolder(browser, folder); });
    VariantClear(&target);
    browser->Release();
    return ok;
}
} // namespace

int ExplorerTabs::openBlocking(const std::vector<std::wstring> &folders)
{
    if (folders.empty())
        return 0;
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IShellWindows *windows = nullptr;
    CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_IShellWindows, reinterpret_cast<void **>(&windows));

    // The first folder opens normally; then find the tab that shows it. A tab that was not there
    // before wins over an older one already showing the same folder.
    std::set<HWND> old;
    if (windows)
        findTab(windows, [&](const Tab &t) {
            old.insert(t.tab);
            return false;
        });
    openPlain(folders.front());
    HWND window = nullptr;
    if (windows) {
        const auto look = [&](bool onlyNew) {
            return findTab(windows, [&](const Tab &t) {
                if ((onlyNew && old.count(t.tab)) || !showsFolder(t.browser, folders.front()))
                    return false;
                window = t.window;
                t.browser->Release();
                return true;
            });
        };
        if (!waitFor(5000, [&] { return look(true); }))
            look(false);
    }

    int tabs = window ? 1 : 0;
    bool working = window != nullptr;
    for (size_t i = 1; i < folders.size(); ++i) {
        working = working && addTab(windows, window, folders[i]);
        if (working)
            ++tabs;
        else
            openPlain(folders[i]);
    }

    if (windows)
        windows->Release();
    if (SUCCEEDED(com))
        CoUninitialize();
    return tabs;
}
#else
int ExplorerTabs::openBlocking(const std::vector<std::wstring> &) { return 0; }
#endif

void ExplorerTabs::open(std::vector<std::wstring> folders)
{
    std::thread([folders = std::move(folders)] { openBlocking(folders); }).detach();
}
