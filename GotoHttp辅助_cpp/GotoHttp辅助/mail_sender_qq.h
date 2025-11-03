// mail_sender_qq.h
// Purpose: Send QQ mail via PowerShell Send-MailMessage, with retry (max 3).

#pragma once

#include <windows.h>
#include <string>
#include <vector>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <cwctype>

namespace mail {

    // 配置
    static constexpr const wchar_t* kSmtpServer = L"smtp.qq.com";
    static constexpr int            kSmtpPort = 587;                    // 如需 465 改此值
    static constexpr const wchar_t* kMailFrom = L"3169312972@qq.com";
    static constexpr const wchar_t* kMailTo = L"3169312972@qq.com";
    static constexpr const wchar_t* kAuthCode = L"jgabhopraphqdhbi";

    inline std::wstring PSEscapeSingleQuotes(const std::wstring& s) {
        std::wstring out; out.reserve(s.size());
        for (wchar_t c : s) { out.push_back(c); if (c == L'\'') out.push_back(L'\''); }
        return out;
    }

    inline std::wstring BuildPsToArray(const std::wstring& toList) {
        std::wstring out; size_t start = 0;
        while (start <= toList.size()) {
            size_t pos = toList.find(L';', start);
            std::wstring item = (pos == std::wstring::npos) ? toList.substr(start) : toList.substr(start, pos - start);
            size_t l = 0, r = item.size();
            while (l < r && iswspace(item[l])) ++l;
            while (r > l && iswspace(item[r - 1])) --r;
            item = item.substr(l, r - l);
            if (!item.empty()) {
                if (!out.empty()) out.append(L",");
                out.append(L"'").append(PSEscapeSingleQuotes(item)).append(L"'");
            }
            if (pos == std::wstring::npos) break;
            start = pos + 1;
        }
        if (out.empty()) out = L"'" + std::wstring(kMailFrom) + L"'";
        return out;
    }

    inline bool WriteUtf8BomFile(const std::wstring& path, const std::string& content) {
        std::ofstream f(path, std::ios::binary);
        if (!f) return false;
        static const unsigned char bom[3] = { 0xEF, 0xBB, 0xBF };
        f.write(reinterpret_cast<const char*>(bom), 3);
        f.write(content.data(), static_cast<std::streamsize>(content.size()));
        return f.good();
    }

    inline std::wstring GetTempFilePath(const std::wstring& prefix, const std::wstring& ext) {
        wchar_t tmpDir[MAX_PATH] = { 0 };
        GetTempPathW(MAX_PATH, tmpDir);
        wchar_t tmpFile[MAX_PATH] = { 0 };
        GetTempFileNameW(tmpDir, prefix.c_str(), 0, tmpFile);
        std::wstring p(tmpFile);
        size_t dot = p.find_last_of(L'.');
        if (dot != std::wstring::npos) p = p.substr(0, dot);
        p += L"." + ext;
        return p;
    }

    inline bool RunPowerShellFile(const std::wstring& ps1Path, DWORD timeoutMs, DWORD* exitCode, std::wstring* errMsg = nullptr) {
        std::wstring cmd = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"" + ps1Path + L"\"";
        std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
        cmdBuf.push_back(L'\0');

        STARTUPINFOW si{};
        PROCESS_INFORMATION pi{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;

        if (!CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            if (errMsg) {
                DWORD ec = GetLastError();
                wchar_t buf[256];
                swprintf(buf, 256, L"CreateProcessW failed: %lu", ec);
                *errMsg = buf;
            }
            return false;
        }

        bool ok = true;
        DWORD wait = WaitForSingleObject(pi.hProcess, timeoutMs);
        if (wait != WAIT_OBJECT_0) {
            ok = false;
            if (errMsg) *errMsg = L"Powershell timed out or wait failed";
            TerminateProcess(pi.hProcess, 1);
        }
        else {
            DWORD code = 0;
            GetExitCodeProcess(pi.hProcess, &code);
            if (exitCode) *exitCode = code;
            ok = (code == 0);
        }

        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return ok;
    }

    // 一次发送实现（不做重试）
    inline bool SendQQMailWithAttachmentOnce(const std::wstring& subject,
        const std::wstring& body,
        const std::wstring& attachmentPath,
        std::wstring* err = nullptr) {
        std::wstringstream wss;
        wss << L"[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12\r\n";
        wss << L"$ErrorActionPreference = 'Stop'\r\n";
        wss << L"$sec = ConvertTo-SecureString '" << PSEscapeSingleQuotes(kAuthCode) << L"' -AsPlainText -Force\r\n";
        wss << L"$cred = New-Object System.Management.Automation.PSCredential('" << PSEscapeSingleQuotes(kMailFrom) << L"', $sec)\r\n";
        wss << L"$to = " << BuildPsToArray(kMailTo) << L"\r\n";
        wss << L"$subj = '" << PSEscapeSingleQuotes(subject) << L"'\r\n";
        wss << L"$body = @'\r\n" << body << L"\r\n'@\r\n";
        wss << L"$att = '" << PSEscapeSingleQuotes(attachmentPath) << L"'\r\n";
        wss << L"try {\r\n";
        wss << L"  Send-MailMessage -SmtpServer '" << PSEscapeSingleQuotes(kSmtpServer) << L"' -Port " << kSmtpPort
            << L" -UseSsl -Credential $cred -From '" << PSEscapeSingleQuotes(kMailFrom) << L"' -To $to -Subject $subj -Body $body -Attachments $att -Encoding UTF8\r\n";
        wss << L"} catch {\r\n";
        wss << L"  Write-Host $_.Exception.Message\r\n";
        wss << L"  exit 1\r\n";
        wss << L"}\r\n";

        std::wstring ws = wss.str();
        int bytes = WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), (int)ws.size(), nullptr, 0, nullptr, nullptr);
        std::string utf8; utf8.resize(bytes);
        WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), (int)ws.size(), &utf8[0], bytes, nullptr, nullptr);

        std::wstring ps1 = GetTempFilePath(L"mps", L"ps1");
        if (!WriteUtf8BomFile(ps1, utf8)) {
            if (err) *err = L"写入临时 PowerShell 脚本失败";
            return false;
        }

        DWORD ec = 0;
        std::wstring em;
        bool ok = RunPowerShellFile(ps1, 120000, &ec, &em);

        DeleteFileW(ps1.c_str());

        if (!ok) {
            if (err) *err = L"发送失败，ExitCode=" + std::to_wstring(ec) + L"；" + em;
        }
        return ok;
    }

    // 带重试（最多 3 次）
    inline bool SendQQMailWithAttachment(const std::wstring& subject,
        const std::wstring& body,
        const std::wstring& attachmentPath,
        std::wstring* err = nullptr,
        int maxRetries = 3,
        DWORD retryDelayMs = 3000) {
        std::wstring lastErr;
        for (int attempt = 1; attempt <= maxRetries; ++attempt) {
            if (SendQQMailWithAttachmentOnce(subject, body, attachmentPath, &lastErr)) {
                if (err) err->clear();
                return true;
            }
            if (attempt < maxRetries) {
                Sleep(retryDelayMs);
            }
        }
        if (err) *err = lastErr;
        return false;
    }

} // namespace mail
