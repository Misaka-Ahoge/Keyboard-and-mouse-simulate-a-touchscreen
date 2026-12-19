# 普通版开发说明

最新发布版本为 **v1.3.5**；当前工作区主 App 为 **1.4.0**（仅映射配置，无投屏）。普通版工作目录为 `D:\Deepseek Harness\phone-mirror-share`。下面的命令均从此目录执行。日常开发使用本目录内的文件，旧工程和 Pro 版可独立维护。

| 模块 | 源码 | 当前版本 |
| --- | --- | --- |
| 键鼠映射配置 | `dev/android/src/local/phonemirror/viewer` | 1.4.0 |
| 猪猪生日提醒（光标） | `dev/cursor/src/local/phonemirror/cursor` | 1.5.0 |
| 板 1 | `dev/firmware/input_board` | 1.3.13-no-abort |
| 板 2 | `dev/firmware/touch_board` | 1.5.1-touch-reuse |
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

板 1 的 `dev/firmware/input_board/build_opt.h` 必须保持 `-DUSBHOST_HID_XFER_ABORT=0`。ESP32 USB Host 核心的 abort/重新挂接会在 DWC2 上留下停在 disabling 的 HID IN 通道，实测会让鼠标或键盘在启动或热插拔后失联；关闭该路径后常规枚举和热插拔稳定。600ms 停滞重启只作为最后兜底。

离线测试使用 Visual Studio 2022 Professional 的 C++ 工具和 JDK，覆盖板 1 的集线器热插拔、键鼠报告和队列、USB 停滞判定以及 Android 配置序列化。`tests/touch/owners.cpp` 在模拟 USB、BLE、时钟及存储环境下运行板 2 的实际动作代码，验证触点归属、等待与取消、满队列重试及多报告帧的连续性。寄存器采样与真实外设行为需要在板上验证。

板 2 的 `TouchManager.h` 管理动作实例和触点。按下请求失败后由调用方在输入仍有效时重试。调用 `finish` 后，管理器负责重试尚未入队的抬起事件。宏和连点共用 ID 64，多个规则可以交替执行，单个宏运行时重复触发同一宏会被忽略。同键多动作共用 ID 65。PC 模式按远端 ID 管理，最多同时接收 64 个已按下或等待的不同 ID，最多输出 10 个触点。

上述 ID 用于内部动作管理。`TouchHid.h` 轮换分配发给手机的 HID Contact ID（0–9），同一按压期间保持编号不变。抬起帧入队后立即锁定编号，最后一包提交且 USB 端点再次就绪后开始计时，经过 `ReuseMs`（30 毫秒）才允许复用。保留摇杆和视角的空位后没有其他可用编号时，普通动作按原排队机制等待。

通过串口诊断命令 `D` 查看 `PM2 OWNER` 的占用、等待、拒绝、取消和重试统计，`PM2 SLOT` 列出当前持有或等待释放的实例，`PM2 PENDING` 记录点击队列溢出与超时。`PM2 REUSE` 中的 `wait_retries` 累计因编号暂不可用而重试的次数，`pending_up` 是等待抬起帧发送完成的编号位图。真机验证时可按住摇杆并持续转动视角，逐步把共享触点占满，再按住一个新键。松开一个已生效的键后，新键应在冷却结束后自动生效。重复测试并提前松开等待键，应无补按。

外壳脚本使用 `dev/mechanical/deps` 里的 OCP。运行建模脚本时将该目录加入当前 Python 进程的模块搜索路径。建模脚本会写入 `dev/mechanical` 下的模型，核对后再更新 06。

## 发布

核对新产物后，将对应固件和 APK 复制至 01、02，并同步版本与操作说明。根目录已有的 `01_固件.zip` 是整理前的独立压缩包，不会随构建更新，其中也包含当时的源码。

发布成品只选择 01 至 06 目录和根说明书。发布源码时排除 `.keys`、`.build`、`out`、SDK、建模依赖和本机缓存。手动打包不会自动应用 Git 忽略规则。
