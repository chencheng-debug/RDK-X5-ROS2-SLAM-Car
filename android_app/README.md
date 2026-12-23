# SlamCar · Android 蓝牙遥控器

Android 原生层负责设备扫描、连接与收发，WebView 显示驾驶、建图、连接和原始数据页面。界面代码也能在电脑浏览器中运行。

## 不接小车体验界面

在本目录执行以下命令。Windows 可以用 `py -3` 替换 `python3`。

```bash
python3 -m http.server 8765 --bind 127.0.0.1 --directory app/src/main/assets/app_phone
```

打开 [模拟驾驶](http://127.0.0.1:8765/?transport=mock&connected=1) 或 [模拟建图](http://127.0.0.1:8765/?transport=mock&connected=1&tab=slamPage)。拖动摇杆观察速度，切换到建图页尝试开始、暂停、继续和保存。用 Ctrl+C 停止预览。

`transport=mock` 使用浏览器内的模拟设备，`connected=1` 自动连接该设备。模拟点数与速度只用于界面演示，不会驱动电机或生成地图。

## 连接实车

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
