#!/usr/bin/env python3
"""Upload raw OLED frames to the W25Q128 video player over USART1."""

import argparse
import re
import sys
import time
from pathlib import Path


BAUD = 460800
FRAME_BYTES = 1024
PACKET_BYTES = 128
FLASH_BYTES = 16 * 1024 * 1024
DATA_BYTES = FLASH_BYTES - 8192

RESP_READY = 0xA1
RESP_PACKET_OK = 0xA2
RESP_COMPLETE = 0xA3

ERRORS = {
    0xE1: "固件拒绝了命令头（文件不完整或固件版本不匹配）",
    0xE2: "串口数据包超时或长度错误",
    0xE3: "W25Q128 空间不足，或 f/时长/帧数超出协议范围",
    0xE4: "W25Q128 读写错误",
    0xE5: "数据包 CRC 校验失败",
    0xE6: "目录写入或回读校验失败",
}


def crc16(data):
    crc = 0xFFFF
    for value in data:
        crc ^= value << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


def parse_video_id(text):
    try:
        value = int(text, 16)
    except ValueError as exc:
        raise argparse.ArgumentTypeError("视频码必须是 0000～FFFF 的十六进制数") from exc
    if not 0 <= value <= 0xFFFF:
        raise argparse.ArgumentTypeError("视频码必须是 0000～FFFF 的四位十六进制数")
    return value


def load_video(path):
    path = Path(path)
    if not path.is_file():
        raise ValueError(f"找不到视频数据文件：{path}")
    if path.suffix.lower() in (".c", ".h"):
        # GIFData files generated for this project use 0xNN byte initializers.
        text = path.read_text(encoding="utf-8", errors="ignore")
        matches = re.findall(r"0x([0-9A-Fa-f]{2})(?![0-9A-Fa-f])", text)
        data = bytes(int(value, 16) for value in matches)
        source = f"{path.name} 中的 0xNN 字节"
    else:
        data = path.read_bytes()
        source = str(path)
    if not data:
        raise ValueError(f"{source} 中没有视频字节")
    if len(data) % FRAME_BYTES:
        raise ValueError(
            f"数据量 {len(data)} 不是 1024 的整数倍；128×64 单色帧每帧必须正好是 1024 字节"
        )
    return data


def make_header(command, video_id=0, fps=0, frames=0, size=0):
    header = bytearray(20)
    header[0:4] = b"W25V"
    header[4] = 1
    header[5] = command
    header[6] = fps
    header[7] = 0
    header[8:10] = video_id.to_bytes(2, "big")
    header[10:14] = frames.to_bytes(4, "big")
    header[14:18] = size.to_bytes(4, "big")
    header[18:20] = crc16(header[:18]).to_bytes(2, "big")
    return bytes(header)


def wait_for_prompt(port, timeout):
    deadline = time.monotonic() + timeout
    received = bytearray()
    while time.monotonic() < deadline:
        chunk = port.read(256)
        if chunk:
            received.extend(chunk)
            if b"W25READY\r\n" in received:
                return
    raise TimeoutError(
        "没有等到启动提示。请确认串口没有选错，然后在运行脚本后按一下 STM32 复位键"
    )


def read_response(port, timeout=5.0):
    port.timeout = timeout
    value = port.read(1)
    if not value:
        raise TimeoutError("等待 STM32 应答超时")
    response = value[0]
    if response >= 0xE0:
        detail = ERRORS.get(response, "未知错误")
        raise RuntimeError(f"{detail}（错误码 0x{response:02X}）")
    return response


