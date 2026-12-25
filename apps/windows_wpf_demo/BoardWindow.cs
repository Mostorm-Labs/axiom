using System.ComponentModel;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Threading;

namespace AxiomWpfDemo;

internal sealed partial class BoardWindow : Window
{
    private enum Dock { Identity, Tools, Header, Navigation, Brushes, Page, Selection, Menu }
    private enum Menu { None, Board, Shape, Select, Insert, Tools, Parameters, Brush, Eraser, Zoom, Map, Page,
        Background, Fill, Stroke, Appearance, Actions }

    private readonly record struct View(string Generation, string SelectionRevision, string PresentedGeneration, int Tool, int Shape,
        int SelectionMode, int EraserMode, bool Creating, bool HasSelection, bool Writing, bool EditingText,
        bool CanUndo, bool CanRedo, double Scale, double X, double Y, double Width, double Height);

    private readonly DemoArtwork artwork;
    private readonly CanvasHost canvas = new();
    private readonly Grid viewport = new() { Background = Brushes.White };
    private readonly DispatcherTimer update;
    private readonly Dictionary<Dock, FloatingChrome> docks = new();
    private readonly Dictionary<Dock, Rect> positions = new();
    private readonly Dictionary<Menu, Button> triggers = new();
    private readonly Dictionary<string, (Color Color, double Width)> brushPreferences = new();
    private BrushOption[] brushes = Array.Empty<BrushOption>();
    private BrushOption? activeBrush;
    private Color inkColor = DemoArtwork.ParseColor("#103EDB");
    private double inkWidth;
    private View view;
    private JsonElement selection;
    private JsonElement appearance;
    private Menu activeMenu;
    private Dock menuDock;
    private Size menuSize;
    private bool menuDirty, selectionDirty, layoutScheduled, chromeDirty = true, closing;
    private bool dark;
    private string boardName = "无名称";
    private int cell;
    private bool navCompact;
    private AxiomSession Sdk => canvas.Session ?? throw new InvalidOperationException("画布尚未初始化。");

    internal BoardWindow(DemoArtwork artwork)
    {
        this.artwork = artwork;
        Title = "Axiom WPF Demo";
        WindowStartupLocation = WindowStartupLocation.CenterScreen;
        Width = Math.Min(1360, SystemParameters.WorkArea.Width * 0.96);
        Height = Math.Min(880, SystemParameters.WorkArea.Height * 0.93);
        MinWidth = 444;
        MinHeight = 360;
        UseLayoutRounding = true;
        SnapsToDevicePixels = true;
        Content = viewport;
        viewport.Children.Add(canvas);
        canvas.PointerDown = () => DismissMenu();
        canvas.EscapeMenu = () =>
        {
            if (activeMenu == Menu.None)
                return false;
            Dispatcher.BeginInvoke((Action)DismissMenu);
            return true;
        };
        PreviewKeyDown += (_, args) =>
        {
            if (args.Key == Key.Escape && activeMenu != Menu.None)
            {
                DismissMenu();
                args.Handled = true;
            }
        };

        viewport.SizeChanged += (_, _) => QueueLayout();
        LocationChanged += (_, _) => QueueLayout();
        StateChanged += (_, _) => QueueLayout();
        DpiChanged += (_, _) =>
        {
            // HwndHost sizes the physical child. Refresh the logical mapping after that layout.
            Dispatcher.BeginInvoke(DispatcherPriority.Loaded, (Action)(() =>
            {
                if (canvas.Session is not null && !closing && WindowState != WindowState.Minimized)
                    Run(() =>
                    {
                        var dpi = VisualTreeHelper.GetDpi(viewport);
                        Sdk.Call(new { command = "resize", width = viewport.ActualWidth, height = viewport.ActualHeight,
                            dpr = dpi.DpiScaleX });
                    }, dismiss: false);
            }));
            QueueLayout();
        };
        update = new DispatcherTimer(DispatcherPriority.Background) { Interval = TimeSpan.FromMilliseconds(40) };
        update.Tick += (_, _) => Refresh();
        Loaded += (_, _) =>
        {
            try { InitializeBoard(); }
            catch (Exception error)
            {
                Console.Error.WriteLine(error);
                MessageBox.Show(this, error.Message, Title, MessageBoxButton.OK, MessageBoxImage.Error);
                Close();
            }
        };
        Closing += CloseBoard;
    }

    private void InitializeBoard()
    {
        if (docks.Count != 0)
            return;
        foreach (var dock in Enum.GetValues<Dock>())
        {
            docks.Add(dock, new FloatingChrome(this, dock switch
            {
                Dock.Identity => "画板", Dock.Tools => "绘图工具栏", Dock.Header => "画板设置",
                Dock.Navigation => "画板导航", Dock.Brushes => "画笔托盘", Dock.Page => "分页",
                Dock.Selection => "选区工具栏", _ => "Axiom 菜单"
            }, dock == Dock.Menu));
        }

        // The temporary Demo owns its own local, single-user document.
        Sdk.Call(new { command = "multi", action = "permission", mode = 1 });
        var presets = Sdk.Read("presets").EnumerateArray().ToLookup(value => value.GetProperty("profileId").GetString());
        brushes = artwork.Brushes.Select(brush =>
            presets[brush.ProfileId].Select(value => brush with { Revision = value.GetProperty("revision").GetInt32() })
                .OrderByDescending(value => value.Revision == brush.Revision).ThenByDescending(value => value.Revision)
                .FirstOrDefault()).OfType<BrushOption>().ToArray();
        activeBrush = brushes.FirstOrDefault();
        if (activeBrush is not null)
        {
            Sdk.Control(new { command = "control", kind = "preset", profileId = activeBrush.ProfileId, revision = activeBrush.Revision });
            Sdk.Control(new { command = "control", kind = "ink", color = Rgba(inkColor) });
        }
        UpdateBrushReadback();
        Refresh();
        update.Start();
    }

