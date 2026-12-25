using System.Text.Json;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Shapes;
using System.Windows.Threading;

namespace AxiomWpfDemo;

internal sealed partial class BoardWindow
{
    private static readonly Thickness RailPadding = new(5, 2, 5, 2);
    private static readonly Thickness PanelPadding = new(8);

    private void QueueLayout()
    {
        if (layoutScheduled || closing || docks.Count == 0)
            return;
        layoutScheduled = true;
        Dispatcher.BeginInvoke(DispatcherPriority.Render, (Action)(() =>
        {
            layoutScheduled = false;
            if (!closing)
                PositionChrome();
        }));
    }

    private void PositionChrome()
    {
        if (WindowState == WindowState.Minimized || viewport.ActualWidth < 1 || viewport.ActualHeight < 1)
        {
            foreach (var dock in docks.Values)
                dock.Conceal();
            return;
        }

        var width = viewport.ActualWidth;
        var height = viewport.ActualHeight;
        var newCell = width < 760 || height < 400 ? 32 : width < 1080 || height < 560 ? 36
            : width < 1520 || height < 760 ? 40 : 44;
        var newNavCompact = width < 990;
        if (newCell != cell || newNavCompact != navCompact)
        {
            cell = newCell;
            navCompact = newNavCompact;
            chromeDirty = selectionDirty = menuDirty = true;
        }
        if (chromeDirty)
        {
            BuildDocks();
            chromeDirty = false;
        }
        if (selectionDirty)
        {
            BuildSelectionToolbar();
            selectionDirty = false;
        }

        var gutter = width < 480 || height < 400 ? 8 : width < 1000 || height < 540 ? 14 : 20;
        var available = width - 2 * gutter;
        var identity = docks[Dock.Identity].MeasureContent(available);
        var tools = docks[Dock.Tools].MeasureContent(available);
        var header = docks[Dock.Header].MeasureContent(available);
        var topStacked = (available - tools.Width) / 2 < Math.Max(identity.Width, header.Width) + 8;
        var toolTop = topStacked ? gutter + Math.Max(identity.Height, header.Height) + 8 : gutter;
        SetPosition(Dock.Identity, new Rect(new Point(gutter, gutter), identity));
        SetPosition(Dock.Tools, new Rect(new Point((width - tools.Width) / 2, toolTop), tools));
        SetPosition(Dock.Header, new Rect(new Point(width - gutter - header.Width, gutter), header));

        var nav = docks[Dock.Navigation].MeasureContent(available);
        var tray = docks[Dock.Brushes].MeasureContent(available);
        var page = docks[Dock.Page].MeasureContent(available);
        var bottomStacked = (available - tray.Width) / 2 < Math.Max(nav.Width, page.Width) + 8;
        var trayBottom = height - gutter - (bottomStacked ? Math.Max(nav.Height, page.Height) + 8 : 0);
        SetPosition(Dock.Navigation, new Rect(new Point(gutter, height - gutter - nav.Height), nav));
        SetPosition(Dock.Brushes, new Rect(new Point((width - tray.Width) / 2, trayBottom - tray.Height), tray));
        SetPosition(Dock.Page, new Rect(new Point(width - gutter - page.Width, height - gutter - page.Height), page));

        var workTop = Math.Max(toolTop + tools.Height, gutter + header.Height) + 9;
        var workBottom = Math.Min(trayBottom - tray.Height, height - gutter - nav.Height) - 9;
        var selectionSize = docks[Dock.Selection].MeasureContent(available);
        var menuMaxHeight = Math.Max(cell, workBottom - workTop - selectionSize.Height - 6);
        if (activeMenu != Menu.None)
            MeasureMenu(available, menuDock == Dock.Selection ? menuMaxHeight : Math.Max(cell, workBottom - workTop));
        var (selectionRect, above) = PlaceSelection(8, workTop, width - 8, workBottom, selectionSize);
        SetPosition(Dock.Selection, selectionRect);

        if (activeMenu == Menu.None || (menuDock == Dock.Selection && selectionRect.IsEmpty))
        {
            docks[Dock.Menu].Conceal();
            return;
        }
        var anchor = positions[menuDock];
        var centerX = anchor.Left + anchor.Width / 2;
        if (triggers.TryGetValue(activeMenu, out var trigger))
        {
            docks[menuDock].UpdateLayout();
            if (PresentationSource.FromVisual(trigger) is not null)
                centerX = viewport.PointFromScreen(trigger.PointToScreen(new Point(trigger.ActualWidth / 2, 0))).X;
        }
        var menuAbove = menuDock == Dock.Selection ? above : menuDock is Dock.Brushes or Dock.Navigation or Dock.Page;
        var menuY = menuAbove ? anchor.Top - 6 - menuSize.Height : anchor.Bottom + 6;
        SetPosition(Dock.Menu, new Rect(Math.Clamp(centerX - menuSize.Width / 2, 8, Math.Max(8, width - 8 - menuSize.Width)),
            Math.Clamp(menuY, 8, Math.Max(8, height - 8 - menuSize.Height)), menuSize.Width, menuSize.Height));
    }

