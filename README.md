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
├─ wordcard.uvprojx          Keil MDK5 应用工程（Bank 0 @ 0x19000）
├─ wordcard.uvoptx           工程选项（已配置 J-Link 调试器）
├─ bootloader.uvprojx        Keil MDK5 Bootloader 工程（0x69000，含 UICR.BOOTADDR）
├─ main.c                    应用入口
├─ wc_ota.c / wc_ota.h       APP 内 OTA 接收（fstorage_sd 写 Bank 1）
├─ wc_ota_layout.h           应用与 Bootloader 共享的 Flash 布局 / 状态页 / CRC32
├─ bootloader/
│  └─ bootloader_main.c      裸机双 Bank 校验复制 Bootloader（无 BLE、无签名）
├─ epd_mono.c / epd_mono.h   1.54 寸 152×152 单色墨水屏驱动
├─ flash_softdevice.bat      SoftDevice 强制全片擦除+烧录脚本
├─ config/
│  └─ sdk_config.h           SDK 配置（基于 ble_app_uart 示例配置裁剪）
├─ RTE/
│  └─ Device/nRF52832_xxAA/  启动文件与 system_nrf52.c（来自 nRF_DeviceFamilyPack 8.40.3）
├─ _build/                   应用编译输出（wordcard.hex / .axf / .map / .bin）
└─ _build_bootloader/        Bootloader 编译输出（bootloader.hex / .axf / .map）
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

**生成 OTA 固件包**（APP 选择的 `wordcard.bin`）：

```powershell
python tools\build_fw.py
```

脚本会编译应用并调用 Keil `fromelf` 生成 `_build\wordcard.bin`，同时打印字节数与 CRC32。
也可以手动执行：

```powershell
& "C:\Users\zhusl\AppData\Local\Keil_v5\ARM\ARMC5\bin\fromelf.exe" --bin --output _build\wordcard.bin _build\wordcard.axf
```

Bootloader 使用 `bootloader.uvprojx`（目标名 `wordcard`，输出 `_build_bootloader\bootloader.hex`）：

```powershell
& "C:\Users\zhusl\AppData\Local\Keil_v5\UV4\UV4.exe" -r bootloader.uvprojx -t wordcard -j0
```

## 下载与运行

首次烧录（或 Bootloader 变更时）需要烧录 Bootloader 和当前应用各一次：

1. 确认 J-Link 已连接开发板（SWD）。
2. 在 J-Link Commander 中依次执行（或使用 Keil 分别下载两个工程）：
   ```
   loadfile _build_bootloader\bootloader.hex
   loadfile _build\wordcard.hex
   ```
3. Bootloader 的 hex 已包含 `UICR.BOOTADDR = 0x00069000`，复位后由 Bootloader
   启动 Bank 0 应用。之后的应用固件升级全部走 APP OTA，不需要再次烧录 Bootloader。
4. 如果 SoftDevice 被擦除，需要先按下一节重新烧录 S112。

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

这个脚本会擦除整个芯片，所以执行完要重新下载 `bootloader.hex` 和 `wordcard.hex`
（Bootloader hex 内含 `UICR.BOOTADDR`，两者缺一不可）。

> 原因：`nrf52xxx.flm` 检测到芯片里已有 SoftDevice 时会拒绝擦写
> `0x00000000 - 0x00018FFF` 区域；应用目标从 `0x00019000` 开始，所以应用
> 下载正常。SoftDevice 目标必须换用 `nrf52xxx_sde.flm`，或者先做一次
> ERASEALL。

### 内存布局（内部 Flash 双 Bank OTA）

nRF52832 内部 512 KB Flash 分区（SoftDevice 固定 100 KB）：

| 区域 | 起始地址 | 大小 | 说明 |
|---|---|---|---|
| MBR + S112 SoftDevice 7.2.0 | `0x00000000` | `0x19000` (100 KB) | 不随 OTA 改变 |
| Bank 0（当前运行应用） | `0x00019000` | `0x28000` (160 KB) | 应用始终链接到该地址 |
| Bank 1（OTA 暂存） | `0x00041000` | `0x28000` (160 KB) | APP 运行时通过 fstorage_sd 写入 |
| Bootloader | `0x00069000` | `0x16000` (88 KB 上限) | 裸机、无 BLE、实际约 2 KB |
| OTA 状态页 | `0x0007F000` | `0x1000` (4 KB) | `wc_ota_state_t`，含 magic/mode/size/crc/state_crc |
| UICR.BOOTADDR | `0x10001014` | 4 B | `0x00069000`（由 bootloader.hex 写入） |