    private void Refresh()
    {
        if (canvas.Session is null || closing || WindowState == WindowState.Minimized)
            return;
        var state = Sdk.Read("state");
        var camera = state.GetProperty("camera");
        var surface = state.GetProperty("surface");
        var current = new View(
            state.GetProperty("generation").GetString()!, state.GetProperty("selectionRevision").GetString()!,
            state.GetProperty("lastCommit").GetProperty("presentedGeneration").GetString()!,
            state.GetProperty("tool").GetInt32(), state.GetProperty("shape").GetInt32(),
            state.GetProperty("selectionMode").GetInt32(), state.GetProperty("eraserMode").GetInt32(),
            state.GetProperty("creationMode").GetBoolean(), state.GetProperty("selected").GetArrayLength() != 0,
            state.GetProperty("activeContacts").GetInt32() != 0,
            state.GetProperty("text").GetProperty("phase").GetInt32() != 0,
            state.GetProperty("canUndo").GetBoolean(), state.GetProperty("canRedo").GetBoolean(),
            camera.GetProperty("scale").GetDouble(), camera.GetProperty("x").GetDouble(), camera.GetProperty("y").GetDouble(),
            surface.GetProperty("width").GetDouble(), surface.GetProperty("height").GetDouble());
        if (current != view)
        {
            if (current.Generation != view.Generation || current.SelectionRevision != view.SelectionRevision ||
                current.PresentedGeneration != view.PresentedGeneration || current.Writing != view.Writing ||
                current.EditingText != view.EditingText)
            {
                if (current.SelectionRevision != view.SelectionRevision && menuDock == Dock.Selection)
                    DismissMenu();
                selection = current.HasSelection ? Sdk.Read("selection") : default;
                appearance = current.HasSelection
                    ? Sdk.Call(new { command = "appearance", action = "read" }).GetProperty("value") : default;
                selectionDirty = true;
                menuDirty |= menuDock == Dock.Selection;
            }
            chromeDirty |= (current.Tool, current.Creating, current.Shape, current.CanUndo, current.CanRedo, current.Scale)
                != (view.Tool, view.Creating, view.Shape, view.CanUndo, view.CanRedo, view.Scale);
            view = current;
            QueueLayout();
        }
    }

    private void Run(Action action, bool dismiss = true)
    {
        if (dismiss)
            DismissMenu();
        try
        {
            action();
            Refresh();
        }
        catch (InvalidOperationException error)
        {
            MessageBox.Show(this, error.Message, Title, MessageBoxButton.OK, MessageBoxImage.Information);
        }
        QueueLayout();
    }

    private void CloseBoard(object? sender, CancelEventArgs args)
    {
        if (canvas.Session?.TryClose() == false)
        {
            args.Cancel = true;
            var retry = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(100) };
            retry.Tick += (_, _) => { retry.Stop(); Close(); };
            retry.Start();
            return;
        }
        closing = true;
        update.Stop();
    }

    private void DismissMenu()
    {
        if (activeMenu == Menu.None)
            return;
        activeMenu = Menu.None;
        docks[Dock.Menu].Conceal();
        chromeDirty = selectionDirty = true;
        QueueLayout();
    }

    private void ShowMenu(Dock dock, Menu menu)
    {
        if (activeMenu == menu)
        {
            DismissMenu();
            return;
        }
        activeMenu = menu;
        menuDock = dock;
        menuDirty = chromeDirty = selectionDirty = true;
        QueueLayout();
    }

    private void SelectTool(int tool) => Run(() => Sdk.Control("tool", tool));
    private void SelectShape(int shape) => Run(() =>
    {
        Sdk.Call(new { command = "appearance", action = "defaults", patch = artwork.CreationStyle(shape) });
        Sdk.Control("shape", shape);
    });

    private void ChooseBrush(BrushOption brush) => Run(() =>
    {
        if (activeBrush is not null)
            brushPreferences[activeBrush.Id] = (inkColor, inkWidth);
        Sdk.Control(new { command = "control", kind = "preset", profileId = brush.ProfileId, revision = brush.Revision });
        activeBrush = brush;
        if (brushPreferences.TryGetValue(brush.Id, out var value))
            Sdk.Control(new { command = "control", kind = "ink", color = Rgba(value.Color), size = value.Width });
        else
            Sdk.Control(new { command = "control", kind = "ink", color = Rgba(inkColor) });
        Sdk.Control("tool", 0);
        UpdateBrushReadback();
    });

    private void UpdateBrushReadback()
    {
        var config = Sdk.Read("readInkBrush");
        if (config.ValueKind == JsonValueKind.Object)
        {
            inkColor = ReadColor(config.GetProperty("color"));
            inkWidth = config.GetProperty("size").GetDouble();
        }
        chromeDirty = true;
    }

    private void Zoom(double scale) => Run(() => Sdk.Control(new
    {
        command = "control", kind = "zoom", x = view.Width / 2, y = view.Height / 2, scale
    }));

    private static double[] Rgba(Color color) => new[] { color.R / 255.0, color.G / 255.0, color.B / 255.0, color.A / 255.0 };

    private static Color ReadColor(JsonElement color)
    {
        static byte Channel(JsonElement value) => (byte)Math.Clamp(Math.Round(value.GetDouble() * 255), 0, 255);
        return Color.FromArgb(Channel(color[3]), Channel(color[0]), Channel(color[1]), Channel(color[2]));
    }

    private Brush Paint(string role) => DemoArtwork.Paint(artwork.Theme(dark, role));
}
