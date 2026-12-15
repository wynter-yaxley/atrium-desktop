using System.ComponentModel;
using System.Diagnostics;
using System.Numerics;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;

namespace Atrium.Settings;

// The "App icons" page: the installed icon packs (docs/ICON-PACKS.md) as cards in a grid, each with a
// few of its pictures, its name and whether it is in use. A click switches the pack; importing from a
// .zip/.atriumicon file or a folder and removing the active pack stay next to the title. The page is
// built here, like the pages of the bar's newer entries; it has no live preview of its own (the desktop
// changes as soon as a card is picked).
public sealed partial class MainWindow
{
    private const int IconPackPage = 20;
    private const int IconPackMaxColumns = 4;
    private const double IconPackCardMinWidth = 236, IconPackCardGap = 12;
    private const string IconPackNote =
        "A pack of pictures replaces the icons of apps on the taskbar, in the start menu, in Launchpad and in Spotlight, " +
        "pinned apps on the menu bar, the app icon on notification cards and the app icons in the Control Center sound page; " +
        "the taskbar's own entries (start, Launchpad, Spotlight, tray, notifications and file stacks) can come from the pack too.";

    private StackPanel? _iconPacksMain;
    private Grid? _iconPackGrid;
    private TextBlock? _iconPackEmpty;
    private Button? _iconPackRemoveButton;
    private readonly List<Button> _iconPackCards = [];
    private int _iconPackColumns;

    // ---- The page ----

    private StackPanel IconPacksPageContent()
    {
        var resources = Application.Current.Resources;
        var title = new TextBlock
        {
            Text = Loc.T("Icon pack"),
            Style = (Style)resources["TitleStyle"],
            VerticalAlignment = VerticalAlignment.Center,
        };
        var tools = new StackPanel
        {
            Orientation = Orientation.Horizontal,
            Spacing = 8,
            HorizontalAlignment = HorizontalAlignment.Right,
            VerticalAlignment = VerticalAlignment.Center,
        };
        var makePack = new Button { Content = Loc.T("Make an icon pack…") };
        makePack.Click += async (_, _) => await ShowIconPackGuideAsync();
        var importFile = new Button { Content = Loc.T("Import file…"), Style = (Style)resources["PrimaryButtonStyle"] };
        importFile.Click += async (_, _) => await ImportIconPackAsync(file: true);
        var importFolder = new Button { Content = Loc.T("Import folder…") };
        importFolder.Click += async (_, _) => await ImportIconPackAsync(file: false);
        _iconPackRemoveButton = new Button { Content = Loc.T("Remove"), IsEnabled = false };
        _iconPackRemoveButton.Click += async (_, _) => await RemoveIconPackAsync();
        tools.Children.Add(makePack);
        tools.Children.Add(importFile);
        tools.Children.Add(importFolder);
        tools.Children.Add(_iconPackRemoveButton);

        var titleRow = new Grid { Margin = new Thickness(4, 0, 4, 10) };
        titleRow.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        titleRow.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        titleRow.Children.Add(title);
        Grid.SetColumn(tools, 1);
        titleRow.Children.Add(tools);

        var note = new TextBlock
        {
            Text = Loc.T(IconPackNote),
            Style = (Style)resources["RowNoteStyle"],
            TextWrapping = TextWrapping.Wrap,
            MaxWidth = 760,
            HorizontalAlignment = HorizontalAlignment.Left,
            TextAlignment = TextAlignment.Left,
            Margin = new Thickness(4, 0, 4, 16),
        };

        _iconPackGrid = new Grid { ColumnSpacing = IconPackCardGap, RowSpacing = IconPackCardGap };
        _iconPackEmpty = new TextBlock
        {
            Text = Loc.T("No icon packs installed yet. Import a .zip icon pack, or a folder of pictures named after your apps."),
            Style = (Style)resources["RowNoteStyle"],
            TextWrapping = TextWrapping.Wrap,
            Margin = new Thickness(4, 14, 4, 0),
            Visibility = Visibility.Collapsed,
        };

        _iconPacksMain = new StackPanel
        {
            Visibility = Visibility.Collapsed,
            Children = { titleRow, note, _iconPackGrid, _iconPackEmpty },
        };
        _iconPacksMain.SizeChanged += (_, _) => RelayoutIconPackCards(forceLayout: false);
        CenterStack.Children.Add(_iconPacksMain);
        // With the appearance controls: a pack changes what app icons and the taskbar's own entries look like.
        AddNavItem(IconPackPage, Icon.AppWindow, "App icons", "1");
        return _iconPacksMain;
    }

