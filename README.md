# 键鼠映射模拟触摸

两块 ESP32-S3 把键盘鼠标输入转换成手机或平板的触摸操作：板 1 采集键鼠并通过串口转发，板 2 输出原生 USB HID 触摸。映射在安卓 App 里编辑，通过蓝牙写入板 2。

> 原作者：**Misaka-Ahoge** · 交流群：QQ `1135794721`

## 下载

**成品包（不含源码）**：到 [Releases](https://github.com/Misaka-Ahoge/Keyboard-and-mouse-simulate-a-touchscreen/releases) 下载最新的 `phone-mirror-share-v*.zip`。

当前版本 **v1.3.3**，修复运行中键鼠突然无响应的问题。板 1 固件更新到 **1.3.11-hid-rearm**，恢复了 ESP32 USB Host 核心对相邻 HID 接口的 abort 与重新挂接；板 2 仍为 1.3.6-cursor-fix，两款 App 仍为 1.3.6 / 1.3.0。已经刷过本项目的板 1 只需更新 `input_board.ino.bin`（地址 `0x10000`），板 2、App 和映射配置无需重写。

解压后按顺序操作：

1. 按 `01_固件/flash_download_tool烧录说明.md` 刷写两块板，不需要安装 Arduino IDE；
2. 在安卓手机或平板安装 `02_手机平板APK/computer-view-lite.apk`；
3. 在 App 里编辑映射，通过蓝牙写入板 2；
4. 需要电脑看大屏时，双击 `03_电脑端/open-viewer.cmd`。

更完整的步骤见包内 [说明书.md](说明书.md)。

## 仓库内容

| 目录 | 内容 |
| --- | --- |
| [01_固件](01_固件) | 两块板已编译的 `.bin` 与烧录说明，源码在 `dev/firmware` |
| [02_手机平板APK](02_手机平板APK) | 投屏 App 与光标服务 App |
| [03_电脑端](03_电脑端（可要可不要，仅起到投屏作用）) | Windows 投屏接收端 |
| [04_材料与接线](04_材料与接线) | 采购清单与接线说明 |
| [05_PCB载板](05_PCB载板（可不要，直接用杜邦线连）) | 载板 Gerber |
| [06_3D打印外壳](06_3D打印外壳) | 外壳 STL 与装配 STEP |
| [dev](dev) | 两块板、Android App 与电脑端的源码、构建脚本和离线测试 |

仓库里保留源码；Release 里的成品包不含源码。

## 二次分发

转载或修改后再发布，请注明原作者 **Misaka-Ahoge** 和本仓库地址，并保留各目录下的说明书。项目按现状提供，不对使用后果作担保。
