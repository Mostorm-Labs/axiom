using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Shapes;
using System.Windows.Threading;
using Microsoft.Win32;

namespace AxiomWpfDemo;

internal sealed partial class BoardWindow
{
    private ScrollViewer? menuScroller;

    private void MeasureMenu(double width, double height)
    {
        if (menuDirty || menuScroller is null)
        {
            menuScroller = new ScrollViewer
            {
                Content = BuildMenu(),
                VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
                HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled,
                CanContentScroll = false
            };
            SetDock(Dock.Menu, menuScroller, PanelPadding);
            menuDirty = false;
        }
        menuScroller.Width = Math.Max(1, Math.Min(width - 18, 5 * cell + 4));
        menuScroller.MaxHeight = Math.Max(1, height - 18);
        menuSize = docks[Dock.Menu].MeasureContent(width);
    }

    private StackPanel BuildMenu()
    {
        var panel = new StackPanel();
        switch (activeMenu)
        {
            case Menu.Shape:
                var choices = new UniformGrid { Columns = 4 };
                foreach (var shape in artwork.Shapes.Where(shape => shape.Id != "sticky"))
                    choices.Children.Add(IconButton(shape.Id, shape.Label, () => SelectShape(shape.ShapeCode),
                        active: view.Creating && view.Shape == shape.ShapeCode, iconSize: cell * 0.63));
                panel.Children.Add(choices);
                break;
            case Menu.Select:
                panel.Children.Add(MenuRow("点击选择", "select", () => SelectMode(0)));
                panel.Children.Add(MenuRow("框选", "selectBox", () => SelectMode(1)));
                panel.Children.Add(MenuRow("套索选择", "lasso", () => SelectMode(2)));
                break;
            case Menu.Insert:
                panel.Children.Add(MenuRow("图片", "image", ImportImage));
                panel.Children.Add(MenuRow("表格", "table", () => SelectShape(6)));
                panel.Children.Add(MenuRow("分区", "section", () => SelectShape(7)));
                break;
            case Menu.Tools:
                panel.Children.Add(MenuRow("对象橡皮擦", "eraser", () => ChooseEraser(1)));
                panel.Children.Add(MenuRow("局部橡皮擦", "eraser", () => ChooseEraser(2)));
                panel.Children.Add(MenuRow("背景", "appearance", () => ShowMenu(menuDock, Menu.Background)));
                break;
            case Menu.Parameters:
                panel.Children.Add(MenuRow("颜色与线宽", "ink", () => ShowMenu(Dock.Brushes, Menu.Brush)));
                panel.Children.Add(MenuRow("背景", "appearance", () => ShowMenu(Dock.Header, Menu.Background)));
                panel.Children.Add(MenuRow("适配画布", "fit", () => Run(() => Sdk.Control("fit"))));
                break;
            case Menu.Board:
                panel.Children.Add(MenuRow("重命名画板", "edit", RenameBoard));
                panel.Children.Add(MenuRow("背景", "appearance", () => ShowMenu(Dock.Identity, Menu.Background)));
                break;
            case Menu.Brush:
                var widths = new UniformGrid { Columns = 5 };
                foreach (var width in artwork.Widths(activeBrush?.Id ?? "round"))
                    widths.Children.Add(LabelButton(width.Label, cell, () => UpdateInk(null, width.Id),
                        active: Math.Abs(inkWidth - width.Id) < 0.01));
                panel.Children.Add(widths);
                panel.Children.Add(Palette(artwork.Ink, inkColor, false, color => UpdateInk(DemoArtwork.ParseColor(color), null)));
                break;
            case Menu.Eraser:
                panel.Children.Add(MenuRow("对象橡皮擦", "eraser", () => ChooseEraser(1), view.EraserMode == 1));
                panel.Children.Add(MenuRow("局部橡皮擦", "eraser", () => ChooseEraser(2), view.EraserMode == 2));
                break;
            case Menu.Zoom:
                var zoomLevel = new UniformGrid { Columns = 4 };
                foreach (var factor in new[] { 0.5, 0.67, 1.0, 2.0 })
                    zoomLevel.Children.Add(LabelButton($"{Math.Round(factor * 100)}%", cell + 6, () => Zoom(factor),
                        active: Math.Abs(view.Scale - factor) < 0.001));
                panel.Children.Add(zoomLevel);
                panel.Children.Add(MenuRow("适配画布", "fit", () => Run(() => Sdk.Control("fit"))));
                break;
            case Menu.Background:
                var background = Sdk.Read("background");
                foreach (var (mode, label) in new[] { ("plain", "纯色"), ("dots", "点阵"), ("grid", "方格线"),
                    ("parchment", "复古羊皮纸"), ("notebook", "白色笔记纸") })
                {
                    panel.Children.Add(MenuRow(label, "stroke", () => Run(() => Sdk.Control("background", new
                    {
                        mode, color = background.GetProperty("color"), patternColor = background.GetProperty("patternColor")
                    })), mode == background.GetProperty("mode").GetString()));
                }
                break;
            case Menu.Map:
                panel.Children.Add(BuildMap());
                break;
            case Menu.Page:
                panel.Children.Add(MenuRow(boardName, "page", DismissMenu, active: true));
                foreach (var section in Sdk.Read("readBoardOverview").GetProperty("sections").EnumerateArray())
                    panel.Children.Add(MenuRow(section.GetProperty("title").GetString() ?? "分区", "section",
                        () => Run(() => Sdk.Control(new { command = "control", kind = "fit", target = 2,
                            objectId = section.GetProperty("objectId") }))));
                break;
            case Menu.Fill:
                BuildFillMenu(panel);
                break;
            case Menu.Stroke:
                BuildStrokeMenu(panel);
                break;
            case Menu.Appearance:
                panel.Children.Add(OpacitySlider());
                break;
            case Menu.Actions:
                BuildActions(panel);
                break;
        }
        return panel;
    }