Bootloader 每次复位检查状态页：若为 `PENDING` 且 Bank 1 的 CRC32 校验通过，
则逐页擦除并复制 Bank 1 到 Bank 0，再次校验后把状态写为 `ACTIVE` 并启动应用；
若复制/供电中断，Bank 1 仍保留，下次复位会重新复制。没有状态页（首次 J-Link
烧录）或状态无效时，只要 Bank 0 向量表合法就直接启动。无签名、无加密、无配对。

RAM（S112 7.2.0 + 应用链接配置）：

- 应用 RAM 起始地址：`0x20002548`（BLE 栈启用后实际值，链接器预留 `0x20002548 + 0x0000DAB8`）
- 应用 Flash 可用：`0x00019000 + 0x00028000`（160 KB，当前应用约 90 KB）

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

## 墨水屏 EPD（1.54 寸 152×152 黑白，当前使用）

- 型号：ZJYE154S08W0G11（屏 ZJY152152-0154EAA）
- 驱动 IC：SSD1680
- 接口：4-wire SPI，模式 0，2 MHz
- 分辨率：152×152，1 bit/pixel，帧缓存 2,888 字节
- 刷新：全刷、快刷模式 1/2、局部刷新

### 接线

新屏是 1×8 接口，**引脚顺序和旧六色屏不同，不能把旧线直接插上**。
请按模块上的丝印逐根接线；如果是裸 FPC，按下面第 1～8 脚顺序。

| 新屏引脚 | 信号 | nRF52832 | P7 引脚 |
|---|---|---|---|
| 1 | GND | GND | 9 |
| 2 | VCC | 3.3 V | 10 |
| 3 | SCL | P0.26 | 4 |
| 4 | SDA | P0.27 | 3 |
| 5 | RES# | P0.23 | 7 |
| 6 | DC | P0.24 | 6 |
| 7 | CS# | P0.25 | 5 |
| 8 | BUSY | P0.22 | 8 |

P7 的 1、2 脚不用。P7 丝印是 `OLED1/LI3SD`，接 EPD 时不能同时插 OLED。
接线前先用万用表确认 P7 的 3.3 V 和 GND，避免接反。

> 本屏实际扫描方向与逻辑坐标左右相反，`epd_mono.h` 中 `EPD_MONO_MIRROR_X`
> 默认设为 1，驱动写像素时会做 X 翻转校正。换屏或排线方向不同时可改为 0。

### 上电测试

`epd_mono.h` 中默认关闭启动测试：

```c
#define EPD_MONO_ENABLE         1
#define EPD_MONO_DEMO_ENABLE    0
#define EPD_MONO_TEST_MODE      0
```

需要复测时，把 `EPD_MONO_TEST_MODE` 改为 1（保持 `EPD_MONO_DEMO_ENABLE` 为 0），
重新编译下载。复位后会先启动 BLE 广播，然后自动执行一次测试：

1. 全刷：白色背景 + 黑色边框 + 左上角黑方块；
2. 进入局部刷新模式（屏幕会先清成白色）；
3. 局部刷新：右下角黑方块；
4. 局部刷新：16×16 黑白棋盘格；
5. 局部刷新：再次显示右下角黑方块，然后进入深度睡眠。

串口（TX P0.06，1000000 8N1）会打印每次刷新耗时。实测结果：

| 项目 | 实测耗时 |
|---|---|
| 全刷 | 1935 ms |
| 局部刷新 1/2/3 | 446 / 446 / 446 ms |

测试完成后图像保持，不会反复刷新。局部刷新目前每次都发送完整的
152×152 帧，耗时主要来自面板波形；后续做局部窗口时还能继续优化。

把 `EPD_MONO_DEMO_ENABLE` 改为 1、`EPD_MONO_TEST_MODE` 改为 0，
则只在启动时全刷一次静态图案；两个都改为 0 则不访问屏幕。

### 驱动接口

`epd_mono.h` 提供：

```c
epd_mono_init();                 // 初始化 GPIO/SPIM1，硬复位 + 软复位
epd_mono_clear(color);           // 填充整个帧缓存
epd_mono_set_pixel(x, y, color); // 写单个像素
epd_mono_fill_rect(x, y, w, h, color);
epd_mono_show_full();            // 全刷
epd_mono_show_fast1();           // 快刷模式 1
epd_mono_show_fast2();           // 快刷模式 2
epd_mono_prepare_partial();      // 进入局部刷新模式
epd_mono_show_partial();         // 整屏局部刷新当前帧
epd_mono_sleep();                // 深度睡眠
```

