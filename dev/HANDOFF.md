# 普通版会话交接

请接手普通版。自你所在的会话分支创建后，项目已拆为普通版与 Pro 版。普通版唯一开发根目录是 `D:\Deepseek Harness\phone-mirror-share`。先读工作区 `AGENTS.md` 和普通版的 `dev/README.md`，以当前磁盘文件和我最新的指令为准，保留其他会话及我手动做的修改。

普通版的映射配置 App 在 `dev/android`，独立光标 App 在 `dev/cursor`，板 1、板 2 在 `dev/firmware/input_board`、`dev/firmware/touch_board`。App 内置投屏和旧 `03_电脑端` 接收端已移除，电脑投屏改用 `03_NDI投屏工具`（第三方成品，无源码）。01 和 02 是发布成品，根目录的固件 ZIP 是旧快照。不要把源码放回 01，也不要从旧压缩包覆盖现有工程。普通版继续沿用原包名和签名。不要输出或分享签名文件。

普通版已发布基线仍为 v1.3.5：主 App 1.3.7、光标 1.3.0、板 1 的 1.3.13-no-abort 和板 2 的 1.3.7-touch-rate。当前工作区板 2 已更新为 1.3.10-tap-gap，主 App 为 1.3.10，光标 App 为 1.3.1，支持独立调速。板 2 的触点管理增加了 owner/lock、等待队列、取消和 USB 忙时的释放重试。板 1 关闭了 ESP32 USB Host 的 HID abort/重新挂接路径（`USBHOST_HID_XFER_ABORT=0`）；开启该路径会把正常 HID 端点留在 disabling 状态，导致启动或热插拔后只识别键盘或鼠标。600ms 停滞重启保留为兜底。后续修改请按 `dev/README.md` 构建并验证相应模块，发布时同步普通版成品与文档。

另一会话负责 `phone-mirror-share-pro`，其中有独立包名、签名和 MAKCU 融合功能。请勿把 Pro 的改动合入普通版或改写 Pro 文件。旧 `phone-mirror` 和 `phone-mirror-share-build` 不再作为普通版源码来源。旧目录中的嘉立创 EDA MCP 仍被本机配置引用，请保留。收到这段交接后，先确认你理解新的目录分工，等待我给出具体开发任务。