    private void BuildFillMenu(StackPanel panel)
    {
        var observation = appearance;
        var values = observation.GetProperty("values");
        var color = ReadColor(values.GetProperty("fill"));
        var kind = values.GetProperty("fillKind").GetString()!;
        panel.Children.Add(Palette(artwork.Fills, color, kind == "none", selected =>
            PatchAppearance(observation, selected == "none" ? new { fillKind = "none" } : (object)new
            {
                fill = Rgba(DemoArtwork.ParseColor(selected)), fillKind = kind == "none" ? "solid" : kind
            })));

        var patterns = new UniformGrid { Columns = 5, Margin = new Thickness(0, 3, 0, 0) };
        foreach (var (id, label) in new[] { ("none", "无填充"), ("solid", "实心"), ("hachure", "斜线"), ("crosshatch", "交叉线") })
            patterns.Children.Add(MakeButton(FillChip(id, color), label,
                () => PatchAppearance(observation, new { fillKind = id }), cell, cell, id == kind));
        panel.Children.Add(patterns);
        panel.Children.Add(OpacitySlider());
    }

    private void BuildStrokeMenu(StackPanel panel)
    {
        var observation = appearance;
        var values = observation.GetProperty("values");
        var color = ReadColor(values.GetProperty("stroke"));
        var enabled = values.GetProperty("strokeEnabled").GetBoolean();
        panel.Children.Add(Palette(artwork.Fills, color, !enabled, selected =>
            PatchAppearance(observation, selected == "none" ? new { strokeEnabled = false } : (object)new
            {
                stroke = Rgba(DemoArtwork.ParseColor(selected)), strokeEnabled = true
            })));
        var widths = new UniformGrid { Columns = 5, Margin = new Thickness(0, 3, 0, 0) };
        foreach (var width in new[] { 1, 2, 4, 6, 10 })
            widths.Children.Add(MakeButton(StrokeChip(color, width), $"线宽 {width}",
                () => PatchAppearance(observation, new { strokeWidth = width, strokeEnabled = true }), cell, cell,
                enabled && values.GetProperty("strokeWidth").GetDouble() == width));
        panel.Children.Add(widths);
    }