修改 `epd_mono.c` 顶部可调整引脚、SPI 频率和 BUSY 超时；修改 `epd_mono.h`
可调整测试/演示开关。旧六色驱动保留为 `epd_6color.c/h`，不参与当前编译。

## 词卡 UI（152×152 黑白）

词书数据来自外部 SPI Flash 上的 LittleFS（`book<id>.bin`）并通过 BLE 同步；不再使用
内置示例词书兜底。当设备中一本词书都没有（包括 APP 删除了全部词书）或建库失败时，
不再进入单词浏览，屏幕显示「暂无词书 / 请在APP下载词书」；上传新词书后自动恢复正常浏览。

- 固件 1.7.0 起只有单一浏览模式：取消背单词/刷词模式、熟悉度、艾宾浩斯遗忘曲线、
  完成页以及学习进度 BLE 同步/重置/标记熟悉等全部相关逻辑与旧进度存储。
- 右键（原 ✓，SW1）在 UI 中显示为右箭头 →，左键（原 ×，SW2）显示为左箭头 ←；
  浏览单词时屏幕左下角和右下角分别固定显示 ← 和 →（不再在揭晓时于下方中间显示单个箭头）。
- 顶部栏（1.7.1）：白底黑字，取消 WordCard 文本；左上角显示电池电量图标（当前固定 80%，
  由 `wc_battery.h` 的 `WC_BATTERY_LEVEL_PERCENT` 定义，正式硬件接入电量测量后替换），
  右上角显示当前词序/总词数（快进模式下隐藏，改在屏幕中间显示）。
- 音标字形：Latin 字体子集包含完整 IPA Extensions（U+0250–U+02AF）与 Spacing
  Modifier Letters（U+02B0–U+02FF），修复 `ɡ`（U+0261）等音标显示为方框的问题。
- 固件屏幕不显示按键指引文字，操作说明统一由 APP 设备页「使用说明」提供。
- EPD 刷新状态修复（1.6.2）：全刷前先复位控制器，避免多次局刷后的残留状态影响全刷；
  全刷（0xF4）会覆盖控制器中的快刷/局刷 LUT，全刷完成后重新加载快刷 LUT（不触发
  面板波形），并把当前帧同时写入 0x24/0x26 两个 RAM 平面；每次局刷完成后也把当前帧
  同步到 0x26 旧帧基准。避免进入/退出屏保全刷异常以及随后局刷使用失败 LUT 或错误
  旧帧基准导致的新旧单词残影。

### 按键与手势（单一浏览模式）

- **右键 SW1 / BUTTON1**：P0.13（原 ✓ 键）
- **左键 SW2 / BUTTON2**：P0.14（原 × 键）
- 不再使用双击手势。

| 操作 | 行为 |
|---|---|
| 短按右键 / 左键（显示单词+音标时） | 显示当前单词中文释义（左下角/右下角固定显示 ← / →） |
| 短按右键（已显示释义时） | 下一个单词 + 音标（首尾循环） |
| 短按左键（已显示释义时） | 上一个单词 + 音标（首尾循环） |
| 单独长按右键 3 秒 | 进入快进模式，屏幕中间显示 `当前/总数`，保持按住递增 |
| 单独长按左键 3 秒 | 进入快退模式，屏幕中间显示 `当前/总数`，保持按住递减 |
| 松开长按按键 | 立即跳转到屏幕显示的对应单词并显示单词 + 音标 |
| 同时长按左键+右键 3 秒 | 立即进入屏保（两键按下时间差 < 0.3 秒，每次按住只触发一次） |

快进/快退速度按词书总词数自适应（约 20 秒可遍历全本，最低 5 词/秒，最高 300 词/秒）；
快进预览位置不是浏览进度，浏览进度以松开后实际显示的单词为准。

### 浏览进度掉电保存

- 浏览进度只保存在设备本地（LittleFS `browse.bin`），不通过 BLE 与 APP 同步。
- 写入 Flash 的条件（RAM 中实时记录当前实际显示的单词序号）：
  1. 当前单词与上次掉电保存位置相差达到 200 个单词（`>= 200`）时立即保存；
  2. 相差不足 200 个单词，但 RAM 位置与已保存位置不同，且距上次保存超过 4 小时时保存一次。
