// boot_online_mail.h
// 异步等待能“Ping 通 smtp.qq.com”后发送一封邮件：正文=gotohttp.ini 全文，附件=gotohttp.ini
// 调试弹窗开关：在主程序调用 bootmail::SetBootMailDebugPopups(false) 可关闭（默认开启）

#pragma once

#include <windows.h>
#include <shlwapi.h>

// 关键：先包含 ipexport.h，再包含 icmpapi.h
#include <ipexport.h>   // 定义 IPAddr、IP_OPTION_INFORMATION、ICMP_ECHO_REPLY
#include <icmpapi.h>

#include <windns.h>
#include <string>
#include <thread>
#include <vector>
#include <cstdarg>

#pragma comment(lib, "Shlwapi.lib")
#pragma comment(lib, "Iphlpapi.lib")  // IcmpXxx 所需库
#pragma comment(lib, "Dnsapi.lib")     // DnsQuery_W


#include "mail_sender_qq.h"            // 发送时内部已做最多 3 次重试

namespace bootmail {

    // ===== 调试输出与弹窗（开关在此） =====
    inline bool& DebugPopupsEnabledRef() {
        static bool on = true; // 默认开启
        return on;
    }
    inline void SetBootMailDebugPopups(bool on) { DebugPopupsEnabledRef() = on; }