    // ---- The cards ----

    private void RefreshIconPacks()
    {
        if (_iconPackGrid is null) return;
        var packs = IconPackCatalog.List();
        _iconPackCards.Clear();
        _iconPackCards.Add(IconPackCard("", Loc.T("Windows icons"), Loc.T("The icons Windows gives every app."), CurrentSettings.IconPack.Length == 0, []));
        foreach (var pack in packs)
            _iconPackCards.Add(IconPackCard(pack.Id, pack.Name, PackMeta(pack), CurrentSettings.IconPack == pack.Id, pack.PreviewFiles));
        RelayoutIconPackCards(forceLayout: true);
        if (_iconPackEmpty is { } empty) empty.Visibility = packs.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
        if (_iconPackRemoveButton is { } remove) remove.IsEnabled = packs.Any(p => p.Id == CurrentSettings.IconPack);
    }

    // The cards in rows that follow the page's width: as many as fit, between one and four.
    private void RelayoutIconPackCards(bool forceLayout)
    {
        if (_iconPackGrid is null || _iconPacksMain is null) return;
        if (!forceLayout && _iconPacksMain.Visibility != Visibility.Visible) return;
        int columns = IconPackColumnCount();
        if (!forceLayout && columns == _iconPackColumns && _iconPackGrid.Children.Count == _iconPackCards.Count) return;
        _iconPackColumns = columns;
        _iconPackGrid.Children.Clear();
        _iconPackGrid.ColumnDefinitions.Clear();
        _iconPackGrid.RowDefinitions.Clear();
        for (int column = 0; column < columns; column++)
            _iconPackGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        int rows = (_iconPackCards.Count + columns - 1) / columns;
        for (int row = 0; row < rows; row++)
            _iconPackGrid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        for (int i = 0; i < _iconPackCards.Count; i++)
        {
            var card = _iconPackCards[i];
            Grid.SetColumn(card, i % columns);
            Grid.SetRow(card, i / columns);
            _iconPackGrid.Children.Add(card);
        }
    }

    private int IconPackColumnCount()
    {
        double width = _iconPacksMain?.ActualWidth ?? 0;
        if (width <= 0) width = CenterStack.ActualWidth;
        if (width <= 0) width = 900;
        int columns = (int)((width + IconPackCardGap) / (IconPackCardMinWidth + IconPackCardGap));
        return Math.Clamp(columns, 1, IconPackMaxColumns);
    }

    private Button IconPackCard(string id, string title, string meta, bool active, IReadOnlyList<string> previews)
    {
        var resources = Application.Current.Resources;
        var thumbnails = new StackPanel
        {
            Orientation = Orientation.Horizontal,
            Spacing = 8,
            Height = 52,
            VerticalAlignment = VerticalAlignment.Center,
        };
        if (id.Length == 0) thumbnails.Children.Add(WindowsMark());
        foreach (string file in previews.Take(4)) thumbnails.Children.Add(IconPackThumbnail(file));

        var name = new TextBlock
        {
            Text = title,
            Style = (Style)resources["RowTitleStyle"],
            TextTrimming = TextTrimming.CharacterEllipsis,
            TextWrapping = TextWrapping.NoWrap,
            VerticalAlignment = VerticalAlignment.Center,
        };
        var nameRow = new Grid { ColumnSpacing = 8 };
        nameRow.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        nameRow.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        nameRow.Children.Add(name);
        if (active)
        {
            var state = new Border
            {
                Background = Tokens.Brush("AccentBrush"),
                CornerRadius = new CornerRadius(10),
                Padding = new Thickness(8, 2, 8, 3),
                VerticalAlignment = VerticalAlignment.Center,
            };
            var words = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 4 };
            words.Children.Add(new FontIcon { Glyph = "\uE73E", FontSize = 9, Foreground = Tokens.Brush("OnAccentBrush") });
            words.Children.Add(new TextBlock { Text = Loc.T("In use"), FontSize = 11, Foreground = Tokens.Brush("OnAccentBrush") });
            state.Child = words;
            Grid.SetColumn(state, 1);
            nameRow.Children.Add(state);
        }
        var metaLine = new TextBlock
        {
            Text = meta,
            Style = (Style)resources["RowNoteStyle"],
            TextTrimming = TextTrimming.CharacterEllipsis,
            TextWrapping = TextWrapping.NoWrap,
        };
        var body = new StackPanel { Spacing = 8, Children = { thumbnails, nameRow, metaLine } };