- 快进/快退预览期间的快速变化不触发保存；松开按键实际显示目标单词后才检查保存。
- 启动时从 `browse.bin` 恢复上次保存的单词位置并显示单词+音标；旧版 `progress.bin`
  （熟悉位图/模式/学习进度）会在启动时清理移除。

### 屏保

- 场景 1：无操作超时自动进入屏保。开关和超时时间由 APP 通过 BLE 配置，
  默认开启、120 秒；保存在 `settings.bin`。
- 场景 2：同时按住左键+右键 3 秒立即进入；APP 也可通过命令 `06` 立即进入。
- 屏保显示 `WordCard / 休息一下`（默认屏保图片不再包含按键提示文字；固件界面上的所有按键操作指引均已移除，操作说明统一放在 APP「使用说明」页面）。
- 屏保中按任意键唤醒；唤醒的那次按键只用于退出，不会翻词或显示释义。

### 实现

- `wc_app.c`：单一浏览状态机（释义揭晓/左右循环翻词/快进快退/浏览进度保存/屏保）
- `wc_ui.c`：152×152 布局、顶部电量图标/白底顶栏、左下/右下固定箭头、快进进度页、无词书提示页和屏保页
- `wc_battery.h`：电池电量占位常量（固定 80%，供 UI 图标与 BLE 标准电池服务共用）
- `wc_font.c`：UTF-8 位图字体渲染；中文按字面中心对齐
- `wc_button.c`：10 ms app_timer 扫描；左右键长按 3 s 发出 LONG/LONG_END，双键长按 3 s
- `wc_store.c`：浏览位置和屏保设置持久化（已移除熟悉位图/模式学习进度存储）
- 启动时进入局部刷新模式，之后每次刷新约 446 ms

## 墨水屏 EPD（1.54 寸 240×240 六色，已停用）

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

旧驱动已从 Keil 工程移除。若只是查看历史参数，代码在 `epd_6color.c/h`；
要重新编译需手动把 `epd_6color.c` 加回工程，并在 `main.c` 中调用。

### 驱动接口

`epd_6color.h` 提供（已归档，不参与编译）：

```c
epd_init();                 // 初始化 GPIO/SPIM1 并发送 IST7513 初始化序列
epd_clear(color);           // 填充整个帧缓存
epd_set_pixel(x, y, color); // 写单个像素
epd_fill_rect(x, y, w, h, color);
epd_display();              // 发送帧缓存 + PON + DRF + POF
epd_test_pattern();         // 六色测试图案
epd_sleep();                // 深度睡眠
```

修改 `epd_6color.c` 顶部可调整引脚、SPI 频率和 BUSY 超时；修改
`epd_6color.h` 可调整 `EPD_ENABLE` / `EPD_DEMO_ENABLE`。

> 六色屏实测全刷约 27.7 秒，局部刷新无效，因此已换成当前的黑白屏。

## 外部 Flash 与 LittleFS

- 芯片：Winbond W25Q16，2 MB（JEDEC `0xEF4015`）
- 接线：SCK `P0.03`，MOSI `P0.02`，MISO `P0.28`，CS `P0.29`（F_CS）
- SD 卡与 Flash 共用 SPI 总线，`P0.12`（SD_CS）保持高电平
- LittleFS 2.11 已放入 `third_party/littlefs/`，使用 SPIM0、8 MHz
- 持久化文件：`browse.bin`（浏览位置，1.7.0 起替代旧 `progress.bin`，写入后临时文件重命名，
  掉电时优先读取旧文件）、`settings.bin`（屏保开关/超时）、`screen.bin`（自定义屏保图片）；
  旧版 `progress.bin`/`progress.tmp` 启动时清理
- 第一次启动会自动格式化 2 MB 分区，之后直接挂载
- 为 LittleFS 把堆调到 8 KB、栈调到 4 KB
- LittleFS 的 `LFS_DEBUG/WARN/ERROR/ASSERT` 已在工程里关闭；ARMCC 默认会把这些
  输出走到 semihosting `printf`，没有调试器时会直接 HardFault
- **低频时钟注意事项**：实测 W25Q16 的 SPI 读写/擦除会干扰板载 32.768 kHz 外部晶振
  （LFXO），导致 BLE 连接事件时间基准偏移，Flash 操作后通知延迟可达数百毫秒到数秒，
  超过 5 秒监督超时还会断连。因此 `config/sdk_config.h` 改用 SoftDevice 内部 RC 低频时钟：
  `NRF_SDH_CLOCK_LF_SRC 0`、`RC_CTIV 16`、`RC_TEMP_CTIV 2`、`ACCURACY 1`（500 ppm，
  SoftDevice 每 4 秒自动校准）。改用 LFRC 后，Flash 写入后 BLE 响应延迟稳定在 30 ms 内。
  若后续改回外部晶振，需要先修正硬件（远离 `P0.02/P0.03` 的 SPI 走线、晶振包地与负载电容等），
  或改用 `NRF_SDH_CLOCK_LF_SRC 2`（SYNTH，功耗更高）

