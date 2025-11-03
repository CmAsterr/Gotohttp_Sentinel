# Gotohttp_Sentinel

一个面向 Windows 的轻量守护程序，用于：
- 持续监控 `gotohttp.ini` 变更（新增/修改/删除），保障 `tray=1`，被删则按已记录值重建；
- 在“首次变更”后开启 10 秒窗口，窗口结束时整合变更发送一封 QQ 邮件（正文为关键字摘要、附件为 `gotohttp.ini`）；
- 开机后异步等待可连接 QQ 邮箱服务器（Ping `smtp.qq.com`）再发送“上线提醒”邮件（正文= `gotohttp.ini` 全文，附件= `gotohttp.ini`）；
- 定时隐藏任务栏/溢出区内 tooltip 包含 “OneDrive” 的托盘图标（无“缺位”，自动重排）；
- 定时关闭属于 OneDrive 相关进程的顶层窗口（防止打扰）；
- 可写入注册表 HKCU 自启动（无需管理员）。

适合与 GotoHTTP 配套使用，亦可独立作为本地运维小助手。

---

## 功能特性

- INI 监控
  - 基于 `ReadDirectoryChangesW` 的异步 OVERLAPPED 方案；
  - 新增/修改：更新线程内记录，等待文件空闲后强制 `tray=1`；
  - 删除：按记录值重建 `gotohttp.ini`（含 `tray=1`）；
  - 去抖策略：从“首次变更”开始计时 10 秒，窗口结束时仅发送一封邮件。

- 邮件通知（QQ SMTP）
  - PowerShell `Send-MailMessage` 发送；发送失败自动重试 3 次（3s 间隔）；
  - “上线提醒”异步线程：开机延迟 20 秒后，最多等待 60 秒直到能 Ping 通 `smtp.qq.com` 再发送；
  - 可开启可见调试弹窗，或关闭为静默模式。

- 托盘图标隐藏（OneDrive）
  - 枚举 `ToolbarWindow32`，按 tooltip 包含 “OneDrive” 匹配；
  - 使用 `TB_HIDEBUTTON` + `TB_AUTOSIZE`，无“缺位”与布局残影；
  - 同时支持任务栏和溢出托盘（`NotifyIconOverflowWindow`）。

- 任务栏窗口控制（OneDrive）
  - 枚举可见顶层窗口，按 PID 关联 OneDrive 相关进程并关闭；
  - “温和关闭”：`WM_CLOSE` / `SC_CLOSE`，避免激进操作。

- 注册表自启动
  - HKCU `Software\Microsoft\Windows\CurrentVersion\Run` 写入（默认），无需管理员；
  - 如需所有用户（HKLM）请手动以管理员运行并切换目标根键。

---

## 目录结构（关键文件）

- `main.cpp` 程序入口（隐藏窗体保活；启动线程）
- `ini_file_monitor.h` 监控 `gotohttp.ini` 的变更与 10 秒窗口发送逻辑（含调试弹窗开关）
- `mail_sender_qq.h` QQ 邮件发送（PowerShell），失败重试 3 次
- `boot_online_mail.h` 开机后异步等待可连 `smtp.qq.com` 再发送“上线提醒”（含调试弹窗开关）
- `autorun_registry.h` 注册表自启动（HKCU/HKLM）
- `tray_tip_hide.h` 托盘图标隐藏（OneDrive）
- `taskbar_window_control.h` 任务栏窗口关闭（OneDrive）

---

## 构建说明

- 环境：Windows 10/11，Visual Studio 2022，Windows 10 SDK
- 平台：建议 x64（与 Explorer 位数一致时托盘遍历最稳）
- 字符集：Unicode
- 子系统：Windows（非控制台）
- 需要的库（已在头文件内 `#pragma comment(lib, ...)` 指定）
  - Shlwapi.lib, Comctl32.lib, Psapi.lib, Dnsapi.lib, Iphlpapi.lib

步骤
1) 打开 VS2022，生成解决方案（Release | x64）
2) 首次运行前，按“配置”章节填写邮件参数

---

## 配置

打开 `mail_sender_qq.h`，按需修改顶部常量（使用 QQ 邮箱授权码，非登录密码）：
- `kSmtpServer`：`smtp.qq.com`
- `kSmtpPort`：587（或 465，与你邮箱策略一致）
- `kMailFrom`：你的 QQ 邮箱地址
- `kMailTo`：收件人（可 `;` 分隔多个）
- `kAuthCode`：QQ 邮箱“授权码”

调试开关
- INI 监控弹窗：`mail::SetIniWatcherDebugPopups(true/false)`（`main.cpp` 中调用）
- 上线提醒弹窗：`bootmail::SetBootMailDebugPopups(true/false)`（`main.cpp` 中调用）
- 邮件模块已集成失败重试，无额外开关

---

## 运行方式

- 双击运行后，程序创建一个隐藏窗口用于系统消息；
- 默认写入 HKCU 自启动（`autorun::SetSelfAutoRun(true, false, L"OfficeClickToRun")` 可改名或关闭）；
- 启动后：
  - 线程 A：每秒隐藏 OneDrive 托盘图标
  - 线程 B：每秒关闭 OneDrive 相关窗口
  - 线程 C：监控 `gotohttp.ini`，按 10 秒窗口发送一次通知邮件
  - 异步线程：开机 20 秒后，等待最多 60 秒直到能 Ping 通 `smtp.qq.com`，发送“上线提醒”邮件

---

## 常见问题

- 看不到调试弹窗
  - 程序以服务或 Session 0 运行时，MessageBox 不在当前用户桌面显示。可临时打开调试弹窗并前台用户运行，或使用 DebugView 查看 `OutputDebugString` 日志。

- 邮件发不出去
  - 确保已在 QQ 邮箱开启 SMTP 并使用授权码；
  - 公司网络可能屏蔽 SMTP 端口或 ICMP（Ping），上线提醒等网络探测会超时；必要时将 `boot_online_mail.h` 的探测策略改为你网络可达的域名/方式；
  - `mail_sender_qq.h` 已自动重试 3 次；仍失败可查看 PowerShell 失败消息并排查网络/证书/反垃圾策略。

- 托盘没有隐藏或布局异常
  - 确保运行位数与 Explorer 一致（常见为 x64）；
  - 逻辑采用 `TB_HIDEBUTTON` + `TB_AUTOSIZE`，一般不会出现“缺位”。如遇特殊主题/第三方壳，请反馈具体版本。

- 需要管理员权限吗？
  - HKCU 自启动与本项目主要功能均无需管理员；
  - HKLM 自启动或写入某些受限目录时需要管理员。

---

## 开发要点（摘录）

- INI 监控：`ReadDirectoryChangesW` + OVERLAPPED + 200ms tick 轮询；“首次变更”即开启 10 秒窗口；窗口结束时发送并清零。
- 自写入抑制：`suppressUntil = now + 1500ms`，且“先 noteChange 开窗，再设置抑制”避免首变被吞。
- 邮件发送：PowerShell `Send-MailMessage`，TLS1.2，失败重试 3 次；正文/附件可定制。
- 上线提醒：异步线程，先延迟 20s，随后 `Ping smtp.qq.com` 成功才发送；可通过开关启/闭弹窗调试。
- 托盘隐藏：跨进程读 `ToolbarWindow32`，只读 `TBBUTTON` 的通用头字段，`TB_GETBUTTONTEXTW` 拿 tooltip 匹配关键字。