    private void SetPosition(Dock dock, Rect bounds)
    {
        positions[dock] = bounds;
        docks[dock].Place(viewport, bounds);
    }

    private (Rect Bounds, bool Above) PlaceSelection(double minX, double minY, double maxX, double maxY, Size size)
    {
        if (!view.HasSelection || view.Writing || view.EditingText || !HasToolbar ||
            size.Width > maxX - minX || size.Height > maxY - minY ||
            view.Width <= 0 || view.Height <= 0 || selection.GetProperty("bounds").ValueKind != JsonValueKind.Array)
            return (Rect.Empty, false);

        // Port of positionDemoShapeToolbar for a Windows SDK camera (scale + translation).
        var world = selection.GetProperty("bounds");
        var sx = viewport.ActualWidth / view.Width;
        var sy = viewport.ActualHeight / view.Height;
        var x0 = (world[0].GetDouble() * view.Scale + view.X) * sx;
        var y0 = (world[1].GetDouble() * view.Scale + view.Y) * sy;
        var x1 = (world[2].GetDouble() * view.Scale + view.X) * sx;
        var y1 = (world[3].GetDouble() * view.Scale + view.Y) * sy;
        if (x1 < minX || x0 > maxX || y1 < minY || y0 > maxY)
            return (Rect.Empty, false);

        var ports = selection.GetProperty("kind").GetInt32() is 1 or 2 or 8;
        var aboveY = y0 - 42 - size.Height;
        var belowY = y1 + (ports ? 44 : 24);
        var above = aboveY - minY;
        var below = maxY - belowY - size.Height;
        var panelSpace = activeMenu != Menu.None && menuDock == Dock.Selection ? menuSize.Height + 6 : cell + 10;
        var placeAbove = above >= panelSpace || (below < panelSpace && above >= below);
        var room = Math.Min(panelSpace, maxY - minY - size.Height);
        var x = Math.Clamp((x0 + x1 - size.Width) / 2, minX, maxX - size.Width);
        var y = Math.Clamp(placeAbove ? aboveY : belowY, minY + (placeAbove ? room : 0),
            maxY - size.Height - (placeAbove ? 0 : room));
        return (new Rect(x, y, size.Width, size.Height), placeAbove);
    }

    private void SetDock(Dock dock, UIElement content, Thickness? padding = null)
    {
        var tint = artwork.Theme(dark, "surface");
        tint.A = 248;
        docks[dock].SetContent(content, DemoArtwork.Paint(tint), Paint("edge"), padding ?? RailPadding);
    }

