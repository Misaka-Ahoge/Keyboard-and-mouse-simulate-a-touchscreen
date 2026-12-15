# 普通版会话交接

请接手普通版。自你所在的会话分支创建后，项目已拆为普通版与 Pro 版。普通版唯一开发根目录是 `D:\Deepseek Harness\phone-mirror-share`。先读工作区 `AGENTS.md` 和普通版的 `dev/README.md`，以当前磁盘文件和我最新的指令为准，保留其他会话及我手动做的修改。

普通版的投屏与映射 App 在 `dev/android`，独立光标 App 在 `dev/cursor`，板 1、板 2 在 `dev/firmware/input_board`、`dev/firmware/touch_board`，电脑投屏代码直接维护 03 目录。01 和 02 是发布成品，根目录的固件 ZIP 是旧快照。不要把源码放回 01，也不要从旧压缩包覆盖现有工程。普通版继续使用原名称、包名、签名和 03 目录的投屏身份。不要输出或分享签名文件。

普通版现有基线为主 App 1.3.6、光标 1.3.0、板 1 的 1.3.11-hid-rearm 和板 2 的 1.3.6-cursor-fix。板 1 此版恢复了 ESP32 USB Host 核心的 HID 接口 abort/重新挂接（`USBHOST_HID_XFER_ABORT=1`），用于修复运行中键鼠突然无响应；600ms 停滞重启只作为兜底。已验证两款 App 在新路径构建、签名及内容匹配，已验证原固件产物重新合并的结果和离线测试。后续修改请按 `dev/README.md` 构建并验证相应模块，发布时同步普通版成品与文档。

另一会话负责 `phone-mirror-share-pro`，其中有独立包名、签名和 MAKCU 融合功能。请勿把 Pro 的改动合入普通版或改写 Pro 文件。旧 `phone-mirror` 和 `phone-mirror-share-build` 不再作为普通版源码来源。旧目录中的嘉立创 EDA MCP 仍被本机配置引用，请保留。收到这段交接后，先确认你理解新的目录分工，等待我给出具体开发任务。
