# 普通版开发说明

最新发布版本为 **v1.3.6**；当前工作区主 App 为 **1.4.0**（仅映射配置，无投屏）。普通版工作目录为 `D:\Deepseek Harness\phone-mirror-share`。下面的命令均从此目录执行。日常开发使用本目录内的文件，旧工程和 Pro 版可独立维护。

| 模块 | 源码 | 当前版本 |
| --- | --- | --- |
| 键鼠映射配置 | `dev/android/src/local/phonemirror/viewer` | 1.4.0 |
| 猪猪生日提醒（光标） | `dev/cursor/src/local/phonemirror/cursor` | 1.5.0 |
| 板 1 | `dev/firmware/input_board` | 1.3.14-usb-rx |
| 板 2 | `dev/firmware/touch_board` | 1.5.3-touch-trace |
| 外壳、装配 | `dev/mechanical` | 含建模脚本、装配 STEP 和 FreeCAD 文件 |

`03_NDI投屏工具` 是第三方 NDI 投屏工具（安卓发送 APK、Windows 接收端），原样收录、无源码；发布时随 03 一并打包。

## Android

使用 JDK 17。两款应用共用普通版自己的 `dev/android/sdk`，包含 Android 36 和 Build Tools 36.0.0。

```powershell
Set-Location -LiteralPath 'D:\Deepseek Harness\phone-mirror-share'
pwsh -NoProfile -File dev/android/build.ps1
pwsh -NoProfile -File dev/cursor/build.ps1
```

主应用包名为 `local.phonemirror.viewer`，输出 `dev/android/out/键鼠映射配置.apk`。安装包只包含映射配置、蓝牙写入和截图/JSON 导入，已移除投屏、录屏权限和旧接收端依赖。

光标应用包名为 `local.phonemirror.cursor`，输出 `dev/cursor/out/phone-mirror-cursor.apk`，发布文件名为 `猪猪生日提醒.apk`。USB 版与原 BLE 光标协议不兼容，只更新普通版的 02 目录。

两款应用各自沿用原版签名。请将 `dev/android/.keys/release.p12` 和 `dev/cursor/.keys/release.p12` 按原目录分别加密备份，文件同名但不能互换。丢失时从备份恢复，构建脚本不会自动生成新签名。

## 固件与测试

板 2 的 USB 编号独立保存在 NVS 的 `pm2-usb/vidpid`，高 16 位为 VID。启动时在 `USB.begin()` 前应用，串口诊断 `D` 的 `PM2 USB` 行显示当前生效值。BLE 写入沿用分片、CRC 和 BOOT 确认，独立命令为 8 字节（ASCII USB、版本 1、小端 VID、小端 PID）。仅接受预设，映射协议与 JSON 不变。两款 APK 共用 `dev/shared/UsbPreset.java`。设备编号参考 Linux v6.12 的 `drivers/hid/hid-ids.h` 和 `hid-multitouch.c`。

同键触点间隔按键保存。自定义间隔的 JSON 使用版本 6/7，`tap_intervals_ms` 每项依次为键名、下限、上限。写入板 2 时，只发送已放置至少两个触点且间隔非默认的按键。二进制版本 19/20 在 17/18 的动作规则后追加一字节记录数，每条为一字节键码和两个小端 16 位毫秒值。上下限相等表示固定间隔。无自定义间隔时沿用旧格式。新固件兼容旧配置。

`dev/test.cmd` 会将 Java 生成的配置交给板 2 的实际解码和调度代码，覆盖旧格式、随机上下限、跨键并行等待和计时器回绕。

光标 App 1.5.0 只申请 USB Touchscreen 的 Vendor Bulk 接口，不接管触摸 HID。每帧 16 字节，包含方向标记 PM 或 PC、版本 2、状态、会话号、旋转、两项小端 16 位尺寸或坐标、16 位状态序号与异或校验。板 2 仅在 App 确认当前状态序号后接受光标点击。宽高仍按速度倍率缩放，悬浮窗与 HID 点击共用板 2 绝对坐标。

