> 项目有点乱暂时没时间整理了，以后有空弄

> 起因是数据结构这门课要扫码签到，抓包发现不像学习通扫码那样直接就是一个 get 请求。于是想找一个现成的延迟低的投屏软件，还有隐蔽性好。最终选择了 [Gotohttp](https://gotohttp.com)，B2C实现，堪称完美。不过运行时有托盘图标和界面，依赖 `gotohttp.ini` 里的控制码，还有运行其他程序 uac 弹窗时左上角有图标等。于是有了这个项目，把该隐藏的都隐藏了，同时在用户层守护 `.ini` 文件（不会内核文件监控太菜了），机器上线和 `.ini` 文件新建/删除/修改都会发送相应邮件提醒，以及注册表自启动。把 gotohttp.exe 用 resource hacker 改成了 OneDrive（蓝色比较像），这个辅助进程改成 OfficeClickToRun。

- GotoHttp辅助_cpp
  - 项目主体，GotoHttp辅助.exe 实现上述功能。具体见 GotoHttp辅助_cpp\README.md。笔者把 GotoHttp辅助.exe 用 RH 改成了 OfficeClickToRun.exe。
- 打包合并
  - GotohttpFucker.exe：将 Microsoft OneDrive.exe 和 OfficeClickToRun.exe 释放到 C:\ProgramData\Microsoft OneDrive 并运行，然后自删除
- 思路
  - 存了一些问 ai 的话（gpt-5 codex 屌👍）
- 图标
  - 把正版 OneDrive 和 OfficeClickToRun 图标扣下来了