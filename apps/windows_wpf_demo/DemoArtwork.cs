using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Media;

namespace AxiomWpfDemo;

internal sealed record BrushOption(string Id, string Label, string ProfileId, int Revision);
internal sealed record ShapeOption(string Id, string Label, int ShapeCode);
internal sealed record ColorOption(string Id, string Label);
internal sealed record WidthOption(double Id, string Label);

internal sealed class DemoArtwork
{
    private sealed record IconPath(string Outline, string? Tip, double Width, double Height, double Weight, string? Accent);
    private sealed record Data(Dictionary<string, IconPath> Icons, BrushOption[] Brushes, ShapeOption[] Shapes,
        ColorOption[] Ink, ColorOption[] Fills, Dictionary<string, WidthOption[]> Widths,
        Dictionary<string, Dictionary<string, string>> Themes, Dictionary<string, JsonElement> CreationStyles);

    private readonly Data data;
    private readonly Dictionary<string, (Geometry Outline, Geometry? Tip)> geometry = new();

    internal DemoArtwork()
    {
        using var file = File.OpenRead(Path.Combine(AppContext.BaseDirectory, "DemoArtwork.json"));
        data = JsonSerializer.Deserialize<Data>(file, new JsonSerializerOptions { PropertyNameCaseInsensitive = true })
            ?? throw new InvalidOperationException("无法读取 Demo 图标。");
    }

    internal BrushOption[] Brushes => data.Brushes;
    internal ShapeOption[] Shapes => data.Shapes;
    internal ColorOption[] Ink => data.Ink;
    internal ColorOption[] Fills => data.Fills;
    internal WidthOption[] Widths(string id) => data.Widths[id];
    internal Color Theme(bool dark, string role) => ParseColor(data.Themes[dark ? "dark" : "light"][role]);
    internal JsonElement CreationStyle(int shape) => data.CreationStyles[shape switch
    {
        3 or 4 => "line",
        5 => "sticky",
        _ => "rectangle"
    }];

    internal FrameworkElement Icon(string id, double size, Brush stroke, Brush? accent = null, bool tilted = false)
    {
        var path = data.Icons[id];
        if (!geometry.TryGetValue(id, out var paths))
        {
            paths = (Geometry.Parse(path.Outline), path.Tip is null ? null : Geometry.Parse(path.Tip));
            paths.Outline.Freeze();
            paths.Tip?.Freeze();
            geometry.Add(id, paths);
        }

        return new Glyph(paths.Outline, paths.Tip, new Size(path.Width, path.Height), path.Weight, stroke,
            accent ?? (path.Accent is null ? stroke : Paint(ParseColor(path.Accent))))
        {
            Width = size,
            Height = size,
            IsHitTestVisible = false,
            RenderTransformOrigin = new Point(0.5, 0.5),
            RenderTransform = new RotateTransform(tilted ? -45 : id == "chevronUp" ? 180 : 0)
        };
    }

    internal static Color ParseColor(string value) => (Color)ColorConverter.ConvertFromString(value);

    internal static Brush Paint(Color color)
    {
        var brush = new SolidColorBrush(color);
        brush.Freeze();
        return brush;
    }

    private sealed class Glyph : FrameworkElement
    {
        private readonly Geometry outline;
        private readonly Geometry? tip;
        private readonly Size viewBox;
        private readonly Pen pen;
        private readonly Brush accent;

        internal Glyph(Geometry outline, Geometry? tip, Size viewBox, double weight, Brush stroke, Brush accent)
        {
            this.outline = outline;
            this.tip = tip;
            this.viewBox = viewBox;
            this.accent = accent;
            pen = new Pen(stroke, weight)
            {
                StartLineCap = PenLineCap.Round, EndLineCap = PenLineCap.Round, LineJoin = PenLineJoin.Round
            };
            pen.Freeze();
        }

        protected override void OnRender(DrawingContext drawing)
        {
            var scale = Math.Min(ActualWidth / viewBox.Width, ActualHeight / viewBox.Height);
            drawing.PushTransform(new TranslateTransform((ActualWidth - viewBox.Width * scale) / 2,
                (ActualHeight - viewBox.Height * scale) / 2));
            drawing.PushTransform(new ScaleTransform(scale, scale));
            if (tip is not null)
                drawing.DrawGeometry(accent, null, tip);
            drawing.DrawGeometry(null, pen, outline);
            drawing.Pop();
            drawing.Pop();
        }
    }
}
