using System.Numerics;
using Microsoft.UI;
using Microsoft.UI.Composition;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Hosting;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media.Animation;

namespace Atrium.Settings;

/// <summary>CONTROLS.md Banner: R16 Card, 1px Border, 20-box severity icon, 240 ms drop-8 fade-in, 4 s auto-dismiss for info/success.</summary>
public sealed partial class BannerBar : UserControl
{
    private readonly DispatcherTimer _dismiss;
    private SpriteVisual? _shadowVisual;
    private bool _open, _hovered;
    private int _animGen;

    public BannerBar()
    {
        InitializeComponent();
        // ContinuousCorners installs the fill once layout gives the banner its size.
        Card.RegisterPropertyChangedCallback(Border.BackgroundProperty, (_, _) => AttachShadow());
        Unloaded += (_, _) => ReleaseShadow();
        _dismiss = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(Design.ControlBannerDismiss) };
        _dismiss.Tick += (_, _) =>
        {
            _dismiss.Stop();
            if (!_hovered) IsOpen = false;
        };
        Loaded += (_, _) => Loc.Localize(this);
    }

    private void AttachShadow()
    {
        if (_shadowVisual != null || ContinuousCorners.CreateShadowMask(Card.Background) is not { } mask) return;
        const float Elevation = 8;
        var compositor = mask.Compositor;
        var shadow = compositor.CreateDropShadow();
        shadow.Mask = mask;
        shadow.Color = Colors.Black;
        shadow.Opacity = 0.18f;
        shadow.BlurRadius = Elevation;
        shadow.Offset = new Vector3(0, 0.16f * Elevation, 0);
        _shadowVisual = compositor.CreateSpriteVisual();
        _shadowVisual.RelativeSizeAdjustment = Vector2.One;
        _shadowVisual.Shadow = shadow;
        ElementCompositionPreview.SetElementChildVisual(ShadowHost, _shadowVisual);
    }

    private void ReleaseShadow()
    {
        if (IsLoaded || _shadowVisual == null) return;
        ElementCompositionPreview.SetElementChildVisual(ShadowHost, null);
        if (_shadowVisual.Shadow is DropShadow shadow)
        {
            shadow.Mask?.Dispose();
            shadow.Dispose();
        }
        _shadowVisual.Dispose();
        _shadowVisual = null;
    }

    public InfoBarSeverity Severity
    {
        get;
        set
        {
            field = value;
            ApplySeverity();
        }
    } = InfoBarSeverity.Informational;

    public string Title
    {
        get => TitleRun.Text;
        set
        {
            TitleRun.Text = value ?? "";
            SyncGap();
        }
    }

    public string Message
    {
        get => MessageRun.Text;
        set
        {
            MessageRun.Text = value ?? "";
            SyncGap();
        }
    }

    public bool IsOpen
    {
        get => _open;
        set
        {
            if (value) Open();
            else Close();
        }
    }

    private void SyncGap() =>
        GapRun.Text = !string.IsNullOrEmpty(TitleRun.Text) && !string.IsNullOrEmpty(MessageRun.Text) ? "  " : "";

    private void ApplySeverity()
    {
        Glyph.Icon = Severity == InfoBarSeverity.Success ? Icon.Check : Icon.InfoCircle;
        Glyph.Foreground = Severity switch
        {
            InfoBarSeverity.Success => Tokens.Brush("GreenBrush"),
            InfoBarSeverity.Warning => Tokens.Brush("OrangeBrush"),
            InfoBarSeverity.Error => Tokens.Brush("RedBrush"),
            _ => Tokens.Brush("AccentBrush"),
        };
    }

    private bool AutoDismisses => Severity is InfoBarSeverity.Informational or InfoBarSeverity.Success;

    private void Open()
    {
        _open = true;
        int gen = ++_animGen;
        _dismiss.Stop();
        ApplySeverity();
        BannerRoot.Visibility = Visibility.Visible;

        var ease = new CubicEase { EasingMode = EasingMode.EaseOut };
        var dur = new Duration(TimeSpan.FromMilliseconds(240));
        var sb = new Storyboard();

        var drop = new DoubleAnimation { From = -8, To = 0, Duration = dur, EasingFunction = ease };
        Storyboard.SetTarget(drop, Slide);
        Storyboard.SetTargetProperty(drop, "Y");
        sb.Children.Add(drop);

        var fade = new DoubleAnimation { From = 0, To = 1, Duration = dur, EasingFunction = ease };
        Storyboard.SetTarget(fade, BannerRoot);
        Storyboard.SetTargetProperty(fade, "Opacity");
        sb.Children.Add(fade);
        sb.Begin();

        if (AutoDismisses && !_hovered && gen == _animGen) _dismiss.Start();
    }

    private void Close()
    {
        if (!_open) return;
        _open = false;
        int gen = ++_animGen;
        _dismiss.Stop();

        var sb = new Storyboard();
        var fade = new DoubleAnimation { To = 0, Duration = new Duration(TimeSpan.FromMilliseconds(160)) };
        Storyboard.SetTarget(fade, BannerRoot);
        Storyboard.SetTargetProperty(fade, "Opacity");
        sb.Children.Add(fade);
        sb.Completed += (_, _) =>
        {
            if (gen == _animGen && !_open) BannerRoot.Visibility = Visibility.Collapsed;
        };
        sb.Begin();
    }

    private void OnCloseClicked(object sender, RoutedEventArgs e) => IsOpen = false;

    private void OnPointerEntered(object sender, PointerRoutedEventArgs e)
    {
        _hovered = true;
        _dismiss.Stop();
    }

    private void OnPointerExited(object sender, PointerRoutedEventArgs e)
    {
        _hovered = false;
        if (_open && AutoDismisses) _dismiss.Start();
    }
}
