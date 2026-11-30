# cfox68 网页升级工具

在 VS Code 打开项目根目录，在终端启动本地静态服务器（Python 3）。

```sh
python -m http.server 8000 --bind 127.0.0.1 --directory web
```

Windows 安装了 Python Launcher 时也可把 `python` 换成 `py -3`，Ubuntu 通常用 `python3`。用桌面 Chrome 或 Edge 打开 <http://localhost:8000>。部署到其他主机时，静态托管整个 `web/` 目录并启用 HTTPS 即可。页面在本机读取固件，无需构建前端或安装 CubeProgrammer。

1. 首次使用时，通过 ST-LINK 安装本项目的 Bootloader 和键盘应用。后续升级只需键盘 USB 数据线。
2. 长按 **Fn+U** 两秒。点击 **连接 DFU 设备**，在浏览器中选择 **cfox68 USB DFU**。如果 Windows 能看到设备但浏览器打不开，检查这个 DFU 设备的 WinUSB 驱动，并关闭占用它的升级工具。
3. 选择 `build/Debug/firewarm-keyboard.bin` 或 `build/Release/firewarm-keyboard.bin`。使用对应键盘的可信固件。网页检查文件大小和启动向量，BIN 格式本身没有型号签名。
4. 点击 **擦除并写入固件**。页面依次显示擦除、写入、回读校验、提交并重启，每一阶段单独显示进度。成功后键盘重新进入正常模式。

误入升级模式时，开始擦除前按 **Esc** 即可退出。传输中断后，若板子仍在 DFU，重新连接并从头写入。日志保存在当前页面，展开 **升级日志** 可导出为 `.log`。

长按后 Fn 和 U 的轴灯可能保留切换前的颜色。网页连接时会读取真实 DFU 状态，显示“已确认 DFU 模式”就表示 Bootloader 已应答。Windows 10/11 会根据 Bootloader 1.01 的 USB 描述符自动加载 WinUSB。用旧版时，如果设备管理器里有 `cfox68 USB DFU` 但浏览器列表为空，并且设备没有驱动，可用 ST-LINK 更新 Bootloader。网页里的应用 BIN 只更新键盘应用。

## 后续增加改键

`dfu.mjs` 管理 Bootloader 的 WebUSB 会话，只操作地址从 `0x08008000` 开始的应用分区。`keymap.mjs` 预留正常键盘模式的能力标志 `supported`，以及异步方法 `readLayer(layer)` 和 `writeLayer(layer, keys)`。层号从 0 开始，每层按矩阵行列排列（5 行 × 15 列）。后续可在应用固件增加独立的厂商自定义 HID 接口，并在此模块接入；标准 Boot Keyboard 接口继续供 BIOS 使用。当前版本仍通过固件的 `keymaps` 修改键位。

使用 Node.js 运行 DFU 协议回归测试：

```sh
node --test web/test/dfu.test.mjs
```
