using System;
using System.ComponentModel;
using System.Drawing;
using System.Drawing.Imaging;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;

namespace AxiomAnnotation
{
    internal static class Desktop
    {
        private static readonly IntPtr Topmost = new IntPtr(-1);
        private const uint Popup = 0x80000000;
        private const uint ToolWindow = 0x00000080;
        private const uint NoSize = 0x0001;
        private const uint NoZOrder = 0x0004;
        private const uint NoActivate = 0x0010;
        private const uint ShowWindow = 0x0040;
        private const uint NearestMonitor = 2;
        private const uint CopyComposedScreen = 0x00CC0020 | 0x40000000; // SRCCOPY | CAPTUREBLT

        internal static MonitorLayout MonitorAtCursor()
        {
            Point point;
            Check(GetCursorPos(out point));
            return ReadMonitor(MonitorFromPoint(point, NearestMonitor));
        }

        internal static MonitorLayout RefreshMonitor(MonitorLayout current)
        {
            MonitorLayout latest;
            if (TryReadMonitor(current.Handle, out latest))
                return latest;
            var previous = current.Bounds;
            return ReadMonitor(MonitorFromRect(ref previous, NearestMonitor));
        }

        private static MonitorLayout ReadMonitor(IntPtr monitor)
        {
            MonitorLayout layout;
            Check(TryReadMonitor(monitor, out layout));
            return layout;
        }

        private static bool TryReadMonitor(IntPtr monitor, out MonitorLayout layout)
        {
            var info = new MonitorInfo { Size = Marshal.SizeOf(typeof(MonitorInfo)) };
            var ok = GetMonitorInfo(monitor, ref info);
            layout = new MonitorLayout(monitor, info.Bounds, info.WorkArea);
            return ok;
        }

        internal static IntPtr CreateOwner(Rect bounds)
        {
            // The SDK needs an owner HWND, which defines the initial monitor and client size.
            var owner = CreateWindowEx(ToolWindow, "STATIC", "", Popup, bounds.Left, bounds.Top,
                                       bounds.Width, bounds.Height, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero);
            Check(owner != IntPtr.Zero);
            return owner;
        }

        internal static void PositionCanvas(IntPtr canvas, Rect bounds)
        {
            var visible = IsWindowVisible(canvas);
            if (visible)
            {
                Rect current;
                Check(GetWindowRect(canvas, out current));
                if (current.Left == bounds.Left && current.Top == bounds.Top &&
                    current.Right == bounds.Right && current.Bottom == bounds.Bottom)
                    return;
            }
            var flags = NoActivate | (visible ? NoZOrder : ShowWindow);
            Check(SetWindowPos(canvas, Topmost, bounds.Left, bounds.Top, bounds.Width, bounds.Height, flags));
        }

        internal static double ToolbarScale(int workWidth, double dpiScale, double paletteWidth, double windowMargins)
        {
            const double SideInsets = 16.0;
            var availableWidth = Math.Max(1.0, workWidth / dpiScale - windowMargins - SideInsets);
            return Math.Min(1.0, availableWidth / paletteWidth);
        }

        internal static void PositionToolbar(IntPtr toolbar, Rect workArea)
        {
            Rect window;
            Check(GetWindowRect(toolbar, out window));
            var position = ToolbarPosition(workArea, window.Width, window.Height, GetDpiForWindow(toolbar) / 96.0);
            Check(SetWindowPos(toolbar, Topmost, position.X, position.Y, 0, 0, NoSize | NoActivate));
        }

        internal static Point ToolbarPosition(Rect workArea, int width, int height, double dpiScale)
        {
            var bottomInset = (int)Math.Round(16.0 * dpiScale);
            return new Point
            {
                X = workArea.Left + Math.Max(0, (workArea.Width - width) / 2),
                Y = Math.Max(workArea.Top, workArea.Bottom - height - bottomInset)
            };
        }