def upload(port, data, video_id, fps):
    frames = len(data) // FRAME_BYTES
    if len(data) > DATA_BYTES:
        raise ValueError(
            f"视频需要 {len(data) / 1048576:.2f} MiB，超过可用的 {DATA_BYTES / 1048576:.2f} MiB"
        )
    if not 1 <= fps <= 60:
        raise ValueError("帧率必须在 1～60 fps 之间")

    port.timeout = 0.2
    port.reset_input_buffer()
    header = make_header(1, video_id=video_id, fps=fps, frames=frames, size=len(data))
    port.write(header)
    port.flush()
    response = read_response(port)
    if response != RESP_READY:
        raise RuntimeError(f"固件没有进入上传状态（应答 0x{response:02X}）")

    chunks = len(data) // PACKET_BYTES
    print(
        f"开始上传 {frames} 帧，{len(data) / 1048576:.2f} MiB，"
        f"视频码 {video_id:04X}，{fps} fps"
    )
    started = time.monotonic()
    for index in range(chunks):
        packet = data[index * PACKET_BYTES:(index + 1) * PACKET_BYTES]
        payload = packet + crc16(packet).to_bytes(2, "big")
        for attempt in range(4):
            port.write(payload)
            port.flush()
            response = read_response(port)
            if response != 0xE5:
                break
            if attempt == 3:
                raise RuntimeError("同一个数据包连续四次 CRC 校验失败")
            print("\r该数据包校验失败，正在重发…", end="")
        expected = RESP_COMPLETE if index + 1 == chunks else RESP_PACKET_OK
        if response != expected:
            raise RuntimeError(f"数据包应答错误：收到 0x{response:02X}，应为 0x{expected:02X}")
        if index % 32 == 0 or index + 1 == chunks:
            percent = (index + 1) * 100.0 / chunks
            print(f"\r上传 {percent:6.2f}%  已写 {index + 1}/{chunks} 个数据包", end="")
    elapsed = time.monotonic() - started
    print(f"\n上传完成，用时 {elapsed:.1f} 秒")


def format_directory(port):
    port.timeout = 0.2
    port.reset_input_buffer()
    port.write(make_header(2))
    port.flush()
    response = read_response(port)
    if response != RESP_COMPLETE:
        raise RuntimeError(f"格式化应答错误：0x{response:02X}")
    print("视频目录已清空。现在可以上传一个或多个视频。")


def main():
    parser = argparse.ArgumentParser(
        description="通过 USART1 向 W25Q128 写入 OLED 视频，不会把视频编入 STM32 内部 Flash"
    )
    subparsers = parser.add_subparsers(dest="command", required=True)

    upload_parser = subparsers.add_parser("upload", help="上传 .bin 或 GIFData 生成的 .c 文件")
    upload_parser.add_argument("--port", required=True, help="例如 COM5")
    upload_parser.add_argument("--input", required=True, help=".bin，或包含 0xNN 字节数组的 .c/.h")
    upload_parser.add_argument("--id", required=True, type=parse_video_id,
                               help="四位十六进制视频码，例如 1234")
    upload_parser.add_argument("--fps", required=True, type=int, help="播放帧率，1～60")

    format_parser = subparsers.add_parser("format", help="清空 W25Q128 中的视频目录")
    format_parser.add_argument("--port", required=True, help="例如 COM5")

    args = parser.parse_args()
    try:
        import serial
    except ImportError as exc:
        raise SystemExit("缺少 pyserial，请先运行：python -m pip install pyserial") from exc

    try:
        video = load_video(args.input) if args.command == "upload" else b""
        with serial.Serial(args.port, BAUD, timeout=0.2) as port:
            print("请给 STM32 按一次复位键，等待 W25READY…")
            wait_for_prompt(port, 30)
            if args.command == "upload":
                upload(port, video, args.id, args.fps)
                print(f"完成后把 main.c 中的 VIDEO_ID 设为 0x{args.id:04X}，再按复位键播放。")
            else:
                format_directory(port)
    except KeyboardInterrupt:
        print("\n已取消。如果上传中断，原视频目录仍保留；可重新上传。", file=sys.stderr)
        return 130
    except (OSError, ValueError, TimeoutError, RuntimeError) as exc:
        print(f"错误：{exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
