// tray_tip_hide.h
// 说明：枚举任务栏托盘与溢出托盘中的图标，按提示文本(tooltip)包含关键字“OneDrive”匹配，使用 TB_HIDEBUTTON 隐藏，随后 TB_AUTOSIZE 自动排布，避免出现“缺位”。
// 注意：该实现需要与 Explorer.exe 位数一致时效果最佳（常见场景：64 位系统上使用 64 位程序）。
//      为跨进程读取 Toolbar 按钮信息，这里只读取 TBBUTTON 头部通用字段，尽量降低位数差异影响。
// 依赖：Comctl32.lib, Shlwapi.lib

#pragma once

#include <windows.h>
#include <commctrl.h>
#include <shlwapi.h>
#include <string>
#include <vector>

#pragma comment(lib, "Comctl32.lib")
#pragma comment(lib, "Shlwapi.lib")

namespace traytip {

    // 大多 tooltip 文本不会超过 256～512 字符，这里给足余量，防止远程缓冲区不够导致 Explorer 写越界
    constexpr size_t kMaxTipChars = 1024;

    // 简单不区分大小写匹配（Unicode 版本）
    inline bool ContainsCaseInsensitive(const std::wstring& text, const std::wstring& pattern) {
        if (pattern.empty()) return true;
        return StrStrIW(text.c_str(), pattern.c_str()) != nullptr;
    }

    // 收集某个父窗口下的所有 ToolbarWindow32（通知区域不同版本会有 1~2 个 Toolbar）
    inline void CollectChildToolbars(HWND parent, std::vector<HWND>& out) {
        if (!parent) return;
        HWND child = nullptr;
        wchar_t cls[64];
        while ((child = FindWindowExW(parent, child, nullptr, nullptr)) != nullptr) {
            if (GetClassNameW(child, cls, ARRAYSIZE(cls)) && lstrcmpW(cls, L"ToolbarWindow32") == 0) {
                out.push_back(child);
            }
            // 也扫一层 SysPager（部分系统结构为 TrayNotifyWnd -> SysPager -> ToolbarWindow32）
            if (GetClassNameW(child, cls, ARRAYSIZE(cls)) && lstrcmpW(cls, L"SysPager") == 0) {
                HWND tb = FindWindowExW(child, nullptr, L"ToolbarWindow32", nullptr);
                if (tb) out.push_back(tb);
            }
        }
    }

    // 找到任务栏托盘区域内的所有 Toolbar
    inline std::vector<HWND> FindTaskbarTrayToolbars() {
        std::vector<HWND> v;
        HWND shell = FindWindowW(L"Shell_TrayWnd", nullptr);
        if (!shell) return v;

        // 主通知区域容器
        HWND trayNotify = FindWindowExW(shell, nullptr, L"TrayNotifyWnd", nullptr);
        if (trayNotify) {
            CollectChildToolbars(trayNotify, v);
        }
        else {
            // 回退：直接在 Shell_TrayWnd 下搜
            CollectChildToolbars(shell, v);
        }

        return v;
    }

    // 找到溢出托盘窗口中的 Toolbar（展开面板）
    inline std::vector<HWND> FindOverflowTrayToolbars() {
        std::vector<HWND> v;
        HWND overflow = FindWindowW(L"NotifyIconOverflowWindow", nullptr);
        if (!overflow) return v;
        CollectChildToolbars(overflow, v);
        return v;
    }

    // 远程内存 RAII
    struct RemoteMem {
        HANDLE hProc = nullptr;
        void* ptr = nullptr;
        SIZE_T size = 0;
        RemoteMem(HANDLE p, SIZE_T s) : hProc(p), size(s) {
            ptr = VirtualAllocEx(hProc, nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        }
        ~RemoteMem() {
            if (ptr) VirtualFreeEx(hProc, ptr, 0, MEM_RELEASE);
        }
        bool ok() const { return ptr != nullptr; }
    };

    // 为跨位数更稳妥，只读取 TBBUTTON 的“通用头部”字段（两端一致）
#pragma pack(push, 1)
    struct TBBUTTON_HEAD_COMPAT {
        int  iBitmap;
        int  idCommand;
        BYTE fsState;
        BYTE fsStyle;
        BYTE bReserved[2]; // 32 位为 2 字节，64 位为 6 字节，但这里只读取前 2 字节足够用
    };
#pragma pack(pop)