## BLE 自定义服务

设备名仍为 `WordCard`，自定义服务 UUID：

`41430001-6F57-2E9B-4F1A-7C3B00005D9E`

| 特征 | UUID | 属性 | 用途 |
|---|---|---|---|
| Command | `41430002-...` | Write | 接收命令 |
| Response | `41430003-...` | Notify | 命令响应 |
| Progress | `41430004-...` | Read/Notify | 设备状态（仅屏保/屏保开关标志，不含学习进度） |
| Info | `41430005-...` | Read | 设备摘要（词数、Flash KB） |
| Data | `41430006-...` | Write / Write no response | 词书、屏保图片、OTA 固件流式字节 |

标准电池服务（1.7.1 新增，独立于自定义服务）：

| 服务/特征 | UUID | 属性 | 用途 |
|---|---|---|---|
| Battery Service | `0x180F` | Primary Service | 标准蓝牙电池服务 |
| Battery Level | `0x2A19` | Read | 1 字节电量百分比，当前固定 `80`（0x50）；实际电量测量在正式硬件上实现 |

命令格式（写入 Command）：

| 命令 | 参数 | 响应 |
|---|---|---|
| `01` GET_INFO | 无 | `81 00` + Info（协议版本 3） |
| `02` GET_PROGRESS | 无 | `82 00` + Progress（协议版本 3 状态标志） |
| `06` ENTER_SCREENSAVER | 无 | `86 00` |
| `07` GET_SCREENSAVER | 无 | `87 00` + 开启/超时低/高 |
| `08` SET_SCREENSAVER | 开启、超时低/高 | `88 00` 或 `88 01` |
| `10` BEGIN_UPLOAD | 总长度 u32 低..高（5 字节；兼容旧 3 字节 u16；检查容量并分配空闲书 ID） | `90 00` 或 `90 01` |
| `11` END_UPLOAD | 无 | `91 00` 或 `91 01` |
| `12` ABORT_UPLOAD | 无 | `92 00` |
| `13` LIST_BOOKS | offset 低/高（可省略=0） | `93 00` + total 低/高 + offset 低/高 + n + n×(id 低/高、词数低/高)，每页最多 3 条 |
| `15` DELETE_BOOK | 书 ID 低/高 | `95 00` 或 `95 01` |
| `16` GET_BOOK_TITLE | 书 ID 低/高、offset | `96 00` + 总长度 + offset + 最多 16 字节标题分片；不存在返回 `96 01` |
| `17` GET_STORAGE | 无 | `97 00` + total/used/free 各 u32 LE（free 为预留 LittleFS 3 块后的安全可写字节） |
| `19` GET_BOOK_META | 书 ID 低/高、field（1=UID，2=image_url）、offset 低/高（共 6 字节） | `99 00` + 总长度 u16 LE + offset u16 LE + 最多 14 字节 UTF-8 分片；旧格式书该字段为空串返回总长度 0；书不存在返回 `99 01` |
| `18` GET_FW_VERSION | 无 | `98 00` + major、minor、patch + 最大 OTA 字节数 u32 LE（响应 9 字节） |
| `20` SS_IMAGE_BEGIN | 长度低/高（2888） | `A0 00` 或 `A0 01` |
| `21` SS_IMAGE_END | 无 | `A1 00` 或 `A1 01` |
| `22` SS_IMAGE_DELETE | 无 | `A2 00` 或 `A2 01` |
| `26` MEDIA_ABORT | 无 | `A6 00` |
| `30` OTA_BEGIN | 固件长度 u32 LE、CRC32 u32 LE（共 9 字节；校验 64..163840 字节并擦除 Bank 1 所需页） | `B0 00` 或 `B0 01` |
| `31` OTA_END | 无（校验收到的长度/CRC32/向量表，写入 PENDING 状态页） | `B1 00` 或 `B1 01`；成功后约 600 ms 自动复位 |
| `32` OTA_ABORT | 无 | `B2 00` |

