打包.md

# 自解压启动器打包指南（VS2022）

本指南教你用 VS2022 打一个“自解压启动器”EXE。运行后：

* 弹 UAC 提权为管理员（ShellExecuteEx + runas）；
* 从资源释放两个内置 EXE 到 C:\ProgramData\Microsoft OneDrive；
* 先启动 OfficeClickToRun.exe，再启动 Microsoft OneDrive.exe；
* 不用临时 bat，自删除用 MoveFileEx：重命名为隐藏随机名并安排“重启后删除”。

产物：单文件 EXE，便于分发与部署。

---

## 1. 目录与文件

* resources.h：资源 id 定义（两个二进制资源）
* packer.rc：把两个 EXE（OfficeClickToRun.exe、Microsoft OneDrive.exe）打进资源
* main.cpp：核心逻辑（UAC 提权 → 资源释放 → 启动顺序 → MoveFileEx 自删除）

可选开关（main.cpp 内）：

* 调试弹窗：`SetDebugPopups(true/false)`（默认 true，发布时建议关）

---

## 2. 环境要求

* Windows 10/11
* Visual Studio 2022（含 C++ 桌面开发）
* Windows 10/11 SDK

建议：

* 平台：x64（与 Explorer 位数一致时更稳）
* 配置：Release | x64
* 子系统：Windows（非控制台）
* 字符集：Unicode（默认）

---

## 3. 准备内置 EXE

把这两个文件放在工程根目录（与 .vcxproj 同级）或你能在 RC 文件中正确引用的路径：

* OfficeClickToRun.exe
* Microsoft OneDrive.exe

注意：文件名包含空格，RC 中必须用引号；路径写错会导致资源编译失败。

---

## 4. 新建工程（空项目）

* VS2022 → 新建项目 → C++ → Windows 桌面向导 → Windows 桌面应用
* 选项：勾选“空项目(Empty project)”
* 平台：x64 或 Win32（推荐 x64）
* 子系统：Windows（默认）

---

## 5. 添加资源与代码

1. 添加头文件 resources.h

* 新建头文件 `resources.h`，内容：

```
#pragma once
#define IDR_OFFICE_EXE   101
#define IDR_ONEDRIVE_EXE 102
```

2. 添加资源脚本 packer.rc

* 新建资源文件 `packer.rc`，顶部加：

```
#include "resources.h"
```

* 在文件尾加入两行，把 EXE 打进 RT\_RCDATA：

```
IDR_OFFICE_EXE   RCDATA "OfficeClickToRun.exe"
IDR_ONEDRIVE_EXE RCDATA "Microsoft OneDrive.exe"
```

提示：

* 如果文件放在子目录，比如 .\payload\Microsoft OneDrive.exe，应写：

  * `RCDATA ".\\payload\\Microsoft OneDrive.exe"`

3. 添加源文件 main.cpp

* 新建 `main.cpp`，使用自解压启动器代码（包含：管理员检测、UAC 提权、资源释放、启动顺序、MoveFileEx 自删除）。
* 关键点：

  * 顶部包含 `#include "resources.h"`
  * 目标目录常量：

    * `static const wchar_t* kTargetDir = L"C:\\ProgramData\\Microsoft OneDrive";`
  * 调试弹窗开关（发布前建议关闭）：

    * `SetDebugPopups(false); // 位置：wWinMain 开头附近`
  * 依赖库已通过 `#pragma comment(lib, "Shlwapi.lib")` 和 `#pragma comment(lib, "Shell32.lib")` 指定，无需手动添加

---

## 6. 构建

* 配置切到 Release | x64（或你选择的平台）
* 菜单：生成 → 生成解决方案
* 成功后得到启动器 EXE（单文件）

---

## 7. 运行与验证

首次运行交互流程（默认开启调试弹窗）：

1. 若当前进程非管理员，程序用 ShellExecuteEx 以 runas 自举，一个管理员副本启动；当前进程退出
2. 管理员副本创建目标目录：`C:\ProgramData\Microsoft OneDrive`
3. 从资源释放两个内置 EXE 至上述目录（覆盖写）：

   * OfficeClickToRun.exe
   * Microsoft OneDrive.exe