        var card = new Button
        {
            Content = body,
            Padding = new Thickness(14, 12, 14, 12),
            CornerRadius = new CornerRadius(18),
            Background = Tokens.Brush("CardBrush"),
            BorderBrush = Tokens.Brush(active ? "AccentBrush" : "CardStrokeBrush"),
            BorderThickness = new Thickness(active ? 1.5 : 1),
            HorizontalAlignment = HorizontalAlignment.Stretch,
            VerticalAlignment = VerticalAlignment.Stretch,
            HorizontalContentAlignment = HorizontalAlignment.Stretch,
            VerticalContentAlignment = VerticalAlignment.Stretch,
            TranslationTransition = new Vector3Transition { Duration = TimeSpan.FromMilliseconds(160) },
        };
        card.PointerEntered += (_, _) => card.Translation = new Vector3(0, -2, 0);
        card.PointerExited += (_, _) => card.Translation = Vector3.Zero;
        card.Click += (_, _) => SelectIconPack(id);
        AutomationProperties.SetName(card, active ? title + ", " + Loc.T("In use") : title);
        return card;
    }

    private static Border IconPackThumbnail(string file)
    {
        // The icons are drawn on their own on the bar, in the start menu and in Launchpad: no backing tile.
        var tile = new Border
        {
            Width = 48,
            Height = 48,
            VerticalAlignment = VerticalAlignment.Center,
        };
        try
        {
            tile.Child = new Image
            {
                Stretch = Stretch.Uniform,
                Source = new BitmapImage { DecodePixelWidth = 96, UriSource = new Uri(file) },
            };
        }
        catch (Exception ex) when (ex is UriFormatException or ArgumentException)
        {
            // an unreadable picture keeps its empty tile; the pack still lists
        }
        return tile;
    }

    // The Windows card's picture: the four panes of the Windows logo.
    private static Border WindowsMark()
    {
        var tile = new Border
        {
            Width = 48,
            Height = 48,
            CornerRadius = new CornerRadius(12),
            Background = Tokens.Brush("FillBrush"),
            VerticalAlignment = VerticalAlignment.Center,
        };
        var panes = new Grid
        {
            Width = 24,
            Height = 24,
            ColumnSpacing = 2,
            RowSpacing = 2,
            HorizontalAlignment = HorizontalAlignment.Center,
            VerticalAlignment = VerticalAlignment.Center,
        };
        panes.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        panes.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        panes.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
        panes.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
        for (int i = 0; i < 4; i++)
        {
            var pane = new Border { Background = Tokens.Brush("AccentBrush"), CornerRadius = new CornerRadius(2) };
            Grid.SetColumn(pane, i % 2);
            Grid.SetRow(pane, i / 2);
            panes.Children.Add(pane);
        }
        tile.Child = panes;
        return tile;
    }

    private static string PackMeta(IconPackInfo pack)
    {
        int pictures = pack.IconCount + pack.SlotCount;
        string meta = pictures == 1 ? Loc.T("1 picture") : Loc.F("{0} pictures", pictures);
        if (pack.Version.Length > 0) meta += " · " + Loc.F("Version {0}", pack.Version);
        if (pack.Author.Length > 0) meta += " · " + pack.Author;
        return meta;
    }

    private void SelectIconPack(string id)
    {
        if (_loading || CurrentSettings.IconPack == id) return;
        CurrentSettings.IconPack = id;
        Changed();
        RefreshIconPacks();
    }

    // ---- Importing and removing ----

    private async Task ImportIconPackAsync(bool file)
    {
        IntPtr window = WinRT.Interop.WindowNative.GetWindowHandle(this);
        IconPackImport result;
        if (file)
        {
            string? path = NativeFileDialog.PickFile(window, NativeFileDialogPreset.IconPack);
            if (path is null) return;
            result = await Task.Run(() => IconPackInstaller.ImportZip(path));
        }
        else
        {
            string? folder = NativeFileDialog.PickFolder(window);
            if (folder is null) return;
            result = await Task.Run(() => IconPackInstaller.ImportFolder(folder));
        }
        if (!result.Ok)
        {
            ShowMessage(InfoBarSeverity.Error, Loc.T("Could not import the icon pack"), Loc.T(result.Error ?? "The icon pack could not be read."));
            return;
        }
        CurrentSettings.IconPack = result.PackId!;
        Changed();
        RefreshIconPacks();
        ShowMessage(InfoBarSeverity.Success, Loc.T("Icon pack imported"), Loc.T("The pack is now in use."));
    }

    private async Task RemoveIconPackAsync()
    {
        string id = CurrentSettings.IconPack;
        if (id.Length == 0) return;
        var dialog = new ContentDialog
        {
            Title = Loc.T("Remove this icon pack?"),
            Content = Loc.T("The pack and its pictures will be deleted from this computer."),
            PrimaryButtonText = Loc.T("Remove"),
            CloseButtonText = Loc.T("Cancel"),
            DefaultButton = ContentDialogButton.Close,
        };
        if (await AskAsync(dialog) != ContentDialogResult.Primary) return;
        if (!await Task.Run(() => IconPackInstaller.Remove(id)))
        {
            ShowMessage(InfoBarSeverity.Error, Loc.T("Could not remove the icon pack"), "");
            return;
        }
        CurrentSettings.IconPack = "";
        Changed();
        RefreshIconPacks();
        ShowMessage(InfoBarSeverity.Success, Loc.T("Icon pack removed"), "");
    }

    // ---- Making an icon pack ----

    private static string IconPackGuideLines()
    {
        string[] lines =
        [
            "1. " + Loc.T("Pictures are matched by file name; name each after the app or its program, like chrome.png or WeChat.png."),
            "2. " + Loc.T("Taskbar entries go in dock/: start.png, launchpad.png, spotlight.png, tray.png, notifications.png, stacks.png."),
            "3. " + Loc.T("Use pack.json only when one picture should cover several app names or an AUMID."),
            "4. " + Loc.T("After adding pictures, import this folder from Atrium Settings → App icons."),
        ];
        return string.Join(Environment.NewLine, lines);
    }

    private async Task ShowIconPackGuideAsync()
    {
        string guide = IconPackGuideLines();
        var resources = Application.Current.Resources;
        var nameBox = new TextBox
        {
            PlaceholderText = "MyPack",
            MaxLength = IconPackTemplate.MaxNameLength,
        };
        var error = new TextBlock
        {
            Style = (Style)resources["RowNoteStyle"],
            TextWrapping = TextWrapping.Wrap,
            Visibility = Visibility.Collapsed,
        };
        var content = new StackPanel
        {
            Spacing = 8,
            Children =
            {
                new TextBlock
                {
                    Text = guide,
                    Style = (Style)resources["RowNoteStyle"],
                    TextWrapping = TextWrapping.Wrap,
                    MaxWidth = 460,
                },
                new TextBlock { Text = Loc.T("Pack name"), Margin = new Thickness(0, 8, 0, 0) },
                nameBox,
                error,
            },
        };
        var dialog = new ContentDialog
        {
            Title = Loc.T("Make an icon pack"),
            Content = content,
            PrimaryButtonText = Loc.T("Create and open folder"),
            CloseButtonText = Loc.T("Cancel"),
            DefaultButton = ContentDialogButton.Primary,
        };
        string? created = null;
        dialog.PrimaryButtonClick += (_, args) =>
        {
            var result = IconPackTemplate.Create(nameBox.Text ?? "", guide);
            if (!result.Ok)
            {
                error.Text = Loc.T(result.Error ?? "Could not create the icon pack template.");
                error.Visibility = Visibility.Visible;
                args.Cancel = true;
                return;
            }
            created = result.Directory;
        };
        if (await AskAsync(dialog) != ContentDialogResult.Primary || created is null) return;
        try
        {
            Process.Start(new ProcessStartInfo(created) { UseShellExecute = true });
        }
        catch (Exception ex) when (ex is Win32Exception or InvalidOperationException)
        {
            ShowMessage(InfoBarSeverity.Warning, Loc.T("Could not open the folder"), created);
            return;
        }
        ShowMessage(InfoBarSeverity.Success, Loc.T("Icon pack template created"), created);
    }
}
