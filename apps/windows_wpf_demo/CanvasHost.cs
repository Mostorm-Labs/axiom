using System.Runtime.InteropServices;
using System.Windows.Interop;
using System.Windows.Threading;

namespace AxiomWpfDemo;

internal sealed class CanvasHost : HwndHost
{
    internal AxiomSession? Session { get; private set; }
    internal Action? PointerDown { get; set; }
    internal Func<bool>? EscapeMenu { get; set; }

    protected override HandleRef BuildWindowCore(HandleRef hwndParent)
    {
        Session = new AxiomSession(hwndParent.Handle);
        return new HandleRef(this, Session.Canvas);
    }

    protected override void DestroyWindowCore(HandleRef hwnd)
    {
        Session?.Dispose();
        Session = null;
    }

    protected override IntPtr WndProc(IntPtr hwnd, int message, IntPtr wParam, IntPtr lParam, ref bool handled)
    {
        const int mouseLeftDown = 0x0201, mouseRightDown = 0x0204, mouseMiddleDown = 0x0207;
        const int mouseLeftDoubleClick = 0x0203, pointerDown = 0x0246, keyDown = 0x0100, escape = 0x1B;

        // The original packet continues into the SDK window. Dismissal runs after its window procedure.
        if (message is mouseLeftDown or mouseRightDown or mouseMiddleDown or mouseLeftDoubleClick or pointerDown
            && PointerDown is { } dismiss)
            Dispatcher.BeginInvoke(DispatcherPriority.Input, dismiss);
        else if (message == keyDown && wParam.ToInt32() == escape && EscapeMenu?.Invoke() == true)
        {
            handled = true;
            return IntPtr.Zero;
        }
        return base.WndProc(hwnd, message, wParam, lParam, ref handled);
    }
}
