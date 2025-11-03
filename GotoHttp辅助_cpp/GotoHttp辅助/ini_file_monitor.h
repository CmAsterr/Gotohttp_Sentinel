// ini_file_monitor.h
// 说明：监控程序目录下的 gotohttp.ini（使用 ReadDirectoryChangesW）。
// - 记录 [general] 下 host/name/tmp 三个键的字符串值（线程内部保存）。
// - 变化处理：
//   * 新增/修改：更新记录；等待文件空闲后，保证 tray=1（若为 0 则改为 1；若无该键则写入）。
//   * 删除：用已记录的键值重建一个新的 gotohttp.ini（并包含 tray=1）。
// - 发送策略：从第一次改变开始计时10秒；不管这10秒内有多少次改变，10秒结束时发送一封邮件。发送后再等下一次“第一次改变”。
// - 注意避免“自写入”导致的重复触发：自写后短暂抑制统计（1.5秒，放在 noteChange 之后）。
// - 调试：默认开启弹窗提示＋调试输出；可用 SetIniWatcherDebugPopups(false) 关闭弹窗。

#pragma once

#include <windows.h>
#include <shlwapi.h>
#include <string>
#include <atomic>
#include <thread>
#include <chrono>
#include <vector>
#include <deque>
#include <fstream>
#include <cstdarg>
#include <cstdio>

#pragma comment(lib, "Shlwapi.lib")

#include "mail_sender_qq.h"

namespace mail {

    // 开关位置：在此函数控制是否开启“可见弹窗调试”
    inline bool& DebugPopupsEnabledRef() {
        static bool enabled = true; // 默认开启
        return enabled;
    }
    inline void SetIniWatcherDebugPopups(bool on) { DebugPopupsEnabledRef() = on; }

    // 简易调试输出（OutputDebugStringW + stderr）
    inline void DebugLog(const wchar_t* fmt, ...) {
        wchar_t body[1024];
        va_list ap;
        va_start(ap, fmt);
        _vsnwprintf_s(body, _TRUNCATE, fmt, ap);
        va_end(ap);

        SYSTEMTIME st{};
        GetLocalTime(&st);
        DWORD tid = GetCurrentThreadId();

        wchar_t line[1200];
        swprintf(line, ARRAYSIZE(line), L"[%02u:%02u:%02u.%03u][ini-watch][tid=%lu] %s\r\n",
            st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, (unsigned long)tid, body);

        OutputDebugStringW(line);
        fputws(line, stderr);
        fflush(stderr);
    }

    inline void DebugPopup(const std::wstring& msg) {
        if (!DebugPopupsEnabledRef()) return;
        MessageBoxW(nullptr, msg.c_str(), L"INI 监控调试", MB_OK | MB_TOPMOST | MB_SETFOREGROUND | MB_ICONINFORMATION);
    }

    struct IniState {
        std::wstring host;
        std::wstring name;
        std::wstring tmp;
    };

    inline std::wstring GetExeDir() {
        wchar_t buf[MAX_PATH] = { 0 };
        GetModuleFileNameW(nullptr, buf, MAX_PATH);
        PathRemoveFileSpecW(buf);
        return buf;
    }

    inline std::wstring JoinPath(const std::wstring& dir, const std::wstring& name) {
        wchar_t buf[MAX_PATH] = { 0 };
        lstrcpynW(buf, dir.c_str(), MAX_PATH);
        PathAppendW(buf, name.c_str());
        return std::wstring(buf);
    }

    inline bool IEquals(const std::wstring& a, const std::wstring& b) {
        return CompareStringW(LOCALE_INVARIANT, NORM_IGNORECASE, a.c_str(), -1, b.c_str(), -1) == CSTR_EQUAL;
    }

    // 等待文件可读/可写（不被占用）
    inline bool WaitFileReady(const std::wstring& path, bool forWrite, DWORD timeoutMs = 5000, DWORD sleepMs = 100) {
        auto start = GetTickCount64();
        while (GetTickCount64() - start < timeoutMs) {
            DWORD access = forWrite ? (GENERIC_READ | GENERIC_WRITE) : GENERIC_READ;
            HANDLE h = CreateFileW(path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h != INVALID_HANDLE_VALUE) {
                CloseHandle(h);
                return true;
            }
            Sleep(sleepMs);
        }
        return false;
    }

    inline std::wstring ReadIniString(const std::wstring& path, const wchar_t* key) {
        wchar_t buf[1024] = { 0 };
        GetPrivateProfileStringW(L"general", key, L"", buf, 1024, path.c_str());
        return std::wstring(buf);
    }

