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

## 正常模式下改键

1. 升级带有改键功能的应用 BIN，恢复正常打字模式。点击页面右上角 **键位设置**，也可直接打开 <http://localhost:8000/keys.html>。
2. 点击 **连接键盘**，选择基础层或 Fn 层，再点击对应的实体键。例如主键选 **T**，同时勾选 **左 Ctrl** 和 **左 Alt**，即可一键发送 Ctrl + Alt + T。
3. **仅应用到 RAM** 可立即试键。**保存到键盘** 同时应用两层并校验 Flash。**载入出厂键位** 先填入编辑器，再由你决定应用或保存。普通键、音量、亮度、灯效、Fn 和自定义功能均可映射。
4. 日常 DFU 或仅烧录应用 ELF 会保留配置。建议首次实板验证时先临时改一个键，测试按下和松开，再保存、重启，并在 BIOS 或双系统启动菜单确认方向键与 Enter。

旧版应用每次保存灯效都会擦除 Sector 5。如果降级回旧版并调灯，旧版会清掉新格式的键位记录。

`keymap.mjs` 通过 WebHID 在接口 2 上交换 40 字节的 Feature Report（Usage Page `0xFF68`，Usage 1，无报告 ID）。每行传输 15 组“键值 + 修饰位”。两层的十行全部到齐才允许提交，网页收到固件确认后显示保存成功。USB 升级继续使用 `dfu.mjs`。

在项目根目录运行网页协议回归测试：

```sh
node --test web/test/dfu.test.mjs web/test/keymap.test.mjs
```
