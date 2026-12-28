"""Observe only the launched Demo. Never move the system pointer or persist screen pixels."""
import ctypes as c
from ctypes import wintypes as w
import subprocess
import time


def matches(before, after, restored):
    if not len(before) == len(after) == len(restored):
        return False
    changed = [i for i, value in enumerate(before) if value != after[i]]
    return len(changed) >= 20 and sum(restored[i] == before[i] for i in changed) >= len(changed) * .9


def exercise(app, session):
    u = c.windll.user32
    g = c.windll.gdi32
    for fn in (u.FindWindowExW, u.GetMenu, u.GetSubMenu, u.GetDC, u.WindowFromPoint):
        fn.restype = c.c_void_p
    process = subprocess.Popen([app], cwd=app.parent, stdout=subprocess.DEVNULL)
    try:
        deadline = time.monotonic() + 40
        while time.monotonic() < deadline and process.poll() is None:
            top = c.c_void_p(u.FindWindowExW(None, None, 'ExternalAxiomDll', None))
            pid = w.DWORD()
            if top and u.GetWindowThreadProcessId(top, c.byref(pid)) and pid.value == process.pid and u.GetMenu(top):
                break
            time.sleep(.2)
        else:
            raise RuntimeError('Demo did not open')
        child = c.c_void_p(u.FindWindowExW(top, None, None, None))
        name = c.create_unicode_buffer(128)
        u.GetClassNameW(child, name, len(name))
        if not name.value.startswith('AxiomSdkCanvasV1_'):
            raise RuntimeError('Missing SDK canvas')

        def command(label):
            bar = c.c_void_p(u.GetMenu(top))
            for i in range(u.GetMenuItemCount(bar)):
                menu = c.c_void_p(u.GetSubMenu(bar, i))
                for j in range(u.GetMenuItemCount(menu)):
                    u.GetMenuStringW(menu, j, name, len(name), 0x400)
                    if name.value == label:
                        if not u.PostMessageW(top, 0x111, u.GetMenuItemID(menu, j), 0):
                            raise RuntimeError('Menu dispatch failed')
                        time.sleep(.5)
                        return
            raise RuntimeError('Missing Demo command')

        def sample():
            session()
            if not u.IsWindowVisible(child) or u.IsIconic(top):
                raise RuntimeError('Hidden canvas')
            dc = c.c_void_p(u.GetDC(None))
            pixels = []
            try:
                for y in range(80, 261, 10):
                    for x in range(80, 361, 10):
                        point = w.POINT(x, y)
                        if not u.ClientToScreen(child, c.byref(point)) or u.WindowFromPoint(point) != child.value:
                            raise RuntimeError('Canvas obscured')
                        color = g.GetPixel(dc, point.x, point.y)
                        if color == -1:
                            raise RuntimeError('Pixel read failed')
                        pixels.append(color)
            finally:
                u.ReleaseDC(None, dc)
            return pixels

        command('Rectangle')
        before = sample()
        for message, flags, x, y in [(0x201, 1, 80, 80), (0x200, 1, 360, 260), (0x202, 0, 360, 260)]:
            if not u.PostMessageW(child, message, flags, x | (y << 16)):
                raise RuntimeError('Window input failed')
        time.sleep(.6)
        drawn = sample()
        command('Undo')
        undone = sample()
        command('Redo')
        redone = sample()
        if not matches(before, drawn, undone) or not matches(drawn, undone, redone):
            raise RuntimeError('Rectangle pixels did not disappear and return')
        u.PostMessageW(top, 0x10, 0, 0)
        if process.wait(timeout=10):
            raise RuntimeError('Demo close failed')
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()
