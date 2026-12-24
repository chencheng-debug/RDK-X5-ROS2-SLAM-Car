# SlamCar · Android 蓝牙遥控器

Android 原生层负责设备扫描、连接与收发，WebView 显示驾驶、建图、连接和原始数据页面。界面代码也能在电脑浏览器中运行。

## 不接小车体验界面

在本目录执行以下命令。Windows 可以用 `py -3` 替换 `python3`。

```bash
python3 -m http.server 8765 --bind 127.0.0.1 --directory app/src/main/assets/app_phone
```

打开 [模拟驾驶](http://127.0.0.1:8765/?transport=mock&connected=1) 或 [模拟建图](http://127.0.0.1:8765/?transport=mock&connected=1&tab=slamPage)。拖动摇杆观察速度，切换到建图页尝试开始、暂停、继续和保存。用 Ctrl+C 停止预览。

`transport=mock` 使用浏览器内的模拟设备，`connected=1` 自动连接该设备。模拟点数与速度只用于界面演示，不会驱动电机或生成地图。

## 电脑浏览器连接实车

[从下载到连接的完整步骤](../README.zh.md#在电脑上运行网页遥控器) · [English](../README.md#run-the-controller-on-a-computer)

如果只想把网页给另一台电脑，复制整个 [app_phone](app/src/main/assets/app_phone) 文件夹即可，保留 `index.html`、`styles.css` 和 `src/`。进入复制后的 `app_phone` 目录，执行 `py -3 -m http.server 8765 --bind 127.0.0.1`（macOS / Linux 用 `python3` 替换 `py -3`）。在这台电脑上打开下方链接。`127.0.0.1` 指向访问者自己的电脑，把链接发给别人之前也要把文件给对方。

| 连接方式 | “链路日志”旁的标记 | 没有反馈时先检查 |
| --- | --- | --- |
| [经典 SPP](http://127.0.0.1:8765/?transport=serial&baud=9600&tab=connectionPage) | 网页串口 | 系统是否已配对、是否选了传出端口、其他程序是否占用了该端口。不要选 X5 与 STM32 之间的 USB 转 TTL。 |
| [BLE](http://127.0.0.1:8765/?transport=ble&tab=connectionPage) | 网页蓝牙 | 模块是否正在广播 BLE、是否已被手机连接。能选中但连不上时，核对 [bridge.js](app/src/main/assets/app_phone/src/bridge.js) 中 `BLE_SERVICES` 的服务 UUID 和特征的写入、通知能力。 |

- **只看到模拟设备**。用上面的实车入口重新打开页面。`transport=mock` 下切换 SPP / BLE 按钮仍然是模拟模式。
- **显示“串口不可用”或“蓝牙不可用”**。检查“链路日志”中的安全上下文和浏览器 API 支持。使用本机回环地址或 [HTTPS](https://developer.mozilla.org/en-US/docs/Web/Security/Defenses/Secure_Contexts)。Python 静态服务不提供 `transport=proxy` 需要的串口代理。
- **看到 115200 和 9600 两个数值**。网页串口默认以 115200 打开，SPP 链接用 `baud=9600` 覆盖这个参数。它不会改写蓝牙模块的 UART 配置。实车 HC-04 与 STM32 UART8 之间要单独配成 9600 8N1。BLE 使用 GATT，无需填写网页串口速率。UART7 与 X5 的通信仍用 115200。
- **遥控正常但地图没有更新**。在 X5 上[启动串口桥并检查建图状态](../docs/commands.zh.md)。电脑的静态服务只负责加载遥控界面，建图和文件保存由 X5 完成。

## Android App 连接实车

用 Android Studio 打开本目录，或用 JDK 17、Android SDK 34 和 Gradle Wrapper 构建。Windows 请执行 `gradlew.bat`。

```bash
./gradlew :app:testDebugUnitTest :app:assembleDebug
```

安装 `app/build/outputs/apk/debug/app-debug.apk`，按系统提示授权，选择与蓝牙模块匹配的 SPP 或 BLE 模式。模块的串口侧应与 STM32 的 UART8 一致，当前为 9600 8N1。

## 代码入口

- [界面与交互](app/src/main/assets/app_phone/src/app.js)负责摇杆采样、建图操作与状态显示。
- [通信适配与模拟设备](app/src/main/assets/app_phone/src/bridge.js)连接浏览器或 Android 原生层。
- [WebBridge.java](app/src/main/java/com/slamcar/btremote/bridge/WebBridge.java)连接 WebView 与[蓝牙实现](app/src/main/java/com/slamcar/btremote/link)。
- [单元测试](app/src/test/java/com/slamcar/btremote/link)覆盖 GATT 配置、分行和分片。

[建图命令和状态码](../docs/protocol.md) · [实车部署](../docs/setup.md)