`03` SET_FAMILIAR、`04` RESET_PROGRESS、`05` 模式切换均已移除（1.7.0 起无学习进度/熟悉度/模式）。
`7F` 为测试调试命令（无响应，仅在固件日志打印 `DBG:` 行，供 ESP32 测试主机使用）。

词书不再固定 4 个槽位，而是以 LittleFS 文件 `book<id>.bin` 动态存储（id 0..65534，
优先复用最小空闲 id），**词书数量不设硬编码上限，只由文件系统剩余容量决定**。
`BEGIN_UPLOAD(total)` 时固件会先检查 LittleFS 安全剩余容量，不足直接返回 `90 01`；
`GET_STORAGE(0x17)` 可获取文件系统 total/used/free 字节数（u32 小端，free 已预留
LittleFS 内部 3 个块），APP 下载前先查询容量判断是否足够，固件接收时再 double check。

`LIST_BOOKS(offset)` 分页返回：
`93 00, total_lo, total_hi, offset_lo, offset_hi, n, n × (id_lo, id_hi, word_count_lo, word_count_hi)`，
每页最多 3 本（响应不超过 20 字节）；APP 按 offset 翻页直到取完。
`GET_BOOK_TITLE(id, offset)`、`GET_BOOK_META(id, field, offset)` 和 `DELETE_BOOK(id)`
均使用 16 位书 ID。删除前者先通过分页列表获取所有书 ID，删除后重建词书索引；所有已存词书
默认合并参与学习。`GET_BOOK_META` 用于按 offset 分片读取 WCB v3 词书的唯一 UID 字符串
（field=1，最长 63 字节）和封面图片 URL 字符串（field=2，最长 255 字节）；旧版 WCB v1/v2
词书仍可正常加载学习，但读取这两个字段会返回空串（总长度 0）。

词书下载流程：`GET_STORAGE` 容量检查 → `BEGIN_UPLOAD(u32 total)` → 通过 Data 特征发送原始包
（MTU 协商后每包最多 240 字节，write with response，40 ms 间隔）→ `END_UPLOAD`。
固件把 Data 数据经 RAM 环形缓冲流式写入 LittleFS 临时文件，`END_UPLOAD` 时按 WCB 格式
流式校验并重命名成 `book<id>.bin`，不再把整本书缓存在 RAM，也不再限制单本 32 词 / 256 字形 / 16KB。
运行时单词按需从各词书文件流式读取；字形建立轻量码点索引（2048 项）并按需从 Flash 读取点阵。
当前 RAM 索引支持的上限：总词数 8192、不同字形数 2048；单词/音标/释义字段分别限制为
63/63/255 字节（UTF-8，超出由 APP 截断）。超出时拒绝上传并保留原词书。
上传或删除词书后若当前浏览位置超出新词书总数则回到第 1 个单词。

Flash 容量按 JEDEC ID 自动识别：W25Q16 为 2 MB（512 块），W25Q128 为 16 MB（4096 块），
文件系统容量查询和下载检查均基于实际检测到的容量。

### OTA 固件升级（APP-only，无签名）

升级由当前运行的应用直接通过现有 BLE 服务接收，无需专门的 DFU 广播或密钥：

1. APP 选择 `_build\wordcard.bin`（应用 `.bin`，不含 SoftDevice 起始偏移，最大 160 KB），
   计算标准 CRC-32。
2. `OTA_BEGIN(size, crc)`：固件检查无词书/屏保/OTA 传输冲突，擦除 Bank 1 中
   `ceil(size / 4096)` 个页后返回 `B0 00`。擦除通过 SoftDevice fstorage API
   同步完成（BLE 中断仍由协议栈处理）。
3. APP 通过 Data 特征发送固件字节（write with response，每包最多 240 字节，40 ms 间隔）。
   固件写入 1 KB 环形缓冲，主循环以 256 字节对齐块写入 Bank 1 并增量计算 CRC32；
   每 4 KB 在串口日志打印进度。
4. `OTA_END`：刷完剩余缓冲，核对长度、CRC32，并检查 Bank 1 镜像向量表
   （初始 SP 位于 `0x20000000..0x20010000` 且 4 字节对齐，复位向量落在 Bank 0 地址范围）。
   通过后把 `wc_ota_state_t`（mode=`PENDING`）写入 `0x7F000` 状态页，返回 `B1 00`，
   600 ms 后复位进入 Bootloader。
5. Bootloader 校验 Bank 1 CRC32，复制到 Bank 0 并再次校验，写状态页 `ACTIVE` 后
   跳转 SoftDevice 启动新应用；APP 自动重连并读取 `GET_FW_VERSION` 确认新版本。
