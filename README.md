# WordCard nRF52832 最小工程（MDK5）

基于 nRF5 SDK 17.1.1 的 nRF52832 + S112 最小 BLE 工程，使用 Keil MDK5（uVision5）/ ARMCC 5.06 编译。

## 已实现的功能

- 启动 S112 SoftDevice 7.2.0
- 配置 BLE 协议栈（1 个外设连接，MTU 247）
- 广播设备名 `WordCard`，可被 nRF Connect 等 App 扫描连接
- 连接/断开事件处理，断开后自动重新广播
- UART 日志输出（1000000 8N1，TX = P0.06）
- 1.54 寸 240×240 六色墨水屏驱动（IST7513，SPI，测试图案默认关闭）
- LED1 状态指示（PCA10040）：
  - 广播中：LED1 亮
  - 已连接：LED1 灭

## 目录结构

```
software/
├─ wordcard.uvprojx          Keil MDK5 工程
├─ wordcard.uvoptx           工程选项（已配置 J-Link 调试器）
├─ main.c                    应用入口
├─ epd.c / epd.h             1.54 寸六色墨水屏驱动
├─ flash_softdevice.bat      SoftDevice 强制全片擦除+烧录脚本
├─ config/
│  └─ sdk_config.h           SDK 配置（基于 ble_app_uart 示例配置裁剪）
├─ RTE/
│  └─ Device/nRF52832_xxAA/  启动文件与 system_nrf52.c（来自 nRF_DeviceFamilyPack 8.40.3）
└─ _build/                   编译输出（wordcard.hex / .axf / .map 等）
```

## 环境要求

- Keil MDK5（本工程使用 5.42，ARMCC 5.06 update 7）
- Nordic nRF_DeviceFamilyPack 8.40.3
- ARM CMSIS 5.6.0
- nRF5 SDK 17.1.1，默认路径：
  `D:\Nordic-semiconductor\nRF5_SDK_17.1.1_8173c8a`
- S112 SoftDevice 7.2.0：
  `components\softdevice\s112\hex\s112_nrf52_7.2.0_softdevice.hex`

工程内的 SDK 路径是相对路径：

```
..\..\..\Nordic-semiconductor\nRF5_SDK_17.1.1_8173c8a
```

如果 SDK 放在别的位置，需要在 Keil 的工程设置里更新 Include Paths、源文件路径和 SoftDevice 目标输出路径。

## 编译

1. 用 Keil uVision5 打开 `wordcard.uvprojx`。
2. 选择目标 `wordcard`。
3. `Project -> Build Target`（F7）。

