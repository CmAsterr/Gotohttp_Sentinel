// autorun_registry.h
// 功能：注册表开机自启动开关（HKCU/HKLM）
// - HKCU：当前用户，无需管理员；HKLM：所有用户，需要管理员权限
#pragma once

#include <windows.h>
#include <shlwapi.h>
#include <string>

#pragma comment(lib, "Shlwapi.lib")

namespace autorun {

    // 写入/删除开机自启
    // enable=true 写入；false 删除
    // allUsers=false 写 HKCU；true 写 HKLM（需管理员）
    // valueName 启动项名称，建议用你的程序名
    inline bool SetSelfAutoRun(bool enable, bool allUsers = false, const wchar_t* valueName = L"GotoHttpHelper") {
        wchar_t exePath[MAX_PATH] = { 0 };
        if (!GetModuleFileNameW(nullptr, exePath, MAX_PATH)) return false;

        std::wstring cmd = L"\"";
        cmd += exePath;
        cmd += L"\"";

        HKEY root = allUsers ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
        const wchar_t* subkey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
        HKEY hKey = nullptr;

        LONG rc = RegCreateKeyExW(root, subkey, 0, nullptr, 0, KEY_SET_VALUE | KEY_QUERY_VALUE, nullptr, &hKey, nullptr);
        if (rc != ERROR_SUCCESS) return false;

        bool ok = false;
        if (enable) {
            rc = RegSetValueExW(hKey, valueName, 0, REG_SZ,
                reinterpret_cast<const BYTE*>(cmd.c_str()),
                static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
            ok = (rc == ERROR_SUCCESS);
        }
        else {
            rc = RegDeleteValueW(hKey, valueName);
            ok = (rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND);
        }

        RegCloseKey(hKey);
        return ok;
    }

} // namespace autorun