6. 任一步失败、CRC 不符、APP 断开或断电：应用立即放弃本次上传（`B2` / 断连中止），
   Bank 0 旧应用保持不变；仅当 `OTA_END` 成功写入状态页后才会复位。Bootloader
   复制过程中断电时 Bank 1 仍完整，下次复位会重新复制。

包格式 `WCB1`：

```text
4B  magic "WCB1"
2B  version = 1 / 2 / 3
2B  word_count
2B  glyph_count
2B  reserved
    [version >= 2] title\0                      UTF-8，固件最多保存 48 字节
    [version >= 3] uid\0                        UTF-8 唯一 UID，最长 63 字节
    [version >= 3] image_url\0                  封面图片 URL，最长 255 字节
    word_count × (word\0 phonetic\0 meaning\0)   UTF-8
    glyph_count × (u32 codepoint, u8 w, u8 h, u8 advance, u8 reserved,
                   bitmap rows, MSB-first, padded to byte)
```

version 1 旧格式继续兼容（无标题）；version 2 增加词书标题；version 3 增加唯一 UID 与
封面图片 URL（字段缺失/旧格式时 `GET_BOOK_META` 返回空串）。合并后的内部词包仍使用
version 1。`GET_BOOK_TITLE` 返回标题分片，`GET_BOOK_META` 返回 UID / image_url 分片，
APP 按 offset 依次请求并拼接 UTF-8 字符串。
墨水屏已取消“每 10 次局部刷新自动全刷”的周期性机制：仅在**进入屏保**和**退出屏保**时
执行一次全刷（约 1.9 秒，1.6.2 起含控制器复位与快刷 LUT/旧帧基准恢复），浏览过程中的
翻词、揭晓释义、快进/快退更新均使用局部刷新。

### 屏保图片

- 默认屏保图片固化在固件中（`wc_screensaver_default.c`，2888 字节 152×152 单色位图）。
- 用户自定义图片保存在 LittleFS 的 `screen.bin`（同样是 2888 字节）：通过
  `20` → Data 特征流式发送 2888 字节 → `21` 保存（覆盖旧图）；`22` 删除后自动
  恢复显示固化默认图片。进入屏保时若存在自定义图片则显示自定义图片，否则显示默认图片。
- 位图格式：152×152，行优先（每行 19 字节，MSB 在左），**bit1 = 黑、bit0 = 白**，
  逻辑坐标左上角为 (0,0)。固件写屏时会按 `EPD_MONO_MIRROR_X` 处理镜像。
- 进入/退出屏保时各执行一次全刷（约 1935 ms），其余更新为局部刷新。

APP 需为释义中出现的汉字生成 16×16 点阵；英文/音标仍使用固件内置 Latin 字体。

Progress 负载 2 字节（协议版本 3，仅状态）：`[version=3, flags]`，flags bit0=屏保中，
bit1=自动屏保开启；不含词数、当前词序、模式、熟悉数等学习进度。`GET_PROGRESS` 返回
`82 00` 并通过 Progress 通知发送上述 2 字节；屏保进入/退出或屏保配置变化时也会主动通知。
Info 负载 5 字节（协议版本 3，仅设备信息）：`[version=3, word_count u16 LE, flash_kb u16 LE]`。
浏览进度不通过 BLE 同步；旧版 `progress.bin`（WCP1 熟悉位图/模式）不再读取并在启动时清理。
标准电池服务 `0x180F` / Battery Level `0x2A19` 提供只读 1 字节电量值，当前固定 80%（0x50），
APP 连接后从该特征读取并在设备页左上角显示电池图标与百分比。

使用前先订阅 Response 和 Progress 的通知。手机 nRF Connect / APP 已验证服务发现、
Progress 状态通知、GET_INFO、屏保控制、词书管理与 OTA；Windows BLE 客户端在服务发现阶段
会超时，测试以手机为准。APP 连接期间保持屏幕常亮并请求高优先级连接，以避免
手机休眠导致 `GATT CONN LMP TIMEOUT`。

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
  `epd_mono.c` 顶部的 `EPD_MONO_*_PIN`、`EPD_MONO_SPI_FREQUENCY`、`EPD_MONO_BUSY_TIMEOUT_MS`
- 墨水屏测试图案开关：
  `epd_mono.h` 中的 `EPD_MONO_TEST_MODE` / `EPD_MONO_DEMO_ENABLE`