编译输出在 `_build\`，其中 `wordcard.hex` 可直接用于下载。

## 下载与运行

1. 确认 J-Link 已连接开发板（SWD）。
2. 选择目标 `wordcard`，点击 `Flash -> Download`（F8）。

> 工程里的调试器设置沿用了参考工程：J-Link，序列号 `69512010`。  
> 如果换成其他 J-Link，打开 `Options for Target -> Debug -> Settings` 重新选择探针即可。

### 烧录 SoftDevice

SoftDevice 区域带保护，**不能使用普通的 `nRF52xxx` Flash 算法覆盖**。工程里的
`flash_s112_nrf52_7.2.0_softdevice` 目标已经改为使用 Nordic 专门提供的
`nRF52xxx SoftDevice Erase` 算法（`nrf52xxx_sde.flm`）。

1. 修改后需要先完全退出 Keil，再重新打开工程。
2. 选择目标 `flash_s112_nrf52_7.2.0_softdevice`。
3. 直接点击 `Flash -> Download`（不要 Build 这个目标）。
4. SoftDevice 烧录完成后，再切回 `wordcard` 目标下载应用。

如果 Keil 的 `Options for Target -> Utilities -> Settings` 里仍然显示普通的
`nRF52xxx` 算法，请手动改成：

- Programming Algorithm：`nRF52xxx SoftDevice Erase`，范围 `0x00000000 - 0x001FFFFF`
- 保留：`nRF52xxx UICR`，范围 `0x10001000 - 0x10000FFF`
- RAM for Algorithm：Start `0x20000000`，Size `0x2000`
- 勾选 `Erase Full Chip`、`Program`、`Verify`

#### 备用方法：J-Link 命令行强制全片擦除

如果 Keil 的 SoftDevice 目标仍然失败，直接双击工程根目录的：

```
flash_softdevice.bat
```

它会调用 J-Link Commander：

1. 对芯片执行真正的全片擦除（清掉 SoftDevice/MBR 保护）
2. 烧录 `s112_nrf52_7.2.0_softdevice.hex`
3. 复位运行

这个脚本会擦除整个芯片，所以执行完要再下载一次 `wordcard` 应用。

> 原因：`nrf52xxx.flm` 检测到芯片里已有 SoftDevice 时会拒绝擦写
> `0x00000000 - 0x00018FFF` 区域；应用目标从 `0x00019000` 开始，所以应用
> 下载正常。SoftDevice 目标必须换用 `nrf52xxx_sde.flm`，或者先做一次
> ERASEALL。

### 内存布局

工程已按 S112 7.2.0 的要求设置：

- 应用 Flash 起始地址：`0x00019000`
- 应用 RAM 起始地址：`0x200022C8`
- Flash 可用：`0x00019000 + 0x00067000`
- RAM 可用：`0x200022C8 + 0x0000DD38`

## UART 日志（串口）

日志已从 RTT 改为 UART 输出，配置在 `config/sdk_config.h`：

| 项目 | 值 |
|---|---|
| 芯片 TX | `P0.06` |
| 芯片 RX | `P0.08`（当前日志后端不使用 RX，预留给后续 UART 接收） |
| 波特率 | `1000000`（1 Mbaud） |
| 数据格式 | 8 数据位、无校验、1 停止位（8N1） |
| 流控 | 无 |

接线时注意：

- USB-UART 的 **RX** 接芯片 **P0.06（TX）**
- USB-UART 的 **TX** 接芯片 **P0.08（RX）**（当前只打印日志时可不接）
- GND 必须共地

用串口工具打开对应的 COM 口（本机实测为 `COM4`，1000000 8N1），复位开发板后可以看到：

```
<info> app: WordCard minimal example started.

<info> app: BLE stack enabled, application RAM starts at 0x200022C8.