板 2 从 1.4.1 起通过 USBVendor 构造函数注册描述符，主循环直接读写 TinyUSB 的 Vendor FIFO。Arduino-ESP32 3.3.12 的单参数接收回调与本工程链接的 TinyUSB 三参数回调不匹配，旧版的 Arduino 接收队列收不到数据。构建后可在 ELF 中检查 `CursorUsb::tick()` 是否调用 `tud_vendor_n_read`。

光标服务运行时，间隔几秒读取两次板 2 串口诊断 `D`。比较 `PM2 CURSOR_USB` 中的 `mounted`（接口挂载）、`rx_bytes`（读入字节数）、`rx_frames`（有效帧数）、`tx_frames`（已交给发送队列的帧数）。亮屏待机时三个计数应继续增长。发送入队不保证手机已收到数据。

映射时每秒同步一次，光标可见时每 200 ms 同步一次，移动最快每 8 ms 上报。板 2 超过 800 ms 没有收到有效确认会释放拖动，失联 5 秒后退出光标模式。服务在熄屏时主动关闭连接，亮屏后重新枚举。重试间隔为 1、2、4、8 秒，成功收到有效数据后重置。用户主动停止时清除运行意图。

真机验收请先关闭蓝牙确认 HID 多指和光标可同时工作，再用蓝牙耳机播放音频并测试 End、鼠标拖动和旋转。分别在亮屏闲置和熄屏 30 分钟、2 小时、8 小时后检查唤出。另测拖动中拔线、板 2 重启、系统回收进程、拒绝 USB 权限、主动停止和 BOOT 写入。离线测试只模拟协议与计时，无法验证 Android USB 枚举或厂商后台策略。

```powershell
python -B dev/build_firmware.py 1
python -B dev/build_firmware.py 2
.\dev\test.cmd
```

固件脚本调用本机 Arduino CLI、ESP32 Arduino 3.3.12 和 esptool 5.3.1。路径见脚本开头。用 16 MB Flash 配置，板 2 沿用工程中的 `partitions.csv`。脚本核对现有分区表、合并完整镜像并验证应用区，产物在 `dev/.build/input_board` 与 `dev/.build/touch_board`。脚本只构建，不烧录，也不覆盖 01 目录。

板 1 保留 `-DUSBHOST_HID_XFER_ABORT=0`。在 `USBHost.begin()` 前用 `USBHost.setCore()` 将主机任务绑定到初始化所在核心。串口诊断 `PM1 USB_RX` 的 `init_core` 和 `host_core` 应相同。当前启动的 `unmask_attempts` 只统计尝试次数，判断是否恢复还需观察 `xfer` 和实际键鼠报告能否继续增长。`PM1 USB HID` 的 `in_ep` 记录默认备用设置中的中断输入端点地址，00 表示未匹配。

`UsbStall.h` 和 `UsbDiagnostics.h` 监测 DWC2 非 DMA 主机模式下的 RXFLVL。端口稳定、帧计数前进、接收有待处理数据且中断被屏蔽、传输计数和通道状态连续 100 毫秒不变时，在主机任务临界区再次核对后仅置位 GINTMSK 的 RXFLVL 位，由原有中断处理函数读取 FIFO。若阻塞持续到 600 毫秒，单机模式会先发清空事件和空键鼠状态再重启。保留原有的全通道停止判定。断连、拓扑变化、传输进展、帧计数停滞或采样间隔过长都会中断连续计时。

离线测试使用 Visual Studio 2022 Professional 的 C++ 工具和 JDK，覆盖板 1 的集线器热插拔、键鼠报告和队列、USB 停滞判定以及 Android 配置序列化。`tests/touch/owners.cpp` 在模拟 USB、BLE、时钟及存储环境下运行板 2 的实际动作代码，验证触点归属、等待与取消、满队列重试及多报告帧的连续性。寄存器采样与真实外设行为需要在板上验证。

板 2 的 `TouchManager.h` 管理动作实例和触点。按下请求失败后由调用方在输入仍有效时重试。调用 `finish` 后，管理器负责重试尚未入队的抬起事件。宏和连点共用 ID 64，多个规则可以交替执行，单个宏运行时重复触发同一宏会被忽略。同键多动作共用 ID 65。PC 模式按远端 ID 管理，最多同时接收 64 个已按下或等待的不同 ID，最多输出 10 个触点。

