#!/usr/bin/env python3
"""Estimate mouse DPI from raw Linux relative motion over a measured distance."""
import argparse
import math
import select
import struct
import sys
from pathlib import Path

EVENT = struct.Struct("@llHHi")


def measure(stream):
    x = y = 0
    while True:
        ready, _, _ = select.select([stream, sys.stdin], [], [])
        if stream in ready:
            raw = stream.read(EVENT.size)
            if len(raw) != EVENT.size:
                raise SystemExit("鼠标已断开。")
            _, _, kind, code, value = EVENT.unpack(raw)
            if kind == 0 and code == 3:
                raise SystemExit("有输入事件丢失，请重新测量。")
            if kind == 2:
                if code == 0:
                    x += value
                elif code == 1:
                    y += value
        elif sys.stdin in ready:
            sys.stdin.readline()
            return math.hypot(x, y)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("device", type=Path, nargs="?",
                        default=Path("/dev/input/by-id/usb-0000_USB_OPTICAL_MOUSE-event-mouse"))
    device = parser.parse_args().device
    try:
        input("将鼠标对齐尺子起点，按回车开始。")
        with device.open("rb", buffering=0) as stream:
            print("沿直线移动 10 厘米，不要抬起或旋转鼠标，停稳后按回车。", flush=True)
            counts = measure(stream)
        if counts == 0:
            raise SystemExit("未检测到移动，请检查鼠标设备。")
        print(f"估算 DPI 约为 {counts * 2.54 / 10:.0f}")
    except OSError as exc:
        raise SystemExit(str(exc))
