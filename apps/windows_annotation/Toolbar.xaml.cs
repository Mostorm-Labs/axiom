using System;
using System.ComponentModel;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Threading;
using Forms = System.Windows.Forms;

namespace AxiomAnnotation
{
    public partial class Toolbar : Window
    {
        private readonly DispatcherTimer stateTimer = new DispatcherTimer(DispatcherPriority.Background)
            { Interval = TimeSpan.FromMilliseconds(125) };
        private readonly DispatcherTimer feedbackTimer = new DispatcherTimer
            { Interval = TimeSpan.FromSeconds(2.5) };
        private readonly ToolTip feedback = new ToolTip { Placement = PlacementMode.Top, StaysOpen = true };
        private readonly SolidColorBrush activeFill = new SolidColorBrush(Color.FromRgb(39, 85, 150));
        private readonly SolidColorBrush activeBorder = new SolidColorBrush(Color.FromRgb(106, 164, 253));
        private Color ink = Color.FromRgb(64, 137, 253);
        private AnnotationSession session;
        private IntPtr owner;
        private HwndSource source;
        private Desktop.MonitorLayout monitor;
        private DispatcherOperation displayRefresh;
        private Button activeButton;
        private bool waitingToClose;

        public Toolbar()
        {
            InitializeComponent();
            Loaded += Start;
            SizeChanged += (sender, args) => QueueDisplayRefresh();
            DpiChanged += (sender, args) => QueueDisplayRefresh();
            PreviewKeyDown += (sender, args) =>
            {
                if (args.Key != Key.Escape) return;
                args.Handled = true;
                Close();
            };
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
                SetInk(ink);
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
            var scale = Desktop.ToolbarScale(monitor.WorkArea.Width, dpi, Palette.Width,
                Palette.Margin.Left + Palette.Margin.Right);
            var existing = Palette.LayoutTransform as ScaleTransform;
            if (existing == null || Math.Abs(existing.ScaleX - scale) > 0.001)
                Palette.LayoutTransform = new ScaleTransform(scale, scale);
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
        {
            Run((Button)sender, () =>
            {
                using (var dialog = new Forms.ColorDialog
                {
                    Color = System.Drawing.Color.FromArgb(ink.R, ink.G, ink.B),
                    AnyColor = true,
                    SolidColorOnly = true,
                })
                {
                    Desktop.EnableWindow(session.Canvas, false);
                    try
                    {
                        if (dialog.ShowDialog(new DialogOwner(source.Handle)) == Forms.DialogResult.OK)
                            SetInk(Color.FromRgb(dialog.Color.R, dialog.Color.G, dialog.Color.B));
                    }
                    finally { Desktop.EnableWindow(session.Canvas, true); }
                }
            });
        }

        private void SetInk(Color color)
        {
            session.Control(new { command = "control", kind = "ink", color = new[] { color.R / 255.0, color.G / 255.0, color.B / 255.0, 1.0 } });
            ink = color;
            ColorSwatch.Fill = new SolidColorBrush(color);
        }

        private void SelectBrush(object sender, RoutedEventArgs args)
        {
            var button = (Button)sender;
            Run(button, () => SetBrush(button));
        }

        private void SetBrush(Button button)
        {
            session.SelectBrush((string)button.Tag);
            MarkActive(button);
        }

        private void SelectEraser(object sender, RoutedEventArgs args)
        {
            var button = (Button)sender;
            Run(button, () =>
            {
                session.Control(new { command = "control", kind = "eraser", mode = 1 });
                MarkActive(button);
            });
        }

        private void MarkActive(Button button)
        {
            if (activeButton != null)
            {
                activeButton.ClearValue(BackgroundProperty);
                activeButton.ClearValue(BorderBrushProperty);
            }
            activeButton = button;
            activeButton.Background = activeFill;
            activeButton.BorderBrush = activeBorder;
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

        private sealed class DialogOwner : Forms.IWin32Window
        {
            internal DialogOwner(IntPtr handle) { Handle = handle; }
            public IntPtr Handle { get; }
        }

        protected override void OnClosing(CancelEventArgs args)
        {
            base.OnClosing(args);
            if (args.Cancel || session == null) return;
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
