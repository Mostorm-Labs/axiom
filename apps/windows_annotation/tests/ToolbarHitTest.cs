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
        var clear = (Button)toolbar.FindName("ClearButton");
        foreach (var button in buttons)
            RequireToolbarHit(toolbarHwnd, button);

        await DrawMouse(canvas, inkPoint);
        await WaitUntil(() => clear.IsEnabled, "The canvas committed the fountain-pen stroke.");
        Require(undo.IsEnabled, "The canvas committed the test stroke.");

        foreach (var button in buttons.Skip(1).Take(5))
        {
            RequireToolbarHit(toolbarHwnd, button);
            button.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent));
            Require(button.ReadLocalValue(Control.BackgroundProperty) != DependencyProperty.UnsetValue,
                "Switch tool after drawing: " + AutomationProperties.GetName(button));
            if (ReferenceEquals(button, brushButtons[1]) || ReferenceEquals(button, brushButtons[3]))
            {
                clear.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent));
                Require(!clear.IsEnabled, "Clear before testing the newly selected brush.");
                await DrawMouse(canvas, inkPoint);
                await WaitUntil(() => clear.IsEnabled, "Commit a stroke with " + AutomationProperties.GetName(button));
            }
        }
        await DrawMouse(canvas, inkPoint);
        await WaitUntil(() => !clear.IsEnabled, "The object eraser receives mouse input after Windows Ink.");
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

    private static async Task DrawMouse(IntPtr canvas, NativePoint start)
    {
        // Use system input so Windows Ink sees the same input route as a real
        // mouse. Sending WM_LBUTTON messages would bypass the InkPresenter.
        Require(WindowFromPoint(start) == canvas && SetCursorPos(start.X, start.Y), "Move the mouse to the canvas.");
        await Task.Delay(25);
        mouse_event(0x0002, 0, 0, 0, IntPtr.Zero);
        try
        {
            for (var offset = 5; offset <= 60; offset += 5)
            {
                await Task.Delay(12);
                Require(SetCursorPos(start.X + offset, start.Y), "Move the mouse along the canvas.");
            }
        }
        finally { mouse_event(0x0004, 0, 0, 0, IntPtr.Zero); }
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
    [DllImport("user32.dll")] private static extern void mouse_event(uint flags, uint dx, uint dy, uint data, IntPtr extraInfo);
}
