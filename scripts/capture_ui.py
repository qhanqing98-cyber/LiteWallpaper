"""Capture the LiteWallpaper settings window to PNG (no external deps).

Usage: python capture_ui.py <output.png>
"""
import ctypes
import struct
import sys
import time
import zlib
from ctypes import wintypes as wt

user32 = ctypes.windll.user32
gdi32 = ctypes.windll.gdi32

# 不声明 DPI 感知时 GetWindowRect 返回虚拟化坐标，PrintWindow 却按物理像素渲染，画面会被裁剪。
try:
    user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))  # PER_MONITOR_AWARE_V2
except Exception:
    pass


def find_window():
    hwnd = user32.FindWindowW("LiteWallpaper.Controller", None)
    if not hwnd:
        return 0
    for _ in range(50):  # 最多等 5 秒直到窗口可见
        if user32.IsWindowVisible(hwnd):
            return hwnd
        time.sleep(0.1)
    return 0


def capture(hwnd):
    rect = wt.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rect))
    width, height = rect.right - rect.left, rect.bottom - rect.top
    if width <= 0 or height <= 0:
        raise RuntimeError("empty window rect")
    hdc = user32.GetWindowDC(hwnd)
    memdc = gdi32.CreateCompatibleDC(hdc)
    bmp = gdi32.CreateCompatibleBitmap(hdc, width, height)
    gdi32.SelectObject(memdc, bmp)
    if not user32.PrintWindow(hwnd, memdc, 2):  # PW_RENDERFULLCONTENT
        gdi32.BitBlt(memdc, 0, 0, width, height, hdc, 0, 0, 0x00CC0020)
    # wintypes 不导出 BITMAPINFOHEADER，手写结构体最稳。
    class BMH(ctypes.Structure):
        _fields_ = [("biSize", wt.DWORD), ("biWidth", wt.LONG), ("biHeight", wt.LONG),
                    ("biPlanes", wt.WORD), ("biBitCount", wt.WORD), ("biCompression", wt.DWORD),
                    ("biSizeImage", wt.DWORD), ("biXPelsPerMeter", wt.LONG),
                    ("biYPelsPerMeter", wt.LONG), ("biClrUsed", wt.DWORD), ("biClrImportant", wt.DWORD)]
    info = BMH()
    info.biSize = ctypes.sizeof(BMH)
    info.biWidth, info.biHeight = width, -height  # 自上而下
    info.biPlanes, info.biBitCount, info.biCompression = 1, 32, 0
    pixels = ctypes.create_string_buffer(width * height * 4)
    if not gdi32.GetDIBits(memdc, bmp, 0, height, pixels, ctypes.byref(info), 0):
        raise RuntimeError("GetDIBits failed")
    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(memdc)
    user32.ReleaseDC(hwnd, hdc)
    return width, height, pixels.raw


def write_png(path, width, height, bgra):
    stride = width * 4
    raw = bytearray()
    for y in range(height):
        raw.append(0)  # filter: none
        row = bgra[y * stride:(y + 1) * stride]
        for x in range(width):
            b, g, r = row[x * 4], row[x * 4 + 1], row[x * 4 + 2]
            raw += bytes((r, g, b, 255))

    def chunk(tag, data):
        return (struct.pack(">I", len(data)) + tag + data
                + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF))

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    with open(path, "wb") as out:
        out.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr)
                  + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 1
    hwnd = find_window()
    if not hwnd:
        print("LiteWallpaper window not found; run the app with --show-ui first.")
        return 1
    width, height, pixels = capture(hwnd)
    write_png(sys.argv[1], width, height, pixels)
    print(f"saved {sys.argv[1]} ({width}x{height})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