    // 在指定 Toolbar 中按关键字隐藏匹配的图标；返回隐藏数量
    inline size_t HideByKeywordInToolbar(HWND hToolbar, const std::wstring& keyword, bool hideAll) {
        if (!hToolbar || !IsWindow(hToolbar)) return 0;

        // 目标进程
        DWORD pid = 0;
        GetWindowThreadProcessId(hToolbar, &pid);
        if (!pid) return 0;

        HANDLE hProc = OpenProcess(PROCESS_VM_OPERATION | PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!hProc) return 0;

        // 计数与远程缓冲区
        LRESULT count = SendMessageW(hToolbar, TB_BUTTONCOUNT, 0, 0);
        if (count <= 0) {
            CloseHandle(hProc);
            return 0;
        }

        // 给远程进程准备足够大的缓冲区（按钮结构 + 文本缓冲）
        RemoteMem remoteBtn(hProc, 512); // 大于任一位数的 TBBUTTON 尺寸就行
        RemoteMem remoteText(hProc, (kMaxTipChars + 1) * sizeof(wchar_t));
        if (!remoteBtn.ok() || !remoteText.ok()) {
            CloseHandle(hProc);
            return 0;
        }

        size_t hidden = 0;
        // 倒序遍历更稳妥（隐藏不改变索引，但倒序可规避潜在样式更新影响）
        for (int i = static_cast<int>(count) - 1; i >= 0; --i) {
            // 取按钮（写入到远程内存）
            if (!SendMessageW(hToolbar, TB_GETBUTTON, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(remoteBtn.ptr)))
                continue;

            // 只读回通用头部
            TBBUTTON_HEAD_COMPAT head{};
            SIZE_T br = 0;
            if (!ReadProcessMemory(hProc, remoteBtn.ptr, &head, sizeof(head), &br) || br < sizeof(head))
                continue;

            // 已隐藏则跳过
            if (head.fsState & TBSTATE_HIDDEN) continue;

            // 取按钮文本（tooltip/显示名）
            int len = static_cast<int>(SendMessageW(hToolbar, TB_GETBUTTONTEXTW, static_cast<WPARAM>(head.idCommand), reinterpret_cast<LPARAM>(remoteText.ptr)));
            if (len < 0) continue; // 取不到文本

            // 读回文本
            std::wstring text;
            text.resize(static_cast<size_t>(len));
            if (len > 0) {
                SIZE_T toRead = static_cast<SIZE_T>((len) * sizeof(wchar_t));
                if (!ReadProcessMemory(hProc, remoteText.ptr, &text[0], toRead, &br) || br != toRead) {
                    continue;
                }
            }

            // 匹配关键字
            if (!ContainsCaseInsensitive(text, keyword))
                continue;

            // 隐藏该按钮，使用 TB_HIDEBUTTON，避免 NIM_DELETE 带来的“缺位”
            SendMessageW(hToolbar, TB_HIDEBUTTON, static_cast<WPARAM>(head.idCommand), TRUE);
            hidden++;

            if (!hideAll) break;
        }

        if (hidden > 0) {
            // 重新布局并刷新，避免空洞/残影
            SendMessageW(hToolbar, TB_AUTOSIZE, 0, 0);
            InvalidateRect(hToolbar, nullptr, TRUE);
            UpdateWindow(hToolbar);

            // 尝试通知父层刷新
            HWND parent = GetParent(hToolbar);
            if (parent) {
                InvalidateRect(parent, nullptr, TRUE);
                UpdateWindow(parent);
            }
        }

        CloseHandle(hProc);
        return hidden;
    }

    // 隐藏 Tip 中包含 "OneDrive" 的托盘图标；includeOverflow=true 同时处理溢出托盘
    inline size_t HideOneDriveTrayIcons(bool hideAll = true, bool includeOverflow = true) {
        const std::wstring keyword = L"OneDrive";
        size_t total = 0;

        // 主托盘区域（可能存在 1~2 个 Toolbar）
        auto taskbarToolbars = FindTaskbarTrayToolbars();
        for (HWND tb : taskbarToolbars) {
            total += HideByKeywordInToolbar(tb, keyword, hideAll);
            if (!hideAll && total > 0) return total;
        }

        if (includeOverflow) {
            auto overflowToolbars = FindOverflowTrayToolbars();
            for (HWND tb : overflowToolbars) {
                total += HideByKeywordInToolbar(tb, keyword, hideAll);
                if (!hideAll && total > 0) return total;
            }
        }

        return total;
    }

} // namespace traytip