    private void BuildDocks()
    {
        Application.Current.Resources["ChromeHover"] = Paint("control");
        Application.Current.Resources["ChromeTrack"] = Paint("edge");
        Application.Current.Resources["ChromeAccent"] = Paint("selection");
        var brush = activeBrush?.Id ?? "round";
        var settingsSize = cell - 6;
        var row = Horizontal(
            Trigger(Dock.Identity, Menu.Page, "home", "画板列表", height: settingsSize),
            LabelButton(boardName, 82, RenameBoard, height: settingsSize),
            Trigger(Dock.Identity, Menu.Board, "more", "画板菜单", height: settingsSize));
        SetDock(Dock.Identity, row);

        var modeIcon = view.SelectionMode switch { 1 => "selectBox", 2 => "lasso", _ => "select" };
        row = Horizontal(
            IconButton("hand", "平移", () => SelectTool(3), active: view.Tool == 3 && !view.Creating), Divide(),
            Trigger(Dock.Tools, Menu.Select, modeIcon, "选择", active: view.Tool == 1 && !view.Creating,
                press: () =>
                {
                    if (view.Tool != 1 || view.Creating)
                        SelectTool(1);
                    else
                        ShowMenu(Dock.Tools, Menu.Select);
                }),
            IconButton(brush, "画笔", () => SelectTool(0), active: view.Tool == 0 && !view.Creating, tilted: true),
            IconButton("text", "文字", () => SelectTool(4), active: view.Tool == 4 && !view.Creating),
            IconButton("sticky", "便签", () => SelectShape(5), active: view.Creating && view.Shape == 5),
            Trigger(Dock.Tools, Menu.Shape, "shape", "图形", active: view.Creating && view.Shape != 5),
            Trigger(Dock.Tools, Menu.Insert, "circledPlus", "插入"),
            Trigger(Dock.Tools, Menu.Tools, "more", "更多工具"));
        SetDock(Dock.Tools, row);

        row = Horizontal(
            Trigger(Dock.Header, Menu.Parameters, "parameters", "参数", height: settingsSize),
            IconButton("share", "分享", null, height: settingsSize),
            IconButton(dark ? "sun" : "moon", dark ? "切换为浅色" : "切换为深色", () =>
            {
                DismissMenu();
                dark = !dark;
                chromeDirty = selectionDirty = menuDirty = true;
                QueueLayout();
            }, height: settingsSize));
        SetDock(Dock.Header, row);

        row = Horizontal(Trigger(Dock.Navigation, Menu.Map, "map", "地图", height: settingsSize), Divide());
        if (!navCompact)
            row.Children.Add(IconButton("minus", "缩小", () => Zoom(view.Scale * 0.8), height: settingsSize));
        var zoomText = Label($"{Math.Round(view.Scale * 100)}%", 14);
        zoomText.Margin = new Thickness(0, 0, 6, 0);
        var zoom = MakeButton(Horizontal(zoomText, artwork.Icon("chevron", 8, Paint("ink"))),
            $"缩放比例 {zoomText.Text}", () => ShowMenu(Dock.Navigation, Menu.Zoom), cell + 24, settingsSize,
            active: activeMenu == Menu.Zoom);
        triggers[Menu.Zoom] = zoom;
        row.Children.Add(zoom);
        if (!navCompact)
        {
            row.Children.Add(IconButton("insert", "放大", () => Zoom(view.Scale * 1.25), height: settingsSize));
            row.Children.Add(IconButton("fit", "适配", () => Run(() => Sdk.Control("fit")), height: settingsSize));
        }
        row.Children.Add(Divide());
        row.Children.Add(IconButton("undo", "撤销", view.CanUndo ? () => Run(() => Sdk.Control("undo")) : null, height: settingsSize));
        row.Children.Add(IconButton("redo", "重做", view.CanRedo ? () => Run(() => Sdk.Control("redo")) : null, height: settingsSize));
        SetDock(Dock.Navigation, row);

        var strokes = Horizontal();
        foreach (var option in brushes)
        {
            var active = option == activeBrush && view.Tool == 0 && !view.Creating;
            var icon = artwork.Icon(option.Id, cell * 0.72, Paint("ink"));
            var brushFace = new Grid { IsHitTestVisible = false };
            brushFace.Children.Add(icon);
            if (active)
                brushFace.Children.Add(new Border
                {
                    Width = cell * 0.34, Height = 2, CornerRadius = new CornerRadius(1),
                    Background = DemoArtwork.Paint(inkColor), VerticalAlignment = VerticalAlignment.Bottom,
                    Margin = new Thickness(0, 0, 0, 2)
                });
            strokes.Children.Add(MakeButton(brushFace, option.Label, () => ChooseBrush(option), cell, cell + 2, active));
        }
        strokes.Children.Add(Trigger(Dock.Brushes, Menu.Eraser, "eraser", "橡皮擦", active: view.Tool == 2,
            height: cell + 2, iconSize: cell * 0.7, press: () =>
            {
                if (view.Tool != 2)
                    SelectTool(2);
                else
                    ShowMenu(Dock.Brushes, Menu.Eraser);
            }));
        strokes.Children.Add(Divide());
        var inkFace = new Grid { Width = 30, Height = 28, IsHitTestVisible = false };
        inkFace.Children.Add(Swatch(inkColor, size: cell * 0.49));
        var arrow = artwork.Icon("chevronUp", 8, Paint("ink"));
        arrow.HorizontalAlignment = HorizontalAlignment.Right;
        arrow.VerticalAlignment = VerticalAlignment.Top;
        inkFace.Children.Add(arrow);
        var palette = MakeButton(inkFace, "颜色与线宽", () => ShowMenu(Dock.Brushes, Menu.Brush),
            cell + 5, cell + 2, activeMenu == Menu.Brush);
        triggers[Menu.Brush] = palette;
        strokes.Children.Add(palette);
        SetDock(Dock.Brushes, strokes, new Thickness(5, 5, 5, 5));

        row = Horizontal();
        row.Children.Add(IconButton("chevronLeft", "上一页", null, height: settingsSize));
        row.Children.Add(Label("1 / 1", 14));
        row.Children.Add(IconButton("chevronRight", "下一页", null, height: settingsSize));
        row.Children.Add(Divide());
        row.Children.Add(Trigger(Dock.Page, Menu.Page, "pages", "分页", height: settingsSize));
        SetDock(Dock.Page, row);
    }

