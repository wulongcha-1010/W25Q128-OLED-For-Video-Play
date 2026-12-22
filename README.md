# W25Q128-OLED-For-Video-Play

> 基于 STM32F1 的外部 Flash OLED 视频播放项目。

## 快速开始

### 1. 烧录 STM32 固件

从 Release 页面下载并解压 `.zip` 压缩包，然后使用 ST-Link、USB-to-TTL 等烧录工具，将固件烧录到 STM32 开发板（当前使用 **STM32F1 系列**）。

### 2. 连接 USB-to-TTL 与开发板

将 USB-to-TTL 与 STM32 的 **UART 串口交叉连接**：

| USB-to-TTL | STM32 开发板 |
| --- | --- |
| TX | RX |
| RX | TX |
| GND | GND |

> [!IMPORTANT]
> 串口通信必须交叉连接：**发送端 TX 接接收端 RX，接收端 RX 接发送端 TX**，同时共地连接 `GND`。
>
> **不要连接 USB-to-TTL 的 VCC。**

### 3. 连接电脑并阅读工具说明

在 **STM32 保持正常供电**的情况下，将 USB-to-TTL 接入电脑。

打开解压目录中的 `Tools` 文件夹，并先阅读其中的使用说明，了解上传工具的工作方式。

### 4. 上传视频数据

打开终端，进入解压后的项目根目录，然后执行上传命令：

```bash
cd "D:\你的项目路径\W25Q128-OLED-For-Video-Play"

python Tools\upload_video.py upload --port COM3 --input "VideoData\badapple.c" --id 0001 --fps 13
```

请根据实际情况修改端口、文件路径和视频参数：

| 参数 | 说明 | 示例 |
| --- | --- | --- |
| `--port` | USB-to-TTL 对应的串口 | `COM3` |
| `--input` | 待上传的视频数据文件 | `VideoData\badapple.c` |
| `--id` | 视频编号，4 位十六进制 | `0001` |
| `--fps` | 视频播放帧率 | `13` |

Windows 用户可通过 **Win + X → 设备管理器 → 端口（COM 和 LPT）** 查看 USB-to-TTL 对应的端口。

> [!TIP]
> 可以上传多个视频，但需要为每个视频分配不同的 4 位十六进制 ID。

> [!IMPORTANT]
> 播放指定视频时，固件中的 `VIDEO_ID` 必须与上传时使用的 `--id` 保持一致。
>
> 在 `main.c` 中修改 `#define VIDEO_ID` 后，需要**重新编译并烧录固件**，新的视频编号才会生效。

### 5. 开始播放

上传完成后，终端出现以下提示即表示写入成功：

```text
W25Q128 Ready
```

随后 OLED 将自动播放并循环显示对应视频。

## 使用提示

- 上传失败时，优先检查串口是否交叉连接、开发板与 USB-to-TTL 是否共地，以及串口号是否正确。
- `--port` 应填写 USB-to-TTL 实际分配的端口，而不是 ST-Link 使用的端口。
- 上传工具的其他功能与详细操作，请查看 `Tools` 文件夹中的使用说明。
