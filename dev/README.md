# 普通版开发说明

普通版工作目录为 `D:\Deepseek Harness\phone-mirror-share`。下面的命令均从此目录执行。日常开发使用本目录内的文件，旧工程和 Pro 版可独立维护。

| 模块 | 源码 | 本次整理时的版本 |
| --- | --- | --- |
| 手机投屏查看器 | `dev/android/src/local/phonemirror/viewer` | 1.3.6 |
| 猪猪生日提醒（光标） | `dev/cursor/src/local/phonemirror/cursor` | 1.3.0 |
| 板 1 | `dev/firmware/input_board` | 1.3.11-hid-rearm |
| 板 2 | `dev/firmware/touch_board` | 1.3.6-cursor-fix |
| 电脑投屏 | 03 目录的 `receiver.py`、`viewer.py` | 启动入口为 `open-viewer.cmd` |
| 外壳、装配 | `dev/mechanical` | 含建模脚本、装配 STEP 和 FreeCAD 文件 |

## Android

使用 JDK 17、Python 和 03 目录中的 Python 依赖。两款应用共用普通版自己的 `dev/android/sdk`，包含 Android 36 和 Build Tools 36.0.0。

```powershell
Set-Location -LiteralPath 'D:\Deepseek Harness\phone-mirror-share'
pwsh -NoProfile -File dev/android/build.ps1
pwsh -NoProfile -File dev/cursor/build.ps1
```

主应用包名为 `local.phonemirror.viewer`，输出 `dev/android/out/computer-view-lite.apk`。构建时从 03 目录读取投屏接收端身份，生成配对公钥指纹。更换 03 里的 `receiver-identity.pem` 后，须重新构建并配套发布主应用。

光标应用包名为 `local.phonemirror.cursor`，输出 `dev/cursor/out/phone-mirror-cursor.apk`，发布文件名为 `猪猪生日提醒.apk`。当前 Pro 包沿用同一光标应用，发布普通版时只更新普通版的 02 目录。

两款应用各自沿用原版签名。请将 `dev/android/.keys/release.p12` 和 `dev/cursor/.keys/release.p12` 按原目录分别加密备份，文件同名但不能互换。丢失时从备份恢复，构建脚本不会自动生成新签名。

## 固件与测试

```powershell
python -B dev/build_firmware.py 1
python -B dev/build_firmware.py 2
.\dev\test.cmd
```

固件脚本调用本机 Arduino CLI、ESP32 Arduino 3.3.12 和 esptool 5.3.1。路径见脚本开头。用 16 MB Flash 配置，板 2 沿用工程中的 `partitions.csv`。脚本核对现有分区表、合并完整镜像并验证应用区，产物在 `dev/.build/input_board` 与 `dev/.build/touch_board`。脚本只构建，不烧录，也不覆盖 01 目录。

板 1 的 `dev/firmware/input_board/build_opt.h` 必须保持 `-DUSBHOST_HID_XFER_ABORT=1`。这是 ESP32 USB Host 核心在相邻 HID 接口挂载/卸载后，对停摆接口执行 abort 并重新接收的恢复路径；改回 0 会让键鼠可能突然无响应。600ms 停滞重启只作为最后兜底。

离线测试使用 Visual Studio 2022 Professional 的 C++ 工具和 JDK，覆盖板 1 的集线器热插拔、键鼠报告和队列、USB 停滞判定以及 Android 配置序列化。寄存器采样与真实外设行为需要在板上验证。

外壳脚本使用 `dev/mechanical/deps` 里的 OCP。运行建模脚本时将该目录加入当前 Python 进程的模块搜索路径。建模脚本会写入 `dev/mechanical` 下的模型，核对后再更新 06。

## 发布

核对新产物后，将对应固件和 APK 复制至 01、02，并同步版本与操作说明。根目录已有的 `01_固件.zip` 是整理前的独立压缩包，不会随构建更新，其中也包含当时的源码。

发布成品只选择 01 至 06 目录和根说明书。发布源码时排除 `.keys`、`.build`、`out`、SDK、建模依赖和本机缓存。手动打包不会自动应用 Git 忽略规则。