        internal static string SaveMonitorPng(Rect bounds)
        {
            Marshal.ThrowExceptionForHR(DwmFlush());
            using (var bitmap = new Bitmap(bounds.Width, bounds.Height, PixelFormat.Format32bppRgb))
            using (var graphics = Graphics.FromImage(bitmap))
            {
                var screen = GetDC(IntPtr.Zero);
                Check(screen != IntPtr.Zero);
                try
                {
                    var destination = graphics.GetHdc();
                    try
                    {
                        Check(BitBlt(destination, 0, 0, bounds.Width, bounds.Height,
                                     screen, bounds.Left, bounds.Top, CopyComposedScreen));
                    }
                    finally { graphics.ReleaseHdc(destination); }
                }
                finally { ReleaseDC(IntPtr.Zero, screen); }

                var folder = Environment.GetFolderPath(Environment.SpecialFolder.MyPictures, Environment.SpecialFolderOption.Create);
                if (string.IsNullOrEmpty(folder))
                    throw new IOException("Windows 图片文件夹不可用。");

                var stamp = DateTime.Now.ToString("yyyyMMdd-HHmmss-fff", CultureInfo.InvariantCulture);
                var path = Path.Combine(folder, "Axiom-Annotation-" + stamp + ".png");
                var partial = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
                try
                {
                    bitmap.Save(partial, ImageFormat.Png);
                    File.Move(partial, path);
                }
                finally
                {
                    if (File.Exists(partial))
                        File.Delete(partial);
                }
                return path;
            }
        }

        private static void Check(bool result)
        {
            if (!result)
                throw new Win32Exception(Marshal.GetLastWin32Error());
        }

        [StructLayout(LayoutKind.Sequential)]
        internal struct Point { public int X, Y; }

        [StructLayout(LayoutKind.Sequential)]
        internal struct Rect
        {
            public int Left, Top, Right, Bottom;
            internal int Width => Right - Left;
            internal int Height => Bottom - Top;
        }

        internal readonly struct MonitorLayout
        {
            internal readonly IntPtr Handle;
            internal readonly Rect Bounds, WorkArea;

            internal MonitorLayout(IntPtr handle, Rect bounds, Rect workArea)
            {
                Handle = handle;
                Bounds = bounds;
                WorkArea = workArea;
            }
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct MonitorInfo
        {
            public int Size;
            public Rect Bounds, WorkArea;
            public uint Flags;
        }

        [DllImport("user32.dll", SetLastError = true)]
        private static extern bool GetCursorPos(out Point point);
        [DllImport("user32.dll")]
        private static extern IntPtr MonitorFromPoint(Point point, uint flags);
        [DllImport("user32.dll")]
        private static extern IntPtr MonitorFromRect(ref Rect bounds, uint flags);
        [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool GetMonitorInfo(IntPtr monitor, ref MonitorInfo info);
        [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern IntPtr CreateWindowEx(uint exStyle, string className, string title, uint style,
            int x, int y, int width, int height, IntPtr parent, IntPtr menu, IntPtr instance, IntPtr param);
        [DllImport("user32.dll", SetLastError = true)]
        private static extern bool SetWindowPos(IntPtr window, IntPtr insertAfter, int x, int y, int cx, int cy, uint flags);
        [DllImport("user32.dll", SetLastError = true)]
        private static extern bool GetWindowRect(IntPtr window, out Rect rect);
        [DllImport("user32.dll")]
        private static extern bool IsWindowVisible(IntPtr window);
        [DllImport("user32.dll")]
        private static extern uint GetDpiForWindow(IntPtr window);
        [DllImport("user32.dll")]
        internal static extern bool DestroyWindow(IntPtr window);
        [DllImport("user32.dll")]
        internal static extern bool EnableWindow(IntPtr window, bool enabled);
        [DllImport("dwmapi.dll")]
        private static extern int DwmFlush();
        [DllImport("user32.dll", SetLastError = true)]
        private static extern IntPtr GetDC(IntPtr window);
        [DllImport("user32.dll")]
        private static extern int ReleaseDC(IntPtr window, IntPtr dc);
        [DllImport("gdi32.dll", SetLastError = true)]
        private static extern bool BitBlt(IntPtr destination, int x, int y, int w, int h,
            IntPtr source, int srcX, int srcY, uint operation);
    }
}