    inline void LoadIniState(const std::wstring& iniPath, IniState& st) {
        st.host = ReadIniString(iniPath, L"host");
        st.name = ReadIniString(iniPath, L"name");
        st.tmp = ReadIniString(iniPath, L"tmp");
        DebugLog(L"LoadIniState: host='%s', name='%s', tmp='%s'", st.host.c_str(), st.name.c_str(), st.tmp.c_str());
    }

    inline void EnsureTrayEqualsOne(const std::wstring& iniPath) {
        DebugLog(L"EnsureTrayEqualsOne: begin");
        if (!WaitFileReady(iniPath, true)) {
            DebugLog(L"EnsureTrayEqualsOne: file not ready for read/write within timeout");
            DebugPopup(L"EnsureTrayEqualsOne: 文件被占用，稍后再试");
            return;
        }

        wchar_t buf[32] = { 0 };
        GetPrivateProfileStringW(L"general", L"tray", L"", buf, 32, iniPath.c_str());
        std::wstring tray = buf;
        DebugLog(L"EnsureTrayEqualsOne: current tray='%s'", tray.c_str());

        if (tray.empty() || IEquals(tray, L"0")) {
            BOOL ok = WritePrivateProfileStringW(L"general", L"tray", L"1", iniPath.c_str());
            DebugLog(L"EnsureTrayEqualsOne: write tray=1, result=%d", (int)ok);
            DebugPopup(L"已写入 tray=1");
        }
        else {
            DebugLog(L"EnsureTrayEqualsOne: tray already non-zero, skip");
        }
    }

    inline bool RecreateIniFromState(const std::wstring& iniPath, const IniState& st) {
        DebugLog(L"RecreateIniFromState: path='%s'", iniPath.c_str());
        std::wstring content = L"[general]\r\n";
        content += L"host=" + st.host + L"\r\n";
        content += L"name=" + st.name + L"\r\n";
        content += L"tmp=" + st.tmp + L"\r\n";
        content += L"tray=1\r\n";

        HANDLE h = CreateFileW(iniPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            DebugLog(L"RecreateIniFromState: CreateFileW failed, gle=%lu", GetLastError());
            DebugPopup(L"重建 ini 失败（无法创建文件）");
            return false;
        }
        WORD bom = 0xFEFF;
        DWORD wr = 0;
        BOOL ok = TRUE;
        ok &= WriteFile(h, &bom, sizeof(bom), &wr, nullptr);
        ok &= WriteFile(h, content.c_str(), static_cast<DWORD>(content.size() * sizeof(wchar_t)), &wr, nullptr);
        CloseHandle(h);
        DebugLog(L"RecreateIniFromState: write done, ok=%d", (int)ok);
        if (ok) DebugPopup(L"已重建 gotohttp.ini（带 tray=1）");
        return !!ok;
    }

    inline std::wstring BuildMailBody(const IniState& st) {
        SYSTEMTIME lt{};
        GetLocalTime(&lt);
        wchar_t tbuf[64];
        swprintf(tbuf, 64, L"%04u-%02u-%02u %02u:%02u:%02u",
            lt.wYear, lt.wMonth, lt.wDay, lt.wHour, lt.wMinute, lt.wSecond);
        std::wstring body;
        body += L"gotohttp.ini 关键字值如下：\r\n";
        body += L"host=" + st.host + L"\r\n";
        body += L"name=" + st.name + L"\r\n";
        body += L"tmp=" + st.tmp + L"\r\n";
        body += L"time=" + std::wstring(tbuf) + L"\r\n";
        return body;
    }

    enum class ChangeKind { AddedOrModified, Removed };

    // 发送邮件位置：此处有发送前/发送后的弹窗调试（受 SetIniWatcherDebugPopups 控制）
    inline void SendReportMail(const std::wstring& iniPath, const IniState& st) {
    //    DebugPopup(L"123456"); // 你用于验证的弹窗
        std::wstring subj = L"gotohttp.ini 变更提醒";
        std::wstring body = BuildMailBody(st);
        DebugLog(L"SendReportMail: subject='%s', attach='%s'", subj.c_str(), iniPath.c_str());

        if (DebugPopupsEnabledRef()) {
            std::wstring tip = L"准备发送邮件...\n"
                L"Subject: " + subj + L"\n"
                L"Attachment: " + iniPath + L"\n\n"
                L"Body:\n" + body;
            DebugPopup(tip);
        }

        std::wstring err;
        bool ok = SendQQMailWithAttachment(subj, body, iniPath, &err);

        DebugLog(L"SendReportMail: result=%d, err='%s'", (int)ok, err.c_str());

        if (DebugPopupsEnabledRef()) {
            if (ok) {
                DebugPopup(L"邮件发送成功");
            }
            else {
                DebugPopup(L"邮件发送失败：\n" + err);
            }
        }
    }