    private bool Can(int action) => selection.ValueKind == JsonValueKind.Object &&
        selection.GetProperty("actions")[action].GetProperty("available").GetBoolean();

    private bool IsAppearanceWritable => appearance.ValueKind == JsonValueKind.Object &&
        appearance.GetProperty("writable").GetBoolean();

    private bool HasToolbar => selection.ValueKind == JsonValueKind.Object &&
        selection.GetProperty("count").GetInt32() == 1 &&
        (Can(1) || Can(2) || Can(3) || Can(4) || IsAppearanceWritable);

    private void BuildSelectionToolbar()
    {
        var row = Horizontal();
        if (HasToolbar)
        {
            if (Can(3))
                row.Children.Add(IconButton("unlock", "解锁", () => SelectionControl("unlock")));
            else
            {
                if (selection.GetProperty("kind").GetInt32() == 1)
                {
                    row.Children.Add(IconButton("shape", "变换图形", null));
                    row.Children.Add(Divide());
                }
                if (IsAppearanceWritable)
                {
                    var values = appearance.GetProperty("values");
                    if (appearance.GetProperty("fillEligible").GetArrayLength() != 0)
                        row.Children.Add(SelectionTrigger(Menu.Fill, "填充", FillChip(values.GetProperty("fillKind").GetString()!,
                            ReadColor(values.GetProperty("fill")))));
                    if (appearance.GetProperty("strokeEligible").GetArrayLength() != 0)
                        row.Children.Add(SelectionTrigger(Menu.Stroke, "描边", StrokeChip(values.GetProperty("strokeEnabled").GetBoolean()
                            ? ReadColor(values.GetProperty("stroke")) : Colors.Transparent)));
                    row.Children.Add(Trigger(Dock.Selection, Menu.Appearance, "appearance", "外观"));
                }
                if (Can(1) || Can(2) || Can(4))
                {
                    if (row.Children.Count != 0)
                        row.Children.Add(Divide());
                    row.Children.Add(Trigger(Dock.Selection, Menu.Actions, "actions", "更多"));
                }
            }
        }
        SetDock(Dock.Selection, row, new Thickness(7, 3, 7, 3));
    }

    private Button SelectionTrigger(Menu menu, string label, UIElement preview)
    {
        var button = MakeButton(preview, label, () => ShowMenu(Dock.Selection, menu), cell, cell, false, activeMenu == menu);
        triggers[menu] = button;
        return button;
    }

    private Button Trigger(Dock dock, Menu menu, string icon, string label, bool active = false, double? height = null,
        double? iconSize = null, Action? press = null)
    {
        var button = IconButton(icon, label, press ?? (() => ShowMenu(dock, menu)), active,
            expanded: activeMenu == menu && menuDock == dock, height: height, iconSize: iconSize);
        if (activeMenu == menu && menuDock == dock)
            triggers[menu] = button;
        return button;
    }

