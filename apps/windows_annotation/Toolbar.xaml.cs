using System;
using System.ComponentModel;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Threading;

namespace AxiomAnnotation
{
    public partial class Toolbar : Window
    {
        // The old toolbar's 8-DIP chisel drew about 6.6 DIP across a straight stroke.
        private const double MarkerWidth = 13.2;
        private const double RoundPenWidth = 6.6;
        private readonly DispatcherTimer stateTimer = new DispatcherTimer(DispatcherPriority.Background)
            { Interval = TimeSpan.FromMilliseconds(125) };
        private readonly DispatcherTimer feedbackTimer = new DispatcherTimer
            { Interval = TimeSpan.FromSeconds(2.5) };
        private readonly ToolTip feedback = new ToolTip { Placement = PlacementMode.Top, StaysOpen = true };
        private readonly SolidColorBrush activeFill = new SolidColorBrush(Color.FromRgb(39, 85, 150));
        private readonly SolidColorBrush activeBorder = new SolidColorBrush(Color.FromRgb(106, 164, 253));
        private AnnotationSession session;
        private IntPtr owner;
        private HwndSource source;
        private Desktop.MonitorLayout monitor;
        private DispatcherOperation displayRefresh;
        private Button activeButton;
        private Button activeColorButton;
        private bool waitingToClose;

        public Toolbar()
        {
            InitializeComponent();
            Loaded += Start;
            SizeChanged += (sender, args) => QueueDisplayRefresh();
            DpiChanged += (sender, args) => QueueDisplayRefresh();
            PreviewKeyDown += HandleEscape;
            stateTimer.Tick += UpdateState;
            feedbackTimer.Tick += (sender, args) =>
            {
                feedbackTimer.Stop();
                feedback.IsOpen = false;
            };
        }

        private void Start(object sender, RoutedEventArgs args)
        {
            Loaded -= Start;
            try
            {
                monitor = Desktop.MonitorAtCursor();
                owner = Desktop.CreateOwner(monitor.Bounds);
                session = new AnnotationSession(owner);
                SetBrush(RoundPen);
                SetInk((SolidColorBrush)RedColor.Content);
                MarkActive(ref activeColorButton, RedColor);
                ReadHistory();

                source = (HwndSource)PresentationSource.FromVisual(this);
                // Windows keeps an owned toolbar above its canvas when pen input activates the canvas.
                new WindowInteropHelper(this).Owner = session.Canvas;
                source.AddHook(WindowMessage);
                ComponentDispatcher.ThreadPreprocessMessage += CanvasKey;
                RefreshDisplay();
                stateTimer.Start();
            }
            catch (Exception error)
            {
                MessageBox.Show(this, error.Message, "无法启动 Axiom 批注笔", MessageBoxButton.OK, MessageBoxImage.Error);
                Close();
            }
        }

        private IntPtr WindowMessage(IntPtr window, int message, IntPtr wParam, IntPtr lParam, ref bool handled)
        {
            const int DisplayChanged = 0x007E;
            const int SettingChanged = 0x001A;
            if (message == DisplayChanged || message == SettingChanged)
                QueueDisplayRefresh();
            return IntPtr.Zero;
        }

        private void QueueDisplayRefresh()
        {
            if (source == null || source.IsDisposed || waitingToClose || displayRefresh != null) return;
            displayRefresh = Dispatcher.BeginInvoke(DispatcherPriority.Loaded, new Action(() =>
            {
                displayRefresh = null;
                if (session == null || source.IsDisposed || waitingToClose) return;
                try { RefreshDisplay(); }
                catch (Win32Exception error) { ShowFeedback(ExportButton, error.Message); }
            }));
        }

        private void RefreshDisplay()
        {
            monitor = Desktop.RefreshMonitor(monitor);
            Desktop.PositionCanvas(session.Canvas, monitor.Bounds);
            PlaceToolbar();
        }

        private void PlaceToolbar()
        {
            var dpi = VisualTreeHelper.GetDpi(this).DpiScaleX;
            ToolButtons.Measure(new Size(double.PositiveInfinity, double.PositiveInfinity));
            var paletteWidth = ToolButtons.DesiredSize.Width + Palette.Padding.Left + Palette.Padding.Right +
                               Palette.BorderThickness.Left + Palette.BorderThickness.Right;
            var scale = Desktop.ToolbarScale(monitor.WorkArea.Width, dpi, paletteWidth,
                Palette.Margin.Left + Palette.Margin.Right);
            var existing = Palette.LayoutTransform as ScaleTransform;
            if (Math.Abs((existing?.ScaleX ?? 1) - scale) > 0.001)
            {
                var transform = new ScaleTransform(scale, scale);
                Palette.LayoutTransform = transform;
                ColorPickerChrome.LayoutTransform = transform;
            }
            Desktop.PositionToolbar(source.Handle, monitor.WorkArea);
        }

        private void CanvasKey(ref MSG message, ref bool handled)
        {
            const int KeyDown = 0x0100;
            const int Escape = 0x1B;
            if (session == null || message.hwnd != session.Canvas || message.message != KeyDown || message.wParam.ToInt32() != Escape)
                return;
            handled = true;
            Dispatcher.BeginInvoke(new Action(Close));
        }

        private void ChooseColor(object sender, RoutedEventArgs args)
            => Run((Button)sender, () => ColorPicker.IsOpen = true);

        private void FocusColorChoice(object sender, EventArgs args) => activeColorButton?.Focus();