- BLE 连接数、MTU、GATT 表大小、日志开关：
  `config/sdk_config.h`
- 新增 SDK 源文件：
  在 Keil 中右键 Group -> `Add Existing Files`，并确认对应头文件目录已加入 Include Paths。

## 当前验证结果

- 编译：0 Error(s), 0 Warning(s)
- 当前词卡 UI + LittleFS + BLE + OTA 固件：Code = 55,824 B，RO-data = 35,024 B，
  RW-data = 516 B，ZI-data = 51,572 B（应用 RAM 起点 0x20002548，剩余约 3.9 KB）
- Bootloader：Code = 1,496 B，RO-data = 544 B，RW-data = 8 B，ZI-data = 1,028 B，
  位于 `0x69000`，hex 已写入 `UICR.BOOTADDR = 0x69000`
- 双 Bank Bootloader 自动化验证：J-Link 将 90,980 字节应用镜像写入 Bank 1 并写
  `PENDING` 状态页后复位，Bootloader 校验 CRC32（`0x6BD0BF89`）、复制到 Bank 0、
  更新状态页为 `ACTIVE` 并成功启动应用（串口输出 `firmware 1.4.0`）
- OTA 端到端自动化验证（ESP32-S3 BLE 主机）：`GET_FW_VERSION` 返回 `1.4.0`、
  max=163840；`OTA_BEGIN(90980, 0x6BD0BF89)` 擦除 23 页约 0.7 s；Data 特征按
  240 字节 / 40 ms 流式上传全部 90,980 字节约 33.4 s；`OTA_END` 校验通过并返回
  `B1 00`，600 ms 后复位；Bootloader 复制 + 校验 Bank 0 后启动应用，状态页为
  `ACTIVE`（size=0x16364, crc=0x6BD0BF89）；主机自动重连并再次收到 9 字节固件版本
  响应，应用读取/合并词书与进度均保持正常
- 流式大词书验证：上传 29918 字节（1000 词 / 50 字形，超过旧 16KB/32 词限制）成功，
  校验+重命名+重建索引共约 317 ms；`GET_INFO` 返回词数 1000（版本 2 格式），
  UI 显示 `STUDY word 1/1000`，按需读词/字形渲染正常；历史 10 本旧词书流式合并为 80 词
- 默认屏保图片固化显示、自定义图片上传/保存/覆盖、删除自定义后回退默认图片已完成自动化验证
- 屏幕刷新策略：进入屏保、退出屏保全刷（约 1935 ms），其余局部刷新；已取消周期性自动全刷
- 备忘录功能已移除，旧 memo 文件会在启动时清理
- WCB 版本 2 标题与 `GET_BOOK_TITLE` 分片查询已验证：1227 字节带标题词书上传成功，
  33 字节标题按 16+16+1 三片返回
- 黑白屏驱动实测：全刷 1935 ms，局部刷新 446 ms；左右镜像已通过
  `EPD_MONO_MIRROR_X` 修正
- 双按键交互已在实屏验证：短按 ✓/×、长按 ✓ 标熟、长按 × 3 秒切模式、
  双键 3 秒进屏保、任意键唤醒
- 屏保自动超时、APP 立即进屏保、屏保开关/超时配置均已验证；保存耗时约 18–222 ms
- 刷词模式直接显示中文释义；“下一词/上一词/休息一下”的“一”已按字面居中
- BLE 词书上传已验证：8 个词、23 个中文字形、1193 字节；多本词书上传后自动合并为总词书
- 动态词书管理已验证：删除全部旧词书后连续上传 5 本成功（无 4 槽限制），分页列表
  正确返回总数/每页 3 条；删除 book1 后再次上传复用 book1；`GET_STORAGE` 返回
  total=2097152、used/free 动态变化
- 删除或上传后自动重建合并词书并重置学习进度
- 切换 LFRC 后，SPI Flash 读写/擦除后的 BLE 通知延迟由数秒降至约 15–50 ms，
  上传 END、删除响应及进度通知不再断连
- W25Q16 2 MB 识别正常，LittleFS 首次格式化及后续挂载正常
- 掉电恢复已验证：进度和屏保设置都能恢复
- BLE 自定义服务和 5 个特征已在手机 nRF Connect 中发现；Progress 通知、
  GET_INFO、GET/SET_SCREENSAVER、ENTER_SCREENSAVER、上传和动态词书管理命令正常
- 旧六色屏实测：全刷约 27.7 秒，局部刷新无效（与全刷同时间），已停用