<info> app: Advertising started as "WordCard".
```

用手机 nRF Connect 扫描，可以看到名为 `WordCard` 的设备。

> RTT 后端已关闭（`NRF_LOG_BACKEND_RTT_ENABLED 0`）。如果以后想同时保留
> RTT，把该宏改回 1 即可；工程里 RTT 源文件仍然保留。

## 墨水屏 EPD（1.54 寸 240×240 六色）

- 型号：OSPTEK EPD0154A10A3
- 驱动 IC：IST7513
- 接口：4-wire SPI，模式 0，2 MHz
- 分辨率：240×240，4 bit/pixel，帧缓存 28,800 字节
- 颜色：黑、白、黄、红、蓝、绿

### 接线

墨水屏底板 CN1（1×8，2.54 mm）接到 nRF52832 底板的 **P7**（2×5，2.54 mm）。
P7 原理图上的丝印是 `OLED1/LI3SD`，接 EPD 时不能同时插 OLED。

| EPD CN1 | 信号 | nRF52832 | P7 引脚 |
|---|---|---|---|
| 1 | BUSY | P0.22 | 8 |
| 2 | RST | P0.23 | 7 |
| 3 | DC | P0.24 | 6 |
| 4 | CS | P0.25 | 5 |
| 5 | CLK | P0.26 | 4 |
| 6 | SDA | P0.27 | 3 |
| 7 | VDD_3V3 | 3.3 V | 10 |
| 8 | GND | GND | 9 |

P7 的 1、2 脚不用。接线前先用万用表确认 P7 的 3.3 V 和 GND，避免接反。

### 启用测试图案

屏幕接好后，把 `epd.h` 里的：

```c
#define EPD_DEMO_ENABLE 0
```

改为：

```c
#define EPD_DEMO_ENABLE 1
```

重新编译、下载。复位后会先启动 BLE，然后刷新屏幕，显示 6 条颜色条
（黑/白/黄/红/蓝/绿）。六色全刷比较慢，通常需要十几秒；BUSY 超时设为 30 秒。

### 驱动接口

`epd.h` 提供：

```c
epd_init();                 // 初始化 GPIO/SPIM1 并发送 IST7513 初始化序列
epd_clear(color);           // 填充整个帧缓存
epd_set_pixel(x, y, color); // 写单个像素
epd_fill_rect(x, y, w, h, color);
epd_display();              // 发送帧缓存 + PON + DRF + POF
epd_test_pattern();         // 六色测试图案
epd_sleep();                // 深度睡眠
```

修改 `epd.c` 顶部可调整引脚、SPI 频率和 BUSY 超时；修改 `epd.h` 可调整
`EPD_ENABLE` / `EPD_DEMO_ENABLE`。

> 当前屏幕尚未连接到开发板，所以 `EPD_DEMO_ENABLE` 保持 0，固件不会在启动时
> 访问墨水屏。驱动代码已经编译验证；接好线后再改为 1 进行实际上屏测试。

## J-Link 驱动问题

如果 Keil 报错：

```
Error: Cannot load driver
'...\Keil_v5\ARM\Segger\JL2CM3.dll'
```

通常不是工程配置问题，而是 `JL2CM3.dll` 的依赖 `JLinkARM.dll` 不在
Windows 的 DLL 搜索路径中。当前机器已把下面目录加入用户 `PATH`：

```
C:\Users\zhusl\AppData\Local\Keil_v5\ARM\Segger
```

修改环境变量后需要**完全退出并重新打开 Keil**；必要时重启电脑。

也可以重新安装 J-Link 软件，并使用 J-Link 安装包里的
`JLinkDLLUpdater` 更新 Keil 的 J-Link 驱动。

## 常用修改位置

- 设备名 / 广播间隔 / LED：
  `main.c` 顶部的 `DEVICE_NAME`、`ADV_INTERVAL_MS`、`LED_STATUS`
- 串口日志 TX 引脚 / 波特率：
  `config/sdk_config.h` 中的 `NRF_LOG_BACKEND_UART_TX_PIN`、
  `NRF_LOG_BACKEND_UART_BAUDRATE`
- 墨水屏引脚 / SPI 频率 / BUSY 超时：
  `epd.c` 顶部的 `EPD_*_PIN`、`EPD_SPI_FREQUENCY`、`EPD_BUSY_TIMEOUT_MS`
- 墨水屏测试图案开关：
  `epd.h` 中的 `EPD_DEMO_ENABLE`
- BLE 连接数、MTU、GATT 表大小、日志开关：
  `config/sdk_config.h`
- 新增 SDK 源文件：
  在 Keil 中右键 Group -> `Add Existing Files`，并确认对应头文件目录已加入 Include Paths。

## 当前验证结果

- 编译：0 Error(s), 0 Warning(s)
- 程序大小（EPD 测试关闭）：Code ≈ 10.3 KB，RO-data ≈ 2.9 KB，RW-data 160 B，ZI-data ≈ 3.6 KB
- EPD 测试打开时：ZI-data ≈ 32.4 KB（含 28,800 字节帧缓存），仍在应用 RAM 范围内
- 已通过 J-Link 下载到开发板
- 串口日志已在 COM4（1000000 8N1）实测，启动日志共 168 字节，BLE 广播正常
- 墨水屏驱动已编译/链接验证；实际屏幕尚未接线测试