        private void HandleEscape(object sender, KeyEventArgs args)
        {
            if (args.Key != Key.Escape) return;
            args.Handled = true;
            if (ColorPicker.IsOpen)
            {
                ColorPicker.IsOpen = false;
                ColorButton.Focus();
            }
            else Close();
        }

        private void SelectColor(object sender, RoutedEventArgs args)
        {
            var button = (Button)sender;
            ColorPicker.IsOpen = false;
            Run(ColorButton, () =>
            {
                SetInk((SolidColorBrush)button.Content);
                MarkActive(ref activeColorButton, button);
            });
        }

        private void SetInk(SolidColorBrush brush)
        {
            var color = brush.Color;
            session.Control(new { command = "control", kind = "ink", color = new[] { color.R / 255.0, color.G / 255.0, color.B / 255.0, 1.0 } });
            ColorSwatch.Fill = brush;
        }

        private void SelectBrush(object sender, RoutedEventArgs args)
        {
            var button = (Button)sender;
            Run(button, () => SetBrush(button));
        }

        private void SetBrush(Button button)
        {
            session.SelectBrush((string)button.Tag);
            var marker = button == MarkerPen;
            if (marker || button == RoundPen)
            {
                // The marker's preset provides translucent paint and flat ends.
                // A circular support gives each brush a constant committed width.
                session.Control(new
                {
                    command = "control", kind = "inkBrush",
                    value = new
                    {
                        family = marker ? 2 : 1,
                        size = marker ? MarkerWidth : RoundPenWidth,
                        opacity = marker ? 0.45 : 1,
                        markerFlatness = 1
                    }
                });
            }
            MarkActive(ref activeButton, button);
        }

        private void SelectEraser(object sender, RoutedEventArgs args)
        {
            var button = (Button)sender;
            Run(button, () =>
            {
                session.Control(new { command = "control", kind = "eraser", mode = 1 });
                MarkActive(ref activeButton, button);
            });
        }

        private void MarkActive(ref Button active, Button button)
        {
            if (active != null)
            {
                active.ClearValue(BackgroundProperty);
                active.ClearValue(BorderBrushProperty);
            }
            active = button;
            active.Background = activeFill;
            active.BorderBrush = activeBorder;
        }

        private void EditCanvas(object sender, RoutedEventArgs args)
        {
            var button = (Button)sender;
            Run(button, () =>
            {
                session.Control(new { command = "control", kind = (string)button.Tag });
                ReadHistory();
            });
        }

        private void ReadHistory()
        {
            var state = session.ReadState();
            UndoButton.IsEnabled = (bool)state["canUndo"];
            RedoButton.IsEnabled = (bool)state["canRedo"];
            ClearButton.IsEnabled = Convert.ToInt32(state["objects"]) > 0 && Convert.ToInt32(state["activeContacts"]) == 0;
        }

        private void UpdateState(object sender, EventArgs args)
        {
            if (waitingToClose)
            {
                Close();
                return;
            }
            try { ReadHistory(); }
            catch (Exception error)
            {
                stateTimer.Stop();
                ShowFeedback(UndoButton, error.Message);
            }
        }

        private void Export(object sender, RoutedEventArgs args)
        {
            Run(ExportButton, () =>
            {
                feedback.IsOpen = false;
                RefreshDisplay();
                var bounds = monitor.Bounds;
                session.Present();
                string path;
                Hide();
                try { path = Desktop.SaveMonitorPng(bounds); }
                finally { Show(); QueueDisplayRefresh(); }
                ShowFeedback(ExportButton, "已保存到「图片」\n" + System.IO.Path.GetFileName(path));
            });
        }

        private void Run(Button button, Action command)
        {
            if (session == null || waitingToClose) return;
            try { command(); }
            catch (Exception error) { ShowFeedback(button, error.Message); }
        }

        private void ShowFeedback(Button button, string message)
        {
            feedback.IsOpen = false;
            feedback.PlacementTarget = button;
            feedback.Content = message;
            feedback.IsOpen = true;
            feedbackTimer.Stop();
            feedbackTimer.Start();
        }

        private void Exit(object sender, RoutedEventArgs args) => Close();

        protected override void OnClosing(CancelEventArgs args)
        {
            base.OnClosing(args);
            if (args.Cancel || session == null) return;
            ColorPicker.IsOpen = false;
            try
            {
                // The SDK destroys its canvas during close. Let WPF close its own window.
                var window = new WindowInteropHelper(this);
                window.Owner = IntPtr.Zero;
                if (session.TryClose()) return;
                window.Owner = session.Canvas;
                args.Cancel = true;
                waitingToClose = true;
                Palette.IsEnabled = false;
                stateTimer.Start();
            }
            catch (InvalidOperationException error)
            {
                System.Diagnostics.Trace.WriteLine(error);
                // This temporary document has no persistence subscriber to drain.
                // OnClosed will abandon the handle if controlled close failed.
            }
        }

        protected override void OnClosed(EventArgs args)
        {
            displayRefresh?.Abort();
            stateTimer.Stop();
            feedbackTimer.Stop();
            feedback.IsOpen = false;
            ComponentDispatcher.ThreadPreprocessMessage -= CanvasKey;
            try { session?.Dispose(); }
            finally
            {
                session = null;
                if (owner != IntPtr.Zero) Desktop.DestroyWindow(owner);
                base.OnClosed(args);
            }
        }
    }
}