    inline const wchar_t* ActionToStr(DWORD action) {
        switch (action) {
        case FILE_ACTION_ADDED:             return L"ADDED";
        case FILE_ACTION_REMOVED:           return L"REMOVED";
        case FILE_ACTION_MODIFIED:          return L"MODIFIED";
        case FILE_ACTION_RENAMED_OLD_NAME:  return L"RENAMED_OLD_NAME";
        case FILE_ACTION_RENAMED_NEW_NAME:  return L"RENAMED_NEW_NAME";
        default:                            return L"UNKNOWN";
        }
    }

    inline std::thread StartGotoHttpIniWatcherThread(std::atomic<bool>& running, unsigned debounceMsIgnored = 0) {
        return std::thread([&running]() {
            const std::wstring dir = GetExeDir();
            const std::wstring iniName = L"gotohttp.ini";
            const std::wstring iniPath = JoinPath(dir, iniName);

            DebugLog(L"Watcher starting. dir='%s', iniPath='%s'", dir.c_str(), iniPath.c_str());
            DebugPopup(L"INI 监控线程已启动");

            IniState state{};
            if (PathFileExistsW(iniPath.c_str())) {
                DebugLog(L"Initial ini exists, loading...");
                LoadIniState(iniPath, state);
                EnsureTrayEqualsOne(iniPath);
            }
            else {
                DebugLog(L"Initial ini does NOT exist, creating from state...");
                RecreateIniFromState(iniPath, state);
            }

            // 使用 OVERLAPPED 以便可超时轮询，按时在10秒到期时发送
            HANDLE hDir = CreateFileW(
                dir.c_str(),
                FILE_LIST_DIRECTORY,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                nullptr,
                OPEN_EXISTING,
                FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED,
                nullptr
            );
            if (hDir == INVALID_HANDLE_VALUE) {
                DWORD gle = GetLastError();
                DebugLog(L"CreateFileW(dir) failed, gle=%lu. Watcher exits.", gle);
                wchar_t msg[256];
                swprintf(msg, 256, L"打开目录失败，GLE=%lu\n\n目录：%s", gle, dir.c_str());
                DebugPopup(msg);
                return;
            }

            // 自写入抑制计时
            ULONGLONG suppressUntil = 0;

            // “首变更10秒后发送一次”的窗口控制
            const ULONGLONG kWindowMs = 10000; // 固定10秒
            bool windowActive = false;
            ULONGLONG windowStart = 0;

            // OVERLAPPED 读取所需
            HANDLE hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            OVERLAPPED ov{};
            ov.hEvent = hEvent;
            BYTE buffer[8192];
            DWORD bytesReturned = 0;
            BOOL ioPending = FALSE;

            auto issueRead = [&]() -> bool {
                ResetEvent(hEvent);
                bytesReturned = 0;
                BOOL r = ReadDirectoryChangesW(
                    hDir,
                    buffer,
                    sizeof(buffer),
                    FALSE, // 不递归
                    FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_CREATION | FILE_NOTIFY_CHANGE_SIZE,
                    nullptr,   // 异步，不用直写 bytesReturned
                    &ov,
                    nullptr
                );
                if (!r) {
                    DWORD gle = GetLastError();
                    if (gle != ERROR_IO_PENDING) {
                        DebugLog(L"ReadDirectoryChangesW(overlapped) failed immediately, gle=%lu", gle);
                        DebugPopup(L"ReadDirectoryChangesW 调用失败（见日志）");
                        return false;
                    }
                }
                ioPending = TRUE;
                return true;
                };

            auto completeReadIfSignaled = [&]() -> bool {
                if (!ioPending) return false;
                if (WaitForSingleObject(hEvent, 0) == WAIT_OBJECT_0) {
                    if (!GetOverlappedResult(hDir, &ov, &bytesReturned, FALSE)) {
                        DWORD gle = GetLastError();
                        DebugLog(L"GetOverlappedResult failed, gle=%lu", gle);
                        bytesReturned = 0;
                    }
                    ioPending = FALSE;
                    ResetEvent(hEvent);
                    return true;
                }
                return false;
                };

            // 先挂一次监听
            if (!issueRead()) {
                CloseHandle(hEvent);
                CloseHandle(hDir);
                return;
            }

            DebugLog(L"Entering watch loop (overlapped)...");
            while (running.load(std::memory_order_relaxed)) {
                // 200ms tick：既处理到来的变更，也检查窗口是否到期
                DWORD wait = WaitForSingleObject(hEvent, 200);
                if (wait == WAIT_OBJECT_0) {
                    // 有事件到达，取数据并重新挂起
                    if (completeReadIfSignaled() && bytesReturned > 0) {
                        DebugLog(L"ReadDirectoryChangesW: bytesReturned=%lu", bytesReturned);

                        BYTE* ptr = buffer;
                        for (;;) {
                            auto* fni = reinterpret_cast<FILE_NOTIFY_INFORMATION*>(ptr);
                            std::wstring changedName(fni->FileName, fni->FileNameLength / sizeof(WCHAR));
                            bool isIni = IEquals(changedName, iniName);

                            DebugLog(L"Event: file='%s', action=%u, isIni=%d",
                                changedName.c_str(), fni->Action, (int)isIni);

                            if (isIni) {
                                switch (fni->Action) {
                                case FILE_ACTION_ADDED:
                                case FILE_ACTION_MODIFIED:
                                case FILE_ACTION_RENAMED_NEW_NAME:
                                    // 先读取最新值
                                    if (WaitFileReady(iniPath, false)) {
                                        LoadIniState(iniPath, state);
                                    }
                                    else {
                                        DebugLog(L"file NOT ready for read within timeout");
                                    }
                                    if (PathFileExistsW(iniPath.c_str())) {
                                        EnsureTrayEqualsOne(iniPath);
                                    }
                                    DebugPopup(L"检测到：ADDED/MODIFIED/RENAMED_NEW_NAME");

                                    // 关键：先触发 noteChange 开启 10 秒窗口，再设置自写抑制
                                    {
                                        ULONGLONG now = GetTickCount64();
                                        // noteChange 内联：启动窗口（若未启动）
                                        if (now >= suppressUntil) {
                                            if (!windowActive) {
                                                windowActive = true;
                                                windowStart = now;
                                                DebugLog(L"noteChange: start 10s window at %llu", windowStart);
                                                if (DebugPopupsEnabledRef()) DebugPopup(L"已开始10秒计时窗口");
                                            }
                                            else {
                                                DebugLog(L"noteChange: already in window, ignore (no extend)");
                                            }
                                        }
                                        else {
                                            DebugLog(L"noteChange: suppressed until %llu, now=%llu", suppressUntil, now);
                                        }

                                        suppressUntil = now + 1500; // 自写入抑制放到最后
                                        DebugLog(L"self-write suppressUntil=%llu (+1500ms)", suppressUntil);
                                    }
                                    break;

                                case FILE_ACTION_REMOVED:
                                case FILE_ACTION_RENAMED_OLD_NAME:
                                {
                                    bool ok2 = RecreateIniFromState(iniPath, state);
                                    DebugLog(L"recreate ok=%d", (int)ok2);
                                    DebugPopup(L"检测到：REMOVED/RENAMED_OLD_NAME");

                                    // 关键：先触发 noteChange 开启 10 秒窗口，再设置自写抑制
                                    ULONGLONG now = GetTickCount64();
                                    if (now >= suppressUntil) {
                                        if (!windowActive) {
                                            windowActive = true;
                                            windowStart = now;
                                            DebugLog(L"noteChange: start 10s window at %llu", windowStart);
                                            if (DebugPopupsEnabledRef()) DebugPopup(L"已开始10秒计时窗口");
                                        }
                                        else {
                                            DebugLog(L"noteChange: already in window, ignore (no extend)");
                                        }
                                    }
                                    else {
                                        DebugLog(L"noteChange: suppressed until %llu, now=%llu", suppressUntil, now);
                                    }

                                    suppressUntil = now + 1500;
                                    DebugLog(L"set suppressUntil=%llu (+1500ms)", suppressUntil);
                                }
                                break;

                                default:
                                    DebugLog(L"Event: action not handled explicitly");
                                    DebugPopup(L"检测到：其他动作（未处理）");
                                    break;
                                }
                            }

                            if (fni->NextEntryOffset == 0) break;
                            ptr += fni->NextEntryOffset;
                        }
                    }

                    // 重新挂监听
                    if (!issueRead()) break;
                }
                else if (wait == WAIT_TIMEOUT) {
                    // 定时检查窗口到期
                    if (windowActive) {
                        ULONGLONG now = GetTickCount64();
                        if (now - windowStart >= kWindowMs) {
                            DebugLog(L"10s window elapsed, send mail now");
                            DebugPopup(L"10秒窗口结束，准备发送邮件");
                            SendReportMail(iniPath, state);
                            windowActive = false; // 关闭窗口，等待下一次“第一次改变”
                            DebugPopup(L"已发送，窗口重置，等待下一次改变");
                        }
                    }
                    // 也检查下IO完成（避免小概率错过信号）
                    completeReadIfSignaled();
                }
                else {
                    // WAIT_FAILED 或被系统中断，继续尝试
                    completeReadIfSignaled();
                }
            }

            DebugLog(L"Watcher exiting loop.");
            // 收尾：取消未完成IO
            if (ioPending) {
                CancelIoEx(hDir, &ov);
                WaitForSingleObject(hEvent, 200);
            }
            CloseHandle(hEvent);
            CloseHandle(hDir);
            DebugPopup(L"INI 监控线程结束");
            });
    }

} // namespace mail
