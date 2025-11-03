#ifndef TASKBAR_WINDOW_CONTROL_H
#define TASKBAR_WINDOW_CONTROL_H

#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <shlwapi.h>
#include <string>
#include <vector>
#include <unordered_set>
#include <atomic>
#include <chrono>
#include <thread>

#pragma comment(lib, "Shlwapi.lib")
#pragma comment(lib, "Psapi.lib")

namespace twc {

    // Visible window title max length (for displayTitle)
    constexpr size_t kMaxTitleLength = 50;

    struct WindowData {
        HWND hwnd;
        std::wstring title;        // full title
        std::wstring displayTitle; // truncated for display
        DWORD threadId;
    };

    inline std::wstring TruncateTitle(const std::wstring& s, size_t maxLen = kMaxTitleLength) {
        if (s.size() <= maxLen) return s;
        if (maxLen <= 3) return L"...";
        return s.substr(0, maxLen - 3) + L"...";
    }

    struct EnumContext {
        std::vector<WindowData>* out;
        size_t maxLen;
    };

    // Collect visible top-level windows (kept for completeness; not used by PID-based close)
    inline BOOL CALLBACK EnumWindowsCollectCallback(HWND hwnd, LPARAM lParam) {
        if (!IsWindowVisible(hwnd)) return TRUE;

        wchar_t buf[1024] = { 0 };
        GetWindowTextW(hwnd, buf, 1024);
        std::wstring title = buf;
        if (title.empty()) return TRUE;

        DWORD exStyle = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE));
        if ((exStyle & WS_EX_APPWINDOW) || !(exStyle & WS_EX_TOOLWINDOW)) {
            DWORD tid = GetWindowThreadProcessId(hwnd, nullptr);
            auto* ctx = reinterpret_cast<EnumContext*>(lParam);
            ctx->out->push_back(WindowData{ hwnd, title, TruncateTitle(title, ctx->maxLen), tid });
        }
        return TRUE;
    }

    inline std::vector<WindowData> GetVisibleWindows(size_t maxTitleLen = kMaxTitleLength) {
        std::vector<WindowData> v;
        EnumContext ctx{ &v, maxTitleLen };
        EnumWindows(EnumWindowsCollectCallback, reinterpret_cast<LPARAM>(&ctx));
        return v;
    }

    // Best-effort graceful close (avoid sending Alt+F4 to foreground)
    inline bool CloseWindowGracefully(HWND hwnd) {
        if (!IsWindow(hwnd)) return false;
        SendMessageW(hwnd, WM_CLOSE, 0, 0);
        SendMessageW(hwnd, WM_SYSCOMMAND, SC_CLOSE, 0);
        return true;
    }

    inline bool ContainsCaseInsensitive(const std::wstring& text, const std::wstring& pattern) {
        if (pattern.empty()) return true;
        return StrStrIW(text.c_str(), pattern.c_str()) != nullptr;
    }

    // Try to get full process image path if accessible
    inline std::wstring GetProcessImagePath(DWORD pid) {
        std::wstring path;
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, pid);
        if (!h) return path;

        wchar_t pathBuf[MAX_PATH] = { 0 };
        DWORD size = MAX_PATH;
        if (QueryFullProcessImageNameW(h, 0, pathBuf, &size)) {
            path.assign(pathBuf);
        }
        CloseHandle(h);
        return path;
    }

    // Collect PIDs of processes whose image name or full path contains the needle (case-insensitive).
    inline std::vector<DWORD> FindProcessPidsByKeyword(const std::wstring& needle) {
        std::vector<DWORD> pids;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE) return pids;

        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(snap, &pe)) {
            do {
                const std::wstring exeName = pe.szExeFile;
                bool match = ContainsCaseInsensitive(exeName, needle);
                if (!match) {
                    const std::wstring path = GetProcessImagePath(pe.th32ProcessID);
                    if (!path.empty()) {
                        match = ContainsCaseInsensitive(path, needle);
                    }
                }
                if (match) {
                    pids.push_back(pe.th32ProcessID);
                }
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
        return pids;
    }

    struct CloseAllCtx {
        const std::unordered_set<DWORD>* pidset;
        size_t closedCount;
    };

    inline BOOL CALLBACK EnumWindowsCloseByPidCallback(HWND hwnd, LPARAM lParam) {
        // Only act on visible, top-level (no owner) windows
        if (!IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER) != nullptr)
            return TRUE;

        DWORD winPid = 0;
        GetWindowThreadProcessId(hwnd, &winPid);
        if (winPid == 0) return TRUE;

        auto* ctx = reinterpret_cast<CloseAllCtx*>(lParam);
        if (ctx->pidset->count(winPid)) {
            if (CloseWindowGracefully(hwnd)) {
                ctx->closedCount++;
            }
        }
        return TRUE;
    }

    struct FindOneCtx {
        const std::unordered_set<DWORD>* pidset;
        HWND found;
    };

    inline BOOL CALLBACK EnumWindowsFindOneForPidsCallback(HWND hwnd, LPARAM lParam) {
        if (!IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER) != nullptr)
            return TRUE;

        DWORD winPid = 0;
        GetWindowThreadProcessId(hwnd, &winPid);
        if (winPid == 0) return TRUE;

        auto* ctx = reinterpret_cast<FindOneCtx*>(lParam);
        if (ctx->pidset->count(winPid)) {
            ctx->found = hwnd;
            return FALSE; // stop enumeration
        }
        return TRUE;
    }

    // 关闭所有(或一个)进程名/路径包含 "OneDrive" 的进程所属的顶层窗口
    inline size_t CloseOneDriveTaskbarWindows(bool closeAll = true) {
        const std::wstring needle = L"OneDrive";

        // 1) 找到匹配的进程 PID
        auto pidsVec = FindProcessPidsByKeyword(needle);
        if (pidsVec.empty()) return 0;

        std::unordered_set<DWORD> pidset(pidsVec.begin(), pidsVec.end());

        if (closeAll) {
            // 2a) 关闭所有匹配 PID 的窗口
            CloseAllCtx ctx{ &pidset, 0 };
            EnumWindows(EnumWindowsCloseByPidCallback, reinterpret_cast<LPARAM>(&ctx));
            return ctx.closedCount;
        }
        else {
            // 2b) 只关闭一个匹配的窗口
            FindOneCtx fctx{ &pidset, nullptr };
            EnumWindows(EnumWindowsFindOneForPidsCallback, reinterpret_cast<LPARAM>(&fctx));
            if (fctx.found) {
                CloseWindowGracefully(fctx.found);
                return 1;
            }
            return 0;
        }
    }

} // namespace twc

#endif // TASKBAR_WINDOW_CONTROL_H
