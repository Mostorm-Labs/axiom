using System;
using System.Linq;
using System.Runtime.InteropServices;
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

internal static class ToolbarHitTest
{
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
                    await Verify(toolbar);
                    Console.WriteLine("Toolbar hit testing and brush switching passed after canvas activation and drawing.");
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

    private static async Task Verify(Toolbar toolbar)
    {
        var toolbarHwnd = new WindowInteropHelper(toolbar).Handle;
        const uint Owner = 4;
        var canvas = GetWindow(toolbarHwnd, Owner);
        Require(canvas != IntPtr.Zero && canvas != toolbarHwnd &&
            GetWindowThreadProcessId(canvas, IntPtr.Zero) == GetCurrentThreadId(), "Find the test's own native canvas window.");

        // Raising the canvas to its topmost band reproduces the native window order after activation.
        Require(SetWindowPos(canvas, new IntPtr(-1), 0, 0, 0, 0, 0x0013), "Raise the native canvas window.");
        var inkPoint = ScreenPoint(toolbar, new Point(toolbar.ActualWidth / 2, -20));
        for (var attempt = 0; attempt < 20 && WindowFromPoint(inkPoint) != canvas; ++attempt)
            await Task.Delay(25);
        Require(WindowFromPoint(inkPoint) == canvas, "Ink outside the toolbar still reaches the canvas.");
        var palette = (Border)toolbar.FindName("Palette");
        var buttons = ((StackPanel)palette.Child).Children.OfType<Button>().ToArray();
        var brushButtons = buttons.Skip(1).Take(4).ToArray();
        var activeBrush = brushButtons.Single(button =>
            button.ReadLocalValue(Control.BackgroundProperty) != DependencyProperty.UnsetValue);
        Require(AutomationProperties.GetName(activeBrush) == "钢笔", "The fountain pen is selected when annotation opens.");
        var swatch = (Ellipse)toolbar.FindName("ColorSwatch");
        Require(swatch.Fill is SolidColorBrush defaultInk && defaultInk.Color == Colors.Red, "New annotation starts with red ink.");
        Require(brushButtons.Select(AutomationProperties.GetName).SequenceEqual(new[] { "钢笔", "马克笔", "激光笔", "圆头笔" }),
            "The round pen follows the laser in the toolbar.");
        var undo = (Button)toolbar.FindName("UndoButton");
        foreach (var button in buttons)
            RequireToolbarHit(toolbarHwnd, button);

        Require(ScreenToClient(canvas, ref inkPoint), "Convert the test stroke to canvas coordinates.");
        SendMouse(canvas, 0x0201, 1, inkPoint.X, inkPoint.Y);
        await Task.Delay(30);
        SendMouse(canvas, 0x0200, 1, inkPoint.X + 30, inkPoint.Y);
        await Task.Delay(30);
        SendMouse(canvas, 0x0202, 0, inkPoint.X + 60, inkPoint.Y);
        for (var attempt = 0; attempt < 10 && !undo.IsEnabled; ++attempt)
            await Task.Delay(100);
        Require(undo.IsEnabled, "The canvas committed the test stroke.");

        foreach (var button in buttons.Skip(1).Take(5))
        {
            RequireToolbarHit(toolbarHwnd, button);
            button.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent));
            Require(button.ReadLocalValue(Control.BackgroundProperty) != DependencyProperty.UnsetValue,
                "Switch tool after drawing: " + AutomationProperties.GetName(button));
        }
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

    private static void SendMouse(IntPtr window, uint message, int buttons, int x, int y)
    {
        SendMessage(window, message, new IntPtr(buttons), new IntPtr((y << 16) | (x & 0xffff)));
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
    [DllImport("user32.dll")] private static extern bool ScreenToClient(IntPtr window, ref NativePoint point);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern IntPtr SendMessage(IntPtr window, uint message, IntPtr wParam, IntPtr lParam);
}
