using System;
using System.Linq;
using System.Runtime.InteropServices;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Shapes;
using System.Windows.Threading;
using AxiomAnnotation;
using Drawing = System.Drawing;

internal static class ToolbarHitTest
{
    private const int StrokeLength = 120;
    private static readonly Drawing.Color BackdropColor = Drawing.Color.FromArgb(42, 45, 53);

    [STAThread]
    private static int Main()
    {
        SetProcessDpiAwarenessContext(new IntPtr(-4)); // Per-monitor aware v2
        var application = new Application { ShutdownMode = ShutdownMode.OnExplicitShutdown };
        var toolbar = new Toolbar();
        toolbar.Loaded += (sender, args) => application.Dispatcher.BeginInvoke(DispatcherPriority.ApplicationIdle,
            new Action(async () =>
            {
                var exitCode = 0;
                try
                {
                    using (var pen = new SyntheticPen()) await Verify(toolbar, pen);
                    Console.WriteLine("Exit hover, six colors, brush widths, stroke handoff, and eraser passed.");
                }
                catch (Exception error)
                {
                    Console.Error.WriteLine(error.Message);
                    exitCode = 1;
                }
                toolbar.Close();
                application.Shutdown(exitCode);
            }));
        return application.Run(toolbar);
    }

    private static async Task Verify(Toolbar toolbar, SyntheticPen pen)
    {
        var toolbarHwnd = new WindowInteropHelper(toolbar).Handle;
        const uint Owner = 4;
        var canvas = GetWindow(toolbarHwnd, Owner);
        Require(canvas != IntPtr.Zero && canvas != toolbarHwnd &&
            GetWindowThreadProcessId(canvas, IntPtr.Zero) == GetCurrentThreadId(), "Find the test's own native canvas window.");
        var palette = (Border)toolbar.FindName("Palette");
        var buttons = ((StackPanel)palette.Child).Children.OfType<Button>().ToArray();
        Require(buttons.All(button => button.ToolTip == null), "Toolbar hover does not show a tool description.");

        // Raising the canvas to its topmost band reproduces the native window order after activation.
        Require(SetWindowPos(canvas, new IntPtr(-1), 0, 0, 0, 0, 0x0013), "Raise the native canvas window.");
        var inkPoint = ScreenPoint(toolbar, new Point(toolbar.ActualWidth / 2, -72));
        for (var attempt = 0; attempt < 20 && WindowFromPoint(inkPoint) != canvas; ++attempt)
            await Task.Delay(25);
        Require(WindowFromPoint(inkPoint) == canvas, "Ink outside the toolbar still reaches the canvas.");
        var exit = buttons.Single(button => AutomationProperties.GetName(button) == "退出");
        await VerifyExitHover(palette, exit, pen);
        await VerifyColors(toolbar, buttons[0], pen);
        var brushButtons = buttons.Where(button => AutomationProperties.GetName(button) == "马克笔" ||
                                                   AutomationProperties.GetName(button) == "圆头笔").ToArray();
        Require(brushButtons.Length == 2 && buttons.All(button => AutomationProperties.GetName(button) != "钢笔"),
            "The toolbar exposes the marker and round pen as its writing brushes.");
        var activeBrush = brushButtons.Single(button =>
            button.ReadLocalValue(Control.BackgroundProperty) != DependencyProperty.UnsetValue);
        Require(AutomationProperties.GetName(activeBrush) == "圆头笔", "The round pen is selected when annotation opens.");
        var undo = (Button)toolbar.FindName("UndoButton");
        var clear = (Button)toolbar.FindName("ClearButton");
        foreach (var button in buttons)
            RequireToolbarHit(toolbarHwnd, button);

        var backdrop = new Window
        {
            Background = new SolidColorBrush(Color.FromRgb(BackdropColor.R, BackdropColor.G, BackdropColor.B)),
            ShowActivated = false, ShowInTaskbar = false, ResizeMode = ResizeMode.NoResize,
            WindowStyle = WindowStyle.None, Width = 200, Height = 180
        };
        backdrop.Show();
        try
        {
            var dpi = VisualTreeHelper.GetDpi(toolbar).DpiScaleY;
            var scanRadius = (int)Math.Ceiling(16 * dpi);
            Require(SetWindowPos(new WindowInteropHelper(backdrop).Handle, canvas,
                inkPoint.X - scanRadius - 8, inkPoint.Y - scanRadius - 8,
                StrokeLength + 2 * scanRadius + 16, 2 * scanRadius + 16, 0x0010),
                "Place a solid backdrop below the annotation canvas.");
            foreach (var button in brushButtons)
            {
                var name = AutomationProperties.GetName(button);
                var label = button.Tag;
                var marker = name == "马克笔";
                var expectedWidth = (marker ? 13.2 : 6.6) * dpi;
                await ChooseInkColor(toolbar, buttons[0], pen, marker ? "绿色" : "红色");
                button.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent));
                Require(button.ReadLocalValue(Control.BackgroundProperty) != DependencyProperty.UnsetValue,
                    "Activate " + name);
                if (clear.IsEnabled) clear.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent));
                Require(!clear.IsEnabled, "Start the next width measurement with an empty canvas.");

                var center = new NativePoint { X = inkPoint.X + StrokeLength / 2, Y = inkPoint.Y };
                await WaitUntil(() => MeasureInk(center, scanRadius, out _) == 0, "The sample starts over the plain backdrop.");
                if (marker)
                {
                    await DrawMarkerWhileOwnerPaused(canvas, pen, inkPoint, center, scanRadius);
                    var markerWidth = 0;
                    await WaitUntil(() => (markerWidth = MeasureInk(center, scanRadius, out _)) > 0 && clear.IsEnabled,
                        "The Axiom marker commits after the owner resumes.");
                    RequireMarkerFlatEnds(inkPoint, scanRadius, expectedWidth);
                    Require(Math.Abs(markerWidth - expectedWidth) <= 2, "The marker retains its committed width.");
                    Console.WriteLine("{0} ({1:P0} DPI) Axiom-only marker, committed {2}px", label, dpi, markerWidth);
                    continue;
                }
                var previewWidth = 0;
                var committedWidth = 0;
                var previewColor = Drawing.Color.Empty;
                var committedColor = Drawing.Color.Empty;
                Task<Drawing.Color[]> handoff = null;
                await DrawStroke(canvas, pen, inkPoint, async () =>
                {
                    await WaitUntil(() => (previewWidth = MeasureInk(center, scanRadius, out previewColor)) > 0,
                        "Measure the Windows Ink preview while the pen is down.");
                }, () =>
                {
                    handoff = RecordHandoff(pen, center, scanRadius, previewColor);
                    Require(!clear.IsEnabled, "The Axiom UI did not process the stroke during the native handoff probe.");
                });
                var samples = await handoff;
                await WaitUntil(() => (committedWidth = MeasureInk(center, scanRadius, out committedColor)) > 0 && clear.IsEnabled,
                    "Measure the committed brush after pen up.");
                Console.WriteLine("{0} ({1:P0} DPI) preview {2}px, committed {3}px", label, dpi, previewWidth, committedWidth);
                Console.WriteLine("{0} preview #{1:X6}, committed #{2:X6}", label,
                    previewColor.ToArgb() & 0xffffff, committedColor.ToArgb() & 0xffffff);
                var maxDelta = samples.Max(color => ColorDelta(color, previewColor));
                Console.WriteLine("{0} handoff {1} samples, max RGB deviation {2}", label, samples.Length, maxDelta);
                Require(samples.All(IsInk), "The stroke remains visible throughout the sampled handoff frames.");
                Require(maxDelta <= 5, "The stroke keeps its composed color throughout the sampled handoff frames.");
                Require(ColorDelta(previewColor, committedColor) <= 3,
                    "Windows Ink matches the composed color of the Axiom stroke.");
                Require(Math.Abs(previewWidth - expectedWidth) <= 2 && Math.Abs(committedWidth - expectedWidth) <= 2 &&
                        Math.Abs(previewWidth - committedWidth) <= 2,
                    "The live and committed widths match the selected brush's size.");
                await VerifyQuickRoundRelease(pen, inkPoint, center, scanRadius, clear, undo);
            }
            Require(undo.IsEnabled, "The canvas committed the test stroke.");
            buttons.Single(button => AutomationProperties.GetName(button) == "对象橡皮擦")
                .RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent));
            await DrawStroke(canvas, pen, inkPoint);
            await WaitUntil(() => !clear.IsEnabled, "The object eraser receives pen input after Windows Ink.");
        }
        finally { backdrop.Close(); }
    }

    private static async Task VerifyExitHover(Border palette, Button exit, SyntheticPen pen)
    {
        var right = exit.TranslatePoint(new Point(exit.ActualWidth, 0), palette).X;
        Require(right <= palette.ActualWidth - palette.Padding.Right - palette.BorderThickness.Right + 0.75,
            "The exit button keeps the right padding inside the toolbar.");
        var point = ScreenPoint(exit, new Point(exit.ActualWidth - 2, exit.ActualHeight / 2));
        SetCursorPos(point.X, point.Y);
        await Task.Delay(40);
        if (!exit.IsMouseOver) pen.Hover(point);
        await WaitUntil(() => exit.IsMouseOver, "Hover reaches the right side of the exit button.");
        var chrome = (Border)exit.Template.FindName("ButtonChrome", exit);
        Require(chrome.BorderBrush is SolidColorBrush brush && brush.Color == Color.FromRgb(100, 115, 140),
            "The exit hover uses the toolbar outline.");
    }

    private static async Task VerifyQuickRoundRelease(SyntheticPen pen, NativePoint start, NativePoint center,
        int scanRadius, Button clear, Button undo)
    {
        clear.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent));
        await WaitUntil(() => MeasureInk(center, scanRadius, out _) == 0,
            "Clear the previous stroke before sampling a quick release.");
        var next = new NativePoint { X = start.X, Y = start.Y + scanRadius * 2 / 3 };
        var nextCenter = new NativePoint { X = center.X, Y = next.Y };
        pen.Hover(start);
        await Task.Delay(25);
        var nativePairReady = new TaskCompletionSource<bool>();
        var sampling = Task.Run(() =>
        {
            try
            {
                pen.Press(start);
                try
                {
                    Thread.Sleep(12);
                    pen.Move(new NativePoint { X = start.X + StrokeLength, Y = start.Y });
                    Thread.Sleep(8);
                }
                finally { pen.Release(); }

                pen.Hover(next);
                Thread.Sleep(8);
                pen.Press(next);
                try
                {
                    Thread.Sleep(12);
                    pen.Move(new NativePoint { X = next.X + StrokeLength, Y = next.Y });
                    var bothVisible = false;
                    for (var attempt = 0; attempt < 25 && !bothVisible; ++attempt)
                    {
                        bothVisible = MeasureInk(center, scanRadius, out _) > 0 &&
                                      MeasureInk(nextCenter, scanRadius, out _) > 0;
                        if (!bothVisible) Thread.Sleep(10);
                    }
                    Require(bothVisible, "The next pen contact paints while the released preview is still visible.");
                }
                finally { pen.Release(); }
            }
            finally { nativePairReady.SetResult(true); }

            var pixels = new Drawing.Color[48];
            for (var i = 0; i < pixels.Length; ++i)
            {
                MeasureInk(center, scanRadius, out pixels[i]);
                Thread.Sleep(4);
            }
            return pixels;
        });
        // Keep the Axiom owner paused until both independent previews have been sampled.
        nativePairReady.Task.GetAwaiter().GetResult();
        var samples = await sampling;
        var visible = samples.SkipWhile(color => !IsInk(color)).ToArray();
        Require(visible.Length > 1 && visible.All(IsInk), "Quickly released ink stays visible through the handoff.");
        await WaitUntil(() => clear.IsEnabled, "The quickly released stroke commits to Axiom.");
        undo.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent));
        await WaitUntil(() => MeasureInk(nextCenter, scanRadius, out _) == 0 &&
                              MeasureInk(center, scanRadius, out _) > 0,
            "Undo removes the second stroke and keeps the first.");
        Console.WriteLine("A new pen contact painted during the previous preview. Quick release had {0} visible samples.",
            visible.Length);
    }

    private static async Task VerifyColors(Toolbar toolbar, Button colorButton, SyntheticPen pen)
    {
        var popup = toolbar.FindName("ColorPicker") as Popup;
        var choices = toolbar.FindName("ColorChoices") as Panel;
        Require(popup != null && choices != null, "The toolbar has a color popup.");
        var swatch = (Ellipse)toolbar.FindName("ColorSwatch");
        Require(((SolidColorBrush)swatch.Fill).Color == Colors.Red, "New annotation starts with red ink.");
        Require(choices.Children.OfType<Button>().Count() == 6, "The color popup offers exactly six choices.");
        await ChooseInkColor(toolbar, colorButton, pen, "蓝色");
    }

    private static async Task ChooseInkColor(Toolbar toolbar, Button colorButton, SyntheticPen pen, string name)
    {
        var popup = (Popup)toolbar.FindName("ColorPicker");
        var choices = (Panel)toolbar.FindName("ColorChoices");
        var swatch = (Ellipse)toolbar.FindName("ColorSwatch");
        var option = choices.Children.OfType<Button>().Single(button => AutomationProperties.GetName(button) == name);
        colorButton.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent));
        await WaitUntil(() => popup.IsOpen && option.ActualWidth > 0 &&
            PresentationSource.FromVisual(option) is HwndSource window &&
            WindowFromPoint(ScreenPoint(option, new Point(option.ActualWidth / 2, option.ActualHeight / 2))) == window.Handle,
            "The color popup receives pointer input.");
        var location = ScreenPoint(option, new Point(option.ActualWidth / 2, option.ActualHeight / 2));
        pen.Hover(location);
        await Task.Delay(25);
        pen.Press(location);
        await Task.Delay(30);
        pen.Release();
        await WaitUntil(() => !popup.IsOpen, "Choosing a color closes the popup.");
        Require(((SolidColorBrush)swatch.Fill).Color == ((SolidColorBrush)option.Content).Color,
            "The selected color appears in the toolbar swatch.");
    }

    private static async Task WaitUntil(Func<bool> ready, string message)
    {
        for (var attempt = 0; attempt < 15 && !ready(); ++attempt)
            await Task.Delay(100);
        Require(ready(), message);
    }

    private static void RequireToolbarHit(IntPtr toolbar, Button button)
    {
        var center = ScreenPoint(button, new Point(button.ActualWidth / 2, button.ActualHeight / 2));
        Require(WindowFromPoint(center) == toolbar, "Toolbar should receive clicks on " + AutomationProperties.GetName(button));
    }

    private static NativePoint ScreenPoint(Visual visual, Point point)
    {
        var screen = visual.PointToScreen(point);
        return new NativePoint { X = (int)screen.X, Y = (int)screen.Y };
    }

    private static int MeasureInk(NativePoint center, int radius, out Drawing.Color color)
    {
        using (var stripe = new Drawing.Bitmap(1, 2 * radius + 1, Drawing.Imaging.PixelFormat.Format32bppRgb))
        {
            Capture(stripe, center.X, center.Y - radius);
            color = stripe.GetPixel(0, radius);
            Func<int, bool> isInk = row => IsInk(stripe.GetPixel(0, row));
            if (!isInk(radius)) return 0;
            var top = radius;
            var bottom = radius;
            while (top > 0 && isInk(top - 1)) --top;
            while (bottom < stripe.Height - 1 && isInk(bottom + 1)) ++bottom;
            return bottom - top + 1;
        }
    }

    private static void RequireMarkerFlatEnds(NativePoint start, int margin, double width)
    {
        // A flat end starts and ends in the same columns across the center and
        // the two rows near the outside of a horizontal stroke.
        var edge = Math.Max(1, (int)Math.Round(width * 0.4));
        using (var image = new Drawing.Bitmap(StrokeLength + 2 * margin + 1, 2 * edge + 1,
                                              Drawing.Imaging.PixelFormat.Format32bppRgb))
        {
            Capture(image, start.X - margin, start.Y - edge);
            var columns = Enumerable.Range(0, image.Width);
            var bounds = new[] { 0, edge, 2 * edge }.Select(row =>
            {
                var ink = columns.Where(x => IsInk(image.GetPixel(x, row))).ToArray();
                Require(ink.Length > 0, "The marker reaches the corners of the measured band.");
                return new { Left = ink.First(), Right = ink.Last() };
            }).ToArray();
            var leftVariation = bounds.Max(b => b.Left) - bounds.Min(b => b.Left);
            var rightVariation = bounds.Max(b => b.Right) - bounds.Min(b => b.Right);
            Require(leftVariation <= 1 && rightVariation <= 1,
                string.Format("The marker has flat ends after commit (edge variation {0}px / {1}px).",
                    leftVariation, rightVariation));
        }
    }

    private static bool IsInk(Drawing.Color pixel) => ColorDelta(pixel, BackdropColor) > 25;

    private static int ColorDelta(Drawing.Color a, Drawing.Color b)
        => Math.Max(Math.Abs(a.R - b.R), Math.Max(Math.Abs(a.G - b.G), Math.Abs(a.B - b.B)));

    private static async Task DrawMarkerWhileOwnerPaused(IntPtr canvas, SyntheticPen pen,
        NativePoint start, NativePoint center, int radius)
    {
        Require(WindowFromPoint(start) == canvas, "The marker probe targets the native canvas.");
        pen.Hover(start);
        await Task.Delay(25);
        pen.Press(start);
        try
        {
            await Task.Delay(25);
            // An InkDesktopHost marker would extend while the Dispatcher is paused.
            Task.Run(() =>
            {
                for (var offset = 8; offset <= StrokeLength; offset += 8)
                {
                    Thread.Sleep(12);
                    pen.Move(new NativePoint { X = start.X + offset, Y = start.Y });
                }
                Thread.Sleep(65);
                Require(MeasureInk(center, radius, out _) == 0, "The marker must not use the independent Windows Ink preview.");
            }).GetAwaiter().GetResult();
            await Task.Delay(40);
        }
        finally { pen.Release(); }
    }

    private static Task<Drawing.Color[]> RecordHandoff(SyntheticPen pen, NativePoint center, int scanRadius,
        Drawing.Color previewColor)
    {
        var ownerMayResume = new TaskCompletionSource<bool>();
        var sampler = Task.Run(() =>
        {
            try
            {
                // The native stroke must stay visible even while Axiom's message loop is paused.
                pen.Release();
                for (var i = 0; i < 8; ++i)
                {
                    Thread.Sleep(20);
                    MeasureInk(center, scanRadius, out var color);
                    Require(ColorDelta(color, previewColor) <= 3,
                        string.Format("Ink stays at its live color until Axiom can present (#{0:X6} -> #{1:X6}).",
                            previewColor.ToArgb() & 0xffffff, color.ToArgb() & 0xffffff));
                }
            }
            finally { ownerMayResume.SetResult(true); }

            // Track the same pixels through presentation and removal of the temporary stroke.
            var pixels = new Drawing.Color[48];
            for (var i = 0; i < pixels.Length; ++i)
            {
                MeasureInk(center, scanRadius, out pixels[i]);
                Thread.Sleep(4);
            }
            return pixels;
        });
        ownerMayResume.Task.GetAwaiter().GetResult();
        return sampler;
    }

    private static void Capture(Drawing.Bitmap image, int x, int y)
    {
        using (var graphics = Drawing.Graphics.FromImage(image))
        {
            var screen = GetDC(IntPtr.Zero);
            Require(screen != IntPtr.Zero, "Read the composed desktop.");
            try
            {
                var dest = graphics.GetHdc();
                try { Require(BitBlt(dest, 0, 0, image.Width, image.Height, screen, x, y, 0x40CC0020), "Capture composed ink pixels."); }
                finally { graphics.ReleaseHdc(dest); }
            }
            finally { ReleaseDC(IntPtr.Zero, screen); }
        }
    }

    private static async Task DrawStroke(IntPtr canvas, SyntheticPen pen, NativePoint start,
        Func<Task> beforeUp = null, Action release = null)
    {
        Require(WindowFromPoint(start) == canvas, "The test stroke targets the native canvas.");
        pen.Hover(start);
        await Task.Delay(25);
        pen.Press(start);
        try
        {
            for (var offset = 8; offset <= StrokeLength; offset += 8)
            {
                await Task.Delay(12);
                pen.Move(new NativePoint { X = start.X + offset, Y = start.Y });
            }
            if (beforeUp != null) await beforeUp();
        }
        finally { (release ?? pen.Release)(); }
    }

    private sealed class SyntheticPen : IDisposable
    {
        private const uint PenType = 3, NoFeedback = 3;
        private const uint InRange = 2, InContact = 4, Down = 0x10000, Update = 0x20000, Up = 0x40000;
        private readonly IntPtr device = CreateSyntheticPointerDevice(PenType, 1, NoFeedback);
        private NativePoint lastPoint;

        public SyntheticPen() => Require(device != IntPtr.Zero, "Create a Windows synthetic pen.");
        public void Hover(NativePoint point) => Inject(point, Update | InRange);
        public void Press(NativePoint point) => Inject(point, Down | InRange | InContact);
        public void Move(NativePoint point) => Inject(point, Update | InRange | InContact);
        public void Release()
        {
            Inject(lastPoint, Up | InRange);
            Inject(lastPoint, Update);
        }

        public void Dispose() => DestroySyntheticPointerDevice(device);

        private void Inject(NativePoint point, uint flags)
        {
            lastPoint = point;
            var position = new NativePoint { X = point.X - GetSystemMetrics(76), Y = point.Y - GetSystemMetrics(77) };
            var sample = new PenSample { Type = PenType, PointerType = PenType, Flags = flags, Position = position,
                                         PenMask = 1, Pressure = 512 };
            Require(InjectSyntheticPointerInput(device, ref sample, 1), "Inject Windows pen input.");
        }
    }

    // POINTER_TYPE_INFO with its POINTER_PEN_INFO union member on x64.
    [StructLayout(LayoutKind.Explicit, Size = 152)]
    private struct PenSample
    {
        [FieldOffset(0)] public uint Type;
        [FieldOffset(8)] public uint PointerType;
        [FieldOffset(20)] public uint Flags;
        [FieldOffset(40)] public NativePoint Position;
        [FieldOffset(108)] public uint PenMask;
        [FieldOffset(112)] public uint Pressure;
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct NativePoint { public int X, Y; }

    [DllImport("user32.dll")] private static extern bool SetProcessDpiAwarenessContext(IntPtr context);
    [DllImport("user32.dll")] private static extern IntPtr GetWindow(IntPtr window, uint relationship);
    [DllImport("user32.dll")] private static extern IntPtr WindowFromPoint(NativePoint point);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr window, IntPtr process);
    [DllImport("kernel32.dll")] private static extern uint GetCurrentThreadId();
    [DllImport("user32.dll")] private static extern bool SetWindowPos(IntPtr window, IntPtr after, int x, int y, int cx, int cy, uint flags);
    [DllImport("user32.dll")] private static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] private static extern int GetSystemMetrics(int index);
    [DllImport("user32.dll")] private static extern IntPtr CreateSyntheticPointerDevice(uint type, uint contacts, uint feedback);
    [DllImport("user32.dll")] private static extern bool InjectSyntheticPointerInput(IntPtr device, ref PenSample sample, uint count);
    [DllImport("user32.dll")] private static extern void DestroySyntheticPointerDevice(IntPtr device);
    [DllImport("user32.dll")] private static extern IntPtr GetDC(IntPtr window);
    [DllImport("user32.dll")] private static extern int ReleaseDC(IntPtr window, IntPtr dc);
    [DllImport("gdi32.dll")] private static extern bool BitBlt(IntPtr dest, int x, int y, int width, int height,
                                                              IntPtr source, int sourceX, int sourceY, uint operation);
}