    private void BuildActions(StackPanel panel)
    {
        if (Can(1))
            panel.Children.Add(MenuRow("复制副本", "duplicate", () => Run(() =>
            {
                var stamp = Sdk.Call(new { command = "multi", action = "read" }).GetProperty("value").GetProperty("stamp");
                Sdk.Call(new { command = "clipboard", action = "duplicate", stamp });
            })));
        if (Can(4))
        {
            panel.Children.Add(MenuRow("置顶", "front", () => SelectionControl("order", true)));
            panel.Children.Add(MenuRow("置底", "back", () => SelectionControl("order", false)));
        }
        if (Can(2))
            panel.Children.Add(MenuRow("锁定", "lock", () => SelectionControl("lock", true)));
        if (Can(1))
            panel.Children.Add(MenuRow("删除", "delete", () => SelectionControl("delete")));
    }

    private void SelectionControl(string kind, bool flag = false)
    {
        var stamp = selection;
        Run(() => Sdk.Control(new
        {
            command = "control", kind, value = flag, front = flag,
            expectedGeneration = stamp.GetProperty("generation"), expectedSelectionRevision = stamp.GetProperty("selectionRevision")
        }));
    }

    private void PatchAppearance(JsonElement observation, object patch)
    {
        Run(() => Sdk.Call(new
        {
            command = "appearance", action = "patch", patch,
            stamp = observation.GetProperty("stamp"), eligible = observation.GetProperty("eligible")
        }), dismiss: false);
    }