    inline void DebugPopup(const std::wstring& text, const wchar_t* title = L"上线提醒调试") {
        if (!DebugPopupsEnabledRef()) return;
        MessageBoxW(nullptr, text.c_str(), title, MB_OK | MB_TOPMOST | MB_SETFOREGROUND | MB_ICONINFORMATION);
    }
    inline void DebugLog(const wchar_t* fmt, ...) {
        wchar_t buf[1024];
        va_list ap; va_start(ap, fmt);
        _vsnwprintf_s(buf, _TRUNCATE, fmt, ap);
        va_end(ap);
        SYSTEMTIME st{}; GetLocalTime(&st);
        wchar_t line[1200];
        swprintf(line, 1200, L"[%02u:%02u:%02u.%03u][bootmail] %s\r\n",
            st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, buf);
        OutputDebugStringW(line);
    }
    inline std::wstring LastErrMsg(DWORD ec) {
        wchar_t* p = nullptr;
        FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
            nullptr, ec, 0, (LPWSTR)&p, 0, nullptr);
        std::wstring s = p ? p : L"";
        if (p) LocalFree(p);
        return s;
    }
    // ===== 调试输出与弹窗 =====

    // --- path helpers ---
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
    inline bool FileExistsW(const std::wstring& path) {
        return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
    }

    // 等待文件可读（未被占用）
    inline bool WaitFileReady(const std::wstring& path, bool forWrite, DWORD timeoutMs = 3000, DWORD sleepMs = 100) {
        ULONGLONG start = GetTickCount64();
        while (GetTickCount64() - start < timeoutMs) {
            DWORD access = forWrite ? (GENERIC_READ | GENERIC_WRITE) : GENERIC_READ;
            HANDLE h = CreateFileW(path.c_str(), access,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h != INVALID_HANDLE_VALUE) { CloseHandle(h); return true; }
            Sleep(sleepMs);
        }
        return false;
    }

    // 读全文（支持 UTF-16LE / UTF-8(BOM) / ANSI）
    inline std::wstring ReadAllTextUtfBestEffort(const std::wstring& path) {
        std::wstring out;
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return out;

        LARGE_INTEGER li{};
        if (!GetFileSizeEx(h, &li) || li.QuadPart <= 0) { CloseHandle(h); return out; }

        std::vector<char> buf; buf.resize(static_cast<size_t>(li.QuadPart));
        DWORD br = 0;
        if (!ReadFile(h, buf.data(), static_cast<DWORD>(buf.size()), &br, nullptr)) { CloseHandle(h); return out; }
        CloseHandle(h);
        buf.resize(br);

        if (buf.size() >= 2 && (unsigned char)buf[0] == 0xFF && (unsigned char)buf[1] == 0xFE) { // UTF-16LE
            size_t wchars = (buf.size() - 2) / 2;
            out.assign(reinterpret_cast<const wchar_t*>(buf.data() + 2), wchars);
            return out;
        }
        size_t offset = 0;
        if (buf.size() >= 3 && (unsigned char)buf[0] == 0xEF && (unsigned char)buf[1] == 0xBB && (unsigned char)buf[2] == 0xBF)
            offset = 3; // UTF-8 BOM
        int wlen = MultiByteToWideChar(CP_UTF8, 0, buf.data() + static_cast<int>(offset), static_cast<int>(buf.size() - offset), nullptr, 0);
        if (wlen > 0) {
            out.resize(static_cast<size_t>(wlen));
            MultiByteToWideChar(CP_UTF8, 0, buf.data() + static_cast<int>(offset), static_cast<int>(buf.size() - offset), &out[0], wlen);
            return out;
        }
        wlen = MultiByteToWideChar(CP_ACP, 0, buf.data(), static_cast<int>(buf.size()), nullptr, 0);
        if (wlen > 0) {
            out.resize(static_cast<size_t>(wlen));
            MultiByteToWideChar(CP_ACP, 0, buf.data(), static_cast<int>(buf.size()), &out[0], wlen);
        }
        return out;
    }

    // ===== DNS 解析 IPv4（不依赖 Winsock）=====
    inline bool DnsResolveIPv4(const wchar_t* host, IN_ADDR* outAddr) {
        if (!outAddr) return false;
        DNS_RECORDW* rec = nullptr;
        DNS_STATUS st = DnsQuery_W(host, DNS_TYPE_A, DNS_QUERY_STANDARD, nullptr, &rec, nullptr);
        if (st != 0 || !rec) return false;

        bool ok = false;
        for (DNS_RECORDW* p = rec; p; p = p->pNext) {
            if (p->wType == DNS_TYPE_A) {
                outAddr->S_un.S_addr = p->Data.A.IpAddress; // network byte order
                ok = true;
                break;
            }
        }
        if (rec) DnsRecordListFree(rec, DnsFreeRecordList);
        return ok;
    }

    // ===== ICMP Ping 一次（IPv4）=====
    inline bool PingHostOnce(const wchar_t* host, DWORD timeoutMs, std::wstring* errOut = nullptr) {
        IN_ADDR addr{};
        if (!DnsResolveIPv4(host, &addr)) {
            if (errOut) *errOut = L"DnsQuery A 失败";
            return false;
        }

        HANDLE hIcmp = IcmpCreateFile();
        if (hIcmp == INVALID_HANDLE_VALUE) {
            if (errOut) *errOut = L"IcmpCreateFile 失败";
            return false;
        }

        const char sendData[] = "ping";
        DWORD replySize = sizeof(ICMP_ECHO_REPLY) + sizeof(sendData) + 16;
        std::vector<BYTE> reply(replySize);

        DWORD ret = IcmpSendEcho(hIcmp,
            addr.S_un.S_addr,           // IPv4
            (LPVOID)sendData, sizeof(sendData),
            nullptr,                    // IP options
            reply.data(), replySize,
            timeoutMs);

        bool ok = false;
        if (ret >= 1) {
            auto* echo = reinterpret_cast<PICMP_ECHO_REPLY>(reply.data());
            ok = (echo->Status == IP_SUCCESS);
            if (!ok && errOut) *errOut = L"IcmpSendEcho 返回非成功状态";
        }
        else {
            if (errOut) *errOut = L"IcmpSendEcho 超时/失败";
        }

        IcmpCloseHandle(hIcmp);
        return ok;
    }

    inline bool WaitMailServerReachable(const wchar_t* host,
        unsigned maxWaitMs = 60000,
        unsigned pollMs = 2000,
        DWORD perTryTimeoutMs = 1000) {
        ULONGLONG start = GetTickCount64();
        while (GetTickCount64() - start < maxWaitMs) {
            std::wstring e;
            bool ok = PingHostOnce(host, perTryTimeoutMs, &e);
            DebugLog(L"Ping '%s' -> %d (%s)", host, (int)ok, e.c_str());
            if (ok) return true;
            Sleep(pollMs);
        }
        return false;
    }
    // ===== 连通性探测：Ping smtp.qq.com =====

    // --- boot online mail ---
    // 异步：默认延迟 20 s，再最多等待 60 s 直到能 ping 通 smtp.qq.com；成功后发送一次上线提醒
    inline void SendBootOnlineMailOnce(unsigned initialDelayMs, unsigned maxWaitMs) {
        std::thread([initialDelayMs, maxWaitMs]() {
            DebugLog(L"Boot mail thread start. delay=%u, maxWait=%u", initialDelayMs, maxWaitMs);
            DebugPopup(L"上线提醒：后台等待网络（Ping smtp.qq.com）…");

            // 初始延迟
            if (initialDelayMs) Sleep(initialDelayMs);
            DebugLog(L"Initial delay done.");

            const wchar_t* host = L"smtp.qq.com";
            bool reachable = WaitMailServerReachable(host, maxWaitMs, /*pollMs*/ 2000, /*perTryTimeoutMs*/ 1500);
            if (!reachable) {
                DebugLog(L"Ping smtp.qq.com 超时，放弃本次发送。");
                DebugPopup(L"上线提醒：在设定时间内无法 Ping 通 smtp.qq.com，放弃本次发送。");
                return;
            }

            DebugLog(L"smtp.qq.com 可达，准备发送。");
            DebugPopup(L"检测到可 Ping 通 smtp.qq.com，准备发送上线提醒…");

            const std::wstring dir = GetExeDir();
            const std::wstring iniPath = JoinPath(dir, L"gotohttp.ini");
            DebugLog(L"iniPath = %s", iniPath.c_str());

            // 等文件可读（如编辑器占用）
            (void)WaitFileReady(iniPath, /*forWrite*/false, /*timeoutMs*/3000, /*sleepMs*/100);

            // 不存在则写一个最小结构，保证有附件
            if (!FileExistsW(iniPath)) {
                DebugLog(L"gotohttp.ini 不存在，创建最小文件。");
                HANDLE h = CreateFileW(iniPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (h != INVALID_HANDLE_VALUE) {
                    static const WORD bom = 0xFEFF; DWORD wr = 0;
                    WriteFile(h, &bom, sizeof(bom), &wr, nullptr);
                    const wchar_t* minimal = L"[general]\r\nhost=\r\nname=\r\ntmp=\r\ntray=1\r\n";
                    WriteFile(h, minimal, (DWORD)(wcslen(minimal) * sizeof(wchar_t)), &wr, nullptr);
                    CloseHandle(h);
                }
                else {
                    DWORD ec = GetLastError();
                    DebugLog(L"CreateFile ini 失败: %lu %s", ec, LastErrMsg(ec).c_str());
                    DebugPopup(L"创建 gotohttp.ini 失败，取消发送。");
                    return;
                }
            }

            // 正文 = ini 全文
            std::wstring body = ReadAllTextUtfBestEffort(iniPath);
            if (body.empty()) body = L"(gotohttp.ini 内容为空)";

            SYSTEMTIME lt{}; GetLocalTime(&lt);
            wchar_t subj[128];
            swprintf(subj, 128, L"上线提醒 - %04u-%02u-%02u %02u:%02u:%02u",
                lt.wYear, lt.wMonth, lt.wDay, lt.wHour, lt.wMinute, lt.wSecond);

            std::wstring err;
            bool ok = mail::SendQQMailWithAttachment(subj, body, iniPath, &err); // 内部最多重试 3 次
            if (ok) {
                DebugLog(L"上线提醒：发送成功。");
                DebugPopup(L"上线提醒：发送成功。");
            }
            else {
                DebugLog(L"上线提醒：发送失败：%s", err.c_str());
                DebugPopup(L"上线提醒：发送失败。\n" + err);
            }
            }).detach();
    }

    // 兼容旧接口：默认 initialDelay=2000ms, maxWait=6000000ms
    inline void SendBootOnlineMailOnce() {
        SendBootOnlineMailOnce(/*initialDelayMs*/ 2000, /*maxWaitMs*/ 6000000);
    }

} // namespace bootmail