上述 ID 用于内部动作管理。`TouchHid.h` 轮换分配发给手机的 HID Contact ID（0–9），同一按压期间保持编号不变。抬起帧入队后立即锁定编号，最后一包提交且 USB 端点再次就绪后开始计时，经过 `ReuseMs`（50 毫秒）才允许复用。保留摇杆和视角的空位后没有其他可用编号时，普通动作按原排队机制等待。

`TouchManager` 用动作类型和索引区分动作，包含共用逻辑 ID 的不同绑定。`TouchHid` 在开始发送新帧前检查其他动作最近完成的反向事件。按下与抬起之间的 `ActionGapMs` 为 5 毫秒，两种先后顺序都适用。移动、续包和显式全部抬起不单独加间隔，仍按队列顺序发送。串口 `PM2 REUSE` 应显示 `delay_ms=50 action_gap_ms=5`。

同键多点的 `TapHoldMs` 从按下最后一包提交后端点再次就绪时起算。调度器至少等 10 毫秒再请求抬起，抬起完成后才开始下一个点的配置间隔。按键类抬起尚未发完或发完不足 15 毫秒时，`cameraMustWait` 只暂缓新视角按下入队。已有视角移动、摇杆抬起和视角触边重建不额外套用 15 毫秒。串口 `PM2 TIMING` 显示这两项和采集状态。

板 2 诊断口使用 460800 波特率和 WireLink 空载荷命令。`A` 开始或重新采集，`T` 冻结并逐行导出后重新采集，`E` 停止并释放记录内存。工具位于 `01_固件/板2_触摸板/touch_trace.py`。从最后一包成功提交时的 HID 快照提取变化，同帧共用微秒时间戳。时间戳为 32 位，脚本按相邻记录差值处理回绕。HELD 是开始记录时已按住的触点，DISCONNECT 表示有触点时连接中断，MOUSE 是板 2 收到的本地映射非零鼠标增量。动作索引从 0 开始，Tap 和 Button 对应 JSON 的 actions 下标。坐标为旋转后的 0–32767 HID 值。

通过串口诊断命令 `D` 查看 `PM2 OWNER` 的占用、等待、拒绝、取消和重试统计，`PM2 SLOT` 列出当前持有或等待释放的实例，`PM2 PENDING` 记录点击队列溢出与超时。`PM2 REUSE` 中的 `wait_retries` 累计因编号暂不可用而重试的次数，`pending_up` 是等待抬起帧发送完成的编号位图。真机验证时可按住摇杆并持续转动视角，逐步把共享触点占满，再按住一个新键。松开一个已生效的键后，新键应在冷却结束后自动生效。重复测试并提前松开等待键，应无补按。

外壳脚本使用 `dev/mechanical/deps` 里的 OCP。运行建模脚本时将该目录加入当前 Python 进程的模块搜索路径。建模脚本会写入 `dev/mechanical` 下的模型，核对后再更新 06。

## 发布

核对新产物后，将对应固件和 APK 复制至 01、02，并同步版本与操作说明。以这两个目录中的文件为准。历史压缩包不会随构建更新，可能含旧固件和源码。

板 2 附带的 [touch_trace.cmd](../01_固件/板2_触摸板/touch_trace.cmd) 和 [touch_trace.py](../01_固件/板2_触摸板/touch_trace.py) 要一起打包。按[触点诊断说明](../01_固件/说明书.md#可选的板-2-触点诊断)核对入口。诊断默认关闭，启用时分配 48 KiB，保存最近 4096 条事件。还需在相同设备和输入负载下对比采集开关前后的响应时间、积压及遗漏情况。

发布成品只选择 01 至 06 目录和根说明书，排除 `traces/`、个人配置、日志和录屏。发布源码时还要排除 `.keys`、`.build`、`out`、SDK、建模依赖和本机缓存。手动打包不会自动应用 Git 忽略规则。