    private Grid OpacitySlider()
    {
        var observation = appearance;
        var label = Label("透明度", 13);
        var slider = new Slider
        {
            Style = (Style)Application.Current.FindResource("OpacityTrack"),
            Minimum = 0, Maximum = 100, Value = observation.GetProperty("values").GetProperty("opacity").GetDouble() * 100,
            IsMoveToPointEnabled = true, Focusable = false, VerticalAlignment = VerticalAlignment.Center,
            Margin = new Thickness(6, 0, 6, 0)
        };
        AutomationProperties.SetName(slider, "透明度");
        var amount = Label($"{slider.Value:0}%", 13);
        slider.ValueChanged += (_, _) => amount.Text = $"{slider.Value:0}%";
        slider.PreviewMouseLeftButtonUp += (_, _) =>
            Dispatcher.BeginInvoke(DispatcherPriority.Input, (Action)(() => PatchAppearance(observation, new { opacity = slider.Value / 100 })));
        var row = new Grid { Height = 32, Margin = new Thickness(3, 5, 3, 1) };
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        row.ColumnDefinitions.Add(new ColumnDefinition());
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(39) });
        row.Children.Add(label);
        row.Children.Add(slider);
        row.Children.Add(amount);
        Grid.SetColumn(slider, 1);
        Grid.SetColumn(amount, 2);
        return row;
    }

    private UniformGrid Palette(IEnumerable<ColorOption> colors, Color current, bool none, Action<string> choose)
    {
        var grid = new UniformGrid { Columns = 5 };
        foreach (var color in colors)
        {
            var isNone = color.Id == "none";
            var value = isNone ? Colors.Transparent : DemoArtwork.ParseColor(color.Id);
            grid.Children.Add(MakeButton(isNone ? FillChip("none", value) : Swatch(value), color.Label,
                () => choose(color.Id), cell, cell, isNone ? none : !none && current == value));
        }
        return grid;
    }

    private Button MenuRow(string label, string icon, Action action, bool active = false)
    {
        var text = Label(label, 14);
        text.Margin = new Thickness(9, 0, 0, 0);
        var button = MakeButton(Horizontal(artwork.Icon(icon, 17, Paint("ink")), text), label, action, double.NaN, cell - 3, active);
        button.Padding = new Thickness(11, 0, 6, 0);
        button.HorizontalContentAlignment = HorizontalAlignment.Left;
        return button;
    }

    private void SelectMode(int mode) => Run(() =>
    {
        Sdk.Control("selectionMode", mode);
        Sdk.Control("tool", 1);
        chromeDirty = true;
    });

    private void ChooseEraser(int mode) => Run(() =>
    {
        Sdk.Control(new { command = "control", kind = "eraser", mode });
        Sdk.Control("tool", 2);
    });

    private void UpdateInk(Color? color, double? width)
    {
        Run(() =>
        {
            if (color.HasValue)
                Sdk.Control(new { command = "control", kind = "ink", color = Rgba(color.Value) });
            if (width.HasValue)
                Sdk.Control(new { command = "control", kind = "ink", size = width.Value });
            Sdk.Control("tool", 0);
            UpdateBrushReadback();
            menuDirty = true;
        }, dismiss: false);
    }

    private UIElement BuildMap()
    {
        var canvasSize = new Size(5 * cell - 3, 100);
        var map = new Canvas { Width = canvasSize.Width, Height = canvasSize.Height, Background = Paint("control"),
            ClipToBounds = true, Cursor = Cursors.Hand };
        var visible = new Rect(-view.X / view.Scale, -view.Y / view.Scale, view.Width / view.Scale, view.Height / view.Scale);
        var world = visible;
        var content = Sdk.Read("readBoardOverview").GetProperty("bounds");
        if (content.ValueKind == JsonValueKind.Array)
        {
            var board = new Rect(new Point(content[0].GetDouble(), content[1].GetDouble()),
                new Point(content[2].GetDouble(), content[3].GetDouble()));
            world.Union(board);
            var scale = Math.Min((canvasSize.Width - 14) / world.Width, (canvasSize.Height - 14) / world.Height);
            Draw(board, scale, Paint("edge"), Paint("muted"));
        }
        var factor = Math.Min((canvasSize.Width - 14) / world.Width, (canvasSize.Height - 14) / world.Height);
        Draw(visible, factor, Brushes.Transparent, Paint("selection"));
        map.MouseLeftButtonUp += (_, args) =>
        {
            var point = args.GetPosition(map);
            Run(() => Sdk.Control(new
            {
                command = "control", kind = "pan",
                x = view.Width / 2 - ((point.X - 7) / factor + world.X) * view.Scale - view.X,
                y = view.Height / 2 - ((point.Y - 7) / factor + world.Y) * view.Scale - view.Y
            }));
        };
        return map;

        void Draw(Rect box, double scale, Brush fill, Brush stroke)
        {
            var rectangle = new Rectangle { Width = Math.Max(1, box.Width * scale), Height = Math.Max(1, box.Height * scale),
                Fill = fill, Stroke = stroke, StrokeThickness = 1, RadiusX = 3, RadiusY = 3, IsHitTestVisible = false };
            Canvas.SetLeft(rectangle, 7 + (box.X - world.X) * scale);
            Canvas.SetTop(rectangle, 7 + (box.Y - world.Y) * scale);
            map.Children.Add(rectangle);
        }
    }

    private void ImportImage()
    {
        DismissMenu();
        var picker = new OpenFileDialog { Filter = "图片|*.png;*.jpg;*.jpeg;*.webp" };
        if (picker.ShowDialog(this) != true)
            return;
        Run(() =>
        {
            var mime = System.IO.Path.GetExtension(picker.FileName).ToLowerInvariant() switch
            {
                ".png" => "image/png", ".webp" => "image/webp", _ => "image/jpeg"
            };
            Sdk.Call(new { command = "image", action = "import", mime }, File.ReadAllBytes(picker.FileName));
        });
    }

    private void RenameBoard()
    {
        DismissMenu();
        var entry = new TextBox { Text = boardName, MaxLength = 64, FontSize = 16, Padding = new Thickness(7) };
        var confirm = new Button { Content = "确定", IsDefault = true, MinWidth = 64,
            HorizontalAlignment = HorizontalAlignment.Right, Margin = new Thickness(0, 9, 0, 0) };
        var contents = new StackPanel { Margin = new Thickness(16), MinWidth = 270 };
        contents.Children.Add(entry);
        contents.Children.Add(confirm);
        var dialog = new Window { Owner = this, Title = "重命名画板", WindowStartupLocation = WindowStartupLocation.CenterOwner,
            ResizeMode = ResizeMode.NoResize, ShowInTaskbar = false, Content = contents, SizeToContent = SizeToContent.WidthAndHeight };
        dialog.Loaded += (_, _) => { entry.Focus(); entry.SelectAll(); };
        dialog.PreviewKeyDown += (_, args) => { if (args.Key == Key.Escape) dialog.Close(); };
        confirm.Click += (_, _) => dialog.DialogResult = true;
        if (dialog.ShowDialog() == true)
        {
            boardName = string.IsNullOrWhiteSpace(entry.Text) ? "无名称" : entry.Text.Trim();
            chromeDirty = true;
            QueueLayout();
        }
    }
}