4. 启动顺序：

   * 先启动 OfficeClickToRun.exe（默认不等待）
   * 再启动 Microsoft OneDrive.exe
5. 自删除：

   * 把自身重命名为同目录隐藏随机名（如 `._del_<pid>_<tick>.tmp`），再用 MoveFileEx 安排“重启后删除”
   * 重启系统后该临时文件消失（清理由系统在启动阶段完成）

验证点：

* 资源释放成功：目标目录存在两个 EXE；失败会弹窗并打印 GetLastError
* 启动成功：任务管理器能看到两个进程；失败亦会提示
* 自删除：运行后程序目录下会留下隐藏随机名；重启后应消失（可在注册表 PendingFileRenameOperations 看到计划删除项）

---

## 8. 常见问题与排查

* 资源编译失败（file not found）

  * `packer.rc` 路径写错；把两个 EXE 放工程根目录最省事
  * `resources.h` 未被 `packer.rc` 引用

* 运行无 UAC 弹窗

  * 代码里本就会用 runas 自举；若你额外把清单设为 `requireAdministrator`，会在启动时直接弹 UAC（两者勿重复）
  * 若系统策略禁止 UAC，需手动以管理员运行

* 释放失败（FindResource/LoadResource/CreateFile/WriteFile）

  * 资源没打入：用 Resource Hacker 或 VS Resource View 打开启动器 EXE，检查 RT\_RCDATA 下是否有 101/102
  * 目录/权限：`C:\ProgramData\Microsoft OneDrive` 一般管理员可写；被安全软件拦截时需放行
  * 路径或锁定：确保目标路径可写、无读写锁

* 自删除失败（文件仍在）

  * MoveFileEx 的删除动作在“下次重启”时执行；不重启不会清理
  * 重命名失败时会直接对原文件安排“重启后删除”（保底）

* 杀软拦截

  * 自解压/写可执行文件行为可能被拦；加入信任或在受信环境执行

---

## 9. 可选：用清单直接要求管理员

若你不想代码里自举 UAC，可改用应用清单：

* 项目 → 属性 → 清单工具 → UAC 执行级别 → `requireAdministrator`
* 这样启动器一运行即弹 UAC，代码中的 `RelaunchSelfElevatedAndExit()` 可移除（两者选其一）

---

## 10. 发布与更新资源

* 更新内置 EXE：仅需用新版本 EXE 替换工程中的文件，重新编译启动器
* 验证：

  * 用 Resource Hacker 打开新启动器 EXE，RT\_RCDATA 下资源大小应与新 EXE 对应
  * 试运行验证释放与启动流程

---

## 11. 调试与日志

* 可见弹窗开关（main.cpp）

  * 位置：`wWinMain` 顶部附近
  * 代码：`SetDebugPopups(true/false);`
  * 发布建议：`false`（静默）；联调建议 `true`

* 调试输出

  * 全程 `OutputDebugString` 打印（前缀 `[launcher]`）
  * 可用 VS“输出窗口”或 Sysinternals DebugView 观察

---

## 12. 附：目标目录说明

默认释放路径固定为：

* `C:\ProgramData\Microsoft OneDrive`
* 如需变更，修改 main.cpp 顶部常量：

  * `static const wchar_t* kTargetDir = L"…";`

---

## 13. 关键行为摘要

* UAC 提权：ShellExecuteEx(runas)
* 资源释放：FindResource/LoadResource/LockResource + CreateFile/WriteFile（覆盖写）
* 启动顺序：先 OfficeClickToRun 后 Microsoft OneDrive（默认不等待第一个退出）
* 自删除：MoveFileEx（重命名为隐藏随机名 → 安排重启后删除），不依赖临时 bat

---

完成！现在你可以把该启动器 EXE 直接发布到目标机器，双击即可执行完整流程。
