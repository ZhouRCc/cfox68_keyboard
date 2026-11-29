# cfox68 自制键盘项目

## 项目简介

**cfox68** 是一个自制机械键盘项目，基于 **STM32F446** 主控，旨在提供定制化的键盘体验。此键盘包含 **68 个轴灯** 和 **6 个底灯**，所有灯效均使用 **WS2812B** RGB 灯带控制，支持动态光效。

### 硬件组成

- **主控芯片**: STM32F446
- **灯效**: 
  - 68 个轴灯
  - 6 个底灯
- **灯带类型**: WS2812B RGB LED

### 主要功能

- 自定义灯效：支持多种灯效模式，如呼吸灯等。
- 加入了一些我个人常用的按键，如复制粘贴，打开终端。
- 可通过固件升级进行进一步的功能优化。
- 如需更改按键，请在key_scan.cpp文件的keymaps数组中修改。
- fn+上/下/左/右/del为音量控制与，屏幕亮度控制

### 灯光控制说明

- fn+。键用于设置控制哪种类型的灯光，如底灯、轴灯等。
- fn+/键用于控制灯光颜色
- fn+space键用于控制灯光模式,只能更改轴灯模式
- fn+esc键用于开启或关闭灯光

### 在 VS Code 中编译和调试

用 VS Code 打开项目根目录，安装 STMicroelectronics 的 **STM32CubeIDE for Visual Studio Code** 扩展。工具链由 STM32Cube Bundles Manager 管理，本项目使用 GNU Arm GCC、CMake 和 Ninja。

1. 首次打开时，如果扩展提示设置项目，在左侧 **STM32Cube** 面板选择 **设置 STM32Cube 项目**，选择本项目、`STM32F446RCT6` 和 **GNU Arm GCC**。如果需要查看或安装工具包，在命令面板搜索 `STM32Cube: Open Project STM32Cube Bundles Manager`。
2. 在左侧 **CMake** 面板选择 `Debug` 配置预设，点击 **生成**。也可使用底部状态栏的 **生成**。Bootloader、应用 ELF 和 USB 升级用的 BIN 都在 `build/Debug/` 下。
3. 首次安装按下文用 SWD 写入两个 ELF。之后接好 ST-LINK，在 **运行和调试** 中选 `STM32Cube: Debug with ST-LINK`，按 **F5** 调试键盘应用。Windows 如未识别 ST-LINK，可从 **STM32Cube** 面板进入驱动安装入口。

### 通过 USB 更新固件

**首次安装**用 STM32CubeProgrammer 的 ST-LINK/SWD 模式依次写入 `build/Debug/cfox68-bootloader.elf` 和 `build/Debug/firewarm-keyboard.elf`。两个 ELF 自带地址，打开校验，只擦除文件涉及的扇区，两份都写好再复位。

| Flash 地址 | 用途 |
| --- | --- |
| `0x08000000–0x08007FFF` | Sector 0–1，USB DFU Bootloader |
| `0x08008000–0x0801FFFF` | Sector 2–4，键盘应用，最多 96 KiB |
| `0x08020000–0x0803FFFF` | Sector 5，灯效设置 |

**日常升级**把键盘接到电脑，长按 **Fn+U** 两秒，电脑会识别到 `cfox68 USB DFU`。在项目根目录运行下面的命令。Windows 上如能在设备管理器看到 DFU 设备，但 `dfu-util -l` 找不到它，请检查这个 DFU 设备的 WinUSB 驱动。

```powershell
dfu-util -l
dfu-util -d 0483:df11 -a 0 -s 0x08008000:leave -D build/Debug/firewarm-keyboard.bin
```

Bootloader 按包写入并回读校验，收到主机提交后重启。升级只操作应用扇区，灯效设置保留。若误进 DFU 且尚未擦除应用，按 **Esc** 即可回到键盘模式。键盘由 USB 供电时，拔插 USB 也可以。若擦除后掉电或传输中断，键盘会留在 DFU，此时重新运行升级命令。

### 后续优化计划

1. **键盘布局的优化**：增加更多自定义键位和功能按键支持。
2. **灯效控制优化**：增加更多灯光效果。
3. **功能升级**：加入控制音量等功能，并增加一个配件，上面带有foc电机与屏幕，来进行更好的控制

### 使用说明

1. 使用 USB 线连接键盘与电脑。
2. 可通过配件与屏幕来调整键盘按键（未来计划）。
3. 如果使用按下灯亮的模式，第一层必须所有按键都有意义

---

欢迎对项目提出建议或提供改进意见。
