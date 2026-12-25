using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Effects;

namespace AxiomWpfDemo;

// WPF elements in the main visual tree would sit behind the SDK's child HWND.
// Each rail and menu gets an owned, non-activating HWND around its own content.
internal sealed class FloatingChrome : Window
{
    private const int Shadow = 9;
    private const uint NoSize = 0x0001, NoZOrder = 0x0004, NoActivate = 0x0010;
    private readonly Border plate;
    private (int X, int Y, int Width, int Height)? lastPlacement;

    internal FloatingChrome(Window owner, string name, bool panel = false)
    {
        Owner = owner;
        Title = name;
        WindowStyle = WindowStyle.None;
        ResizeMode = ResizeMode.NoResize;
        AllowsTransparency = true;
        Background = Brushes.Transparent;
        ShowInTaskbar = false;
        ShowActivated = false;
        WindowStartupLocation = WindowStartupLocation.Manual;
        Width = Height = 2 * Shadow + 1;

        plate = new Border
        {
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(panel ? 16 : 32),
            Effect = new DropShadowEffect { Color = Color.FromRgb(21, 29, 46), BlurRadius = 13, ShadowDepth = 3, Opacity = 0.26 },
            UseLayoutRounding = true
        };
        Content = new Border { Padding = new Thickness(Shadow), Child = plate };
    }

    internal void SetContent(UIElement content, Brush surface, Brush edge, Thickness padding)
    {
        plate.Background = surface;
        plate.BorderBrush = edge;
        plate.Padding = padding;
        plate.Child = content;
    }

    internal Size MeasureContent(double maxWidth)
    {
        plate.Measure(new Size(maxWidth, double.PositiveInfinity));
        return plate.DesiredSize;
    }

    internal void Place(FrameworkElement viewport, Rect rect)
    {
        if (rect.IsEmpty || rect.Width <= 0 || rect.Height <= 0)
        {
            Conceal();
            return;
        }

        var point = viewport.PointToScreen(rect.TopLeft);
        var dpi = VisualTreeHelper.GetDpi(viewport);
        var placement = (
            X: (int)Math.Round(point.X - Shadow * dpi.DpiScaleX),
            Y: (int)Math.Round(point.Y - Shadow * dpi.DpiScaleY),
            Width: (int)Math.Round((rect.Width + 2 * Shadow) * dpi.DpiScaleX),
            Height: (int)Math.Round((rect.Height + 2 * Shadow) * dpi.DpiScaleY));
        if (lastPlacement == placement && IsVisible)
            return;
        lastPlacement = placement;
        Width = rect.Width + 2 * Shadow;
        Height = rect.Height + 2 * Shadow;
        var hwnd = new WindowInteropHelper(this).EnsureHandle();
        SetWindowPos(hwnd, IntPtr.Zero, placement.X, placement.Y, placement.Width, placement.Height, NoActivate | NoZOrder);
        if (!IsVisible)
        {
            Show();
            SetWindowPos(hwnd, IntPtr.Zero, placement.X, placement.Y, 0, 0, NoActivate | NoSize | NoZOrder);
        }
    }

    internal void Conceal()
    {
        if (IsVisible)
            Hide();
        lastPlacement = null;
    }

    protected override void OnSourceInitialized(EventArgs e)
    {
        base.OnSourceInitialized(e);
        var hwnd = new WindowInteropHelper(this).Handle;
        const int extendedStyle = -20, toolWindow = 0x80, noActivate = 0x08000000;
        var style = GetWindowLongPtr(hwnd, extendedStyle).ToInt64();
        SetWindowLongPtr(hwnd, extendedStyle, new IntPtr(style | toolWindow | noActivate));
        HwndSource.FromHwnd(hwnd).AddHook(HitTest);
    }

    private IntPtr HitTest(IntPtr hwnd, int message, IntPtr wParam, IntPtr lParam, ref bool handled)
    {
        const int hitTest = 0x0084, mouseActivate = 0x0021, transparent = -1, noActivate = 3;
        if (message == mouseActivate)
        {
            handled = true;
            return new IntPtr(noActivate);
        }
        if (message == hitTest && IsVisible)
        {
            var position = lParam.ToInt64();
            var point = plate.PointFromScreen(new Point((short)position, (short)(position >> 16)));
            var bounds = new Rect(plate.RenderSize);
            var radiusX = Math.Min(plate.CornerRadius.TopLeft, bounds.Width / 2);
            var radiusY = Math.Min(plate.CornerRadius.TopLeft, bounds.Height / 2);
            if (!new RectangleGeometry(bounds, radiusX, radiusY).FillContains(point))
            {
                handled = true;
                return new IntPtr(transparent);
            }
        }
        return IntPtr.Zero;
    }

    [DllImport("user32.dll", EntryPoint = "GetWindowLongPtrW")]
    private static extern IntPtr GetWindowLongPtr(IntPtr hwnd, int index);
    [DllImport("user32.dll", EntryPoint = "SetWindowLongPtrW")]
    private static extern IntPtr SetWindowLongPtr(IntPtr hwnd, int index, IntPtr value);
    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool SetWindowPos(IntPtr hwnd, IntPtr after, int x, int y, int width, int height, uint flags);
}