    private Button IconButton(string icon, string label, Action? click, bool active = false, bool expanded = false,
        double? height = null, double? iconSize = null, bool tilted = false) =>
        MakeButton(artwork.Icon(icon, iconSize ?? cell * 0.48, Paint("ink"), tilted: tilted),
            label, click, cell, height ?? cell, active, expanded);

    private Button LabelButton(string label, double width, Action click, bool active = false, double? height = null) =>
        MakeButton(Label(label, 14), label, click, width, height ?? cell, active);

    private Button MakeButton(UIElement content, string label, Action? click, double width, double height,
        bool active = false, bool expanded = false)
    {
        var button = new Button
        {
            Style = (Style)Application.Current.FindResource("ChromeButton"),
            Content = content, Width = width, Height = height, Focusable = false,
            IsEnabled = click is not null, ToolTip = label, ClickMode = ClickMode.Press
        };
        AutomationProperties.SetName(button, label);
        if (active)
            button.Background = dark ? Paint("tint") : DemoArtwork.Paint(DemoArtwork.ParseColor("#CBD9F8"));
        if (expanded)
            button.BorderBrush = Paint("selection");
        if (click is not null)
            button.Click += (_, _) => click();
        return button;
    }

    private TextBlock Label(string value, double size) => new()
    {
        Text = value, FontSize = size, Foreground = Paint("ink"), VerticalAlignment = VerticalAlignment.Center,
        TextTrimming = TextTrimming.CharacterEllipsis, IsHitTestVisible = false
    };

    private static StackPanel Horizontal(params UIElement[] children)
    {
        var row = new StackPanel { Orientation = Orientation.Horizontal };
        foreach (var child in children)
            row.Children.Add(child);
        return row;
    }

    private Border Divide() => new()
    {
        Width = 1, Height = cell * 0.46, Background = Paint("rule"), VerticalAlignment = VerticalAlignment.Center,
        Margin = new Thickness(2, 0, 2, 0), IsHitTestVisible = false
    };

    private Ellipse Swatch(Color color, double size = 21) => new()
    {
        Width = size, Height = size, Fill = DemoArtwork.Paint(color), Stroke = Paint("edge"), StrokeThickness = 1,
        VerticalAlignment = VerticalAlignment.Center, HorizontalAlignment = HorizontalAlignment.Center, IsHitTestVisible = false
    };

    private FrameworkElement FillChip(string kind, Color color)
    {
        var square = new Border
        {
            Width = 22, Height = 22, BorderThickness = new Thickness(1), CornerRadius = new CornerRadius(5),
            BorderBrush = Paint("muted"), IsHitTestVisible = false,
            Background = DemoArtwork.Paint(kind == "none" ? Colors.Transparent : color)
        };
        if (kind is "none" or "hachure" or "crosshatch")
        {
            var lines = new GeometryGroup();
            if (kind == "none")
                lines.Children.Add(new LineGeometry(new Point(1, 16), new Point(16, 1)));
            else
            {
                lines.Children.Add(Geometry.Parse("M1 8 L8 1 M1 17 L17 1 M6 21 L21 6 M15 21 L21 15"));
                if (kind == "crosshatch")
                    lines.Children.Add(Geometry.Parse("M1 4 L18 21 M1 13 L9 21 M8 1 L21 14"));
            }
            square.Child = new Path
            {
                Data = lines, Stroke = kind == "none" ? Paint("danger") : Paint("surface"), StrokeThickness = 1,
                Stretch = Stretch.UniformToFill, Margin = new Thickness(2)
            };
        }
        return square;
    }

    private FrameworkElement StrokeChip(Color color, double thickness = 2) =>
        color == Colors.Transparent ? FillChip("none", color) : new Path
        {
            Width = 22, Height = 20, Data = Geometry.Parse("M2 18 L20 2"), Stroke = DemoArtwork.Paint(color),
            StrokeThickness = Math.Clamp(thickness, 1, 5), StrokeStartLineCap = PenLineCap.Round,
            StrokeEndLineCap = PenLineCap.Round, IsHitTestVisible = false
        };
}
