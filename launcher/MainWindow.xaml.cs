using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;

namespace InBetween
{
    public enum State { Scanning, Ready, Installed, Unsupported, Blocked }

    /// <summary>A game as the window shows it.</summary>
    public class Card : INotifyPropertyChanged
    {
        public readonly Game Game;
        public string Risk;       // why it is blocked
        public string Error;
        public List<Target> Targets = new List<Target>();
        Task scan;

        public Card(Game g) { Game = g; }

        public string Name => Game.Name;
        public string Initial => Name.Substring(0, Math.Min(1, Name.Length)).ToUpper(CultureInfo.CurrentCulture);
        public ImageSource Poster { get; set; }
        public State State { get; private set; } = State.Scanning;
        public string StateText => T.Get(State == State.Scanning ? "scanning" : State == State.Ready ? "canInstall" : State == State.Installed ? "installed" : State == State.Blocked ? "blockedShort" : "unsupported");
        public Target Best => Targets.FirstOrDefault(t => Installer.IsInstalled(t.Exe)) ?? Targets.FirstOrDefault();
        public Api Api => Targets.Count == 0 ? Api.None : Best.Api;
        public string ApiText
        {
            get
            {
                if (Targets.Count == 0) return "";
                if (Api != Api.None) return Target.ApiName(Api);
                var f = Best.Found;
                return f.Contains("d3d12") ? "DirectX 12" : f.Contains("vulkan") ? "Vulkan" : f.Contains("opengl") ? "OpenGL" : "";
            }
        }

        public event PropertyChangedEventHandler PropertyChanged;
        public void Changed() => PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(null));

        /// <summary>Looks into the game's files, once.</summary>
        public Task Scan() => scan ?? (scan = DoScan());

        async Task DoScan()
        {
            try
            {
                var r = await Task.Run(() => { var risk = Games.BanRisk(Game); return Tuple.Create(risk, risk != null ? new List<Target>() : Games.Candidates(Game)); });
                Risk = r.Item1; Targets = r.Item2;
            }
            catch (Exception e) when (!(e is OutOfMemoryException)) { Error = e.Message; }
            Refresh();
        }

        public void Refresh()
        {
            State = Risk != null ? State.Blocked : Targets.Any(t => Installer.IsInstalled(t.Exe)) ? State.Installed : Api != Api.None ? State.Ready : State.Unsupported;
            Changed();
        }
    }

    public partial class MainWindow : Window
    {
        static readonly string[] Rates = { "30", "40", "60", "72", "82.5", "120", "0" };
        static readonly string Version = Assembly.GetExecutingAssembly().GetName().Version is var v && v.Revision > 0 ? v.ToString(4) : v.ToString(3);

        List<Card> cards = new List<Card>();
        Card card;                  // the one whose page is open, or was last
        FrameworkElement page;
        RadioButton backTo;
        bool filling, busy, scanning; // filling: we set the boxes ourselves, not the user
        TaskCompletionSource<bool> answer;
        readonly ObservableCollection<LogLine> log = new ObservableCollection<LogLine>();

        public class LogLine { public string Time { get; set; } public string Text { get; set; } }
        class Group { public string Name { get; set; } public List<Card> Items { get; set; } }
        class Choice { public string Text; public Func<Card, bool> Fits; public override string ToString() => Text; }
        class ApiItem { public Api Api; public override string ToString() => Target.ApiName(Api); }
        class FpsItem
        {
            public string Value; public int Parts;
            public double Out => double.Parse(Value, CultureInfo.InvariantCulture) * Parts;
            public override string ToString() => Value == "0" ? T.Get("nocap") : Value + " → " + Out.ToString(CultureInfo.InvariantCulture) + " fps";
        }
        class PartsItem { public int Value; public override string ToString() => Value + "x"; }
        static readonly Dictionary<string, int> DefaultKeys = new Dictionary<string, int> { ["KeyToggle"] = 0x78, ["KeyParts"] = 0x77, ["KeyMarker"] = 0x79 }; // F9, F8, F10
        Button picking; // the key cap waiting for a key

        public MainWindow()
        {
            T.Turkish = Settings.Get("Language", T.Turkish ? "TR" : "EN") == "TR";
            Look.Apply(Settings.On("Light", false));
            T.ToResources();
            filling = true; // no events while the boxes get their first values
            InitializeComponent();
            LanguageBox.ItemsSource = new[] { "EN", "TR" };
            LanguageBox.SelectedItem = T.Turkish ? "TR" : "EN";
            GroupSwitch.IsChecked = Settings.On("Group", true);
            HideSwitch.IsChecked = Settings.On("Hide", false);
            CoverSwitch.IsChecked = Settings.On("Covers", true);
            UpdateSwitch.IsChecked = Settings.On("Updates", true);
            SideVersion.Text = "InBetween\nv" + Version;
            AboutName.Text = "InBetween " + Version;
            DataPath.Text = Games.DataDir;
            Log.ItemsSource = log;
            FillFilters();
            ThemeSwitch.IsChecked = Settings.On("Light", false);
            filling = false;
            NavHome.IsChecked = true;
            SideState();
            StateChanged += (s, e) =>
            {
                Root.Margin = new Thickness(WindowState == WindowState.Maximized ? 7 : 0); // Windows lets a maximized window stick out
                MaxButton.Content = WindowState == WindowState.Maximized ? "" : "";
            };
            Loaded += async (s, e) => { Updater.CleanUp(); CheckUpdate(); await LoadGames(); };
        }

        // ---------------------------------------------------------------- window
        void OnClose(object sender, RoutedEventArgs e) => Close();
        void OnMin(object sender, RoutedEventArgs e) => WindowState = WindowState.Minimized;
        void OnMax(object sender, RoutedEventArgs e) => WindowState = WindowState == WindowState.Maximized ? WindowState.Normal : WindowState.Maximized;

        void OnKey(object sender, KeyEventArgs e)
        {
            if (picking != null) { PickKey(e); return; }
            if (e.Key != Key.Escape) return;
            if (answer != null) Answer(false);
            else if (page == PageDetail && !Program.IsDropDownOpen && !ApiBox.IsDropDownOpen && !Fps.IsDropDownOpen) OnBack(null, null);
            else return;
            e.Handled = true;
        }

        void OnTheme(object sender, RoutedEventArgs e)
        {
            if (filling) return;
            var light = ThemeSwitch.IsChecked == true;
            Settings.Set("Light", light);
            Look.Apply(light, true);
        }

        void OnLanguage(object sender, SelectionChangedEventArgs e)
        {
            if (filling) return;
            T.Turkish = (string)LanguageBox.SelectedItem == "TR";
            Settings.Set("Language", (string)LanguageBox.SelectedItem);
            T.ToResources();
            foreach (var c in cards) c.Changed();
            FillFilters();
            Filter();
            if (page == PageHistory) ShowHistory();
            Say("", "Muted"); // was in the other language
            if (page == PageDetail && DetailBody.Visibility == Visibility.Visible) FillKeepApi();
            SideState();
        }

        void Go(FrameworkElement to)
        {
            page = to;
            foreach (var p in new FrameworkElement[] { PageHome, PageGames, PageDetail, PageHistory, PageSettings, PageAbout }) p.Visibility = p == to ? Visibility.Visible : Visibility.Collapsed;
            var move = new TranslateTransform();
            to.RenderTransform = move;
            var ease = new System.Windows.Media.Animation.CubicEase { EasingMode = System.Windows.Media.Animation.EasingMode.EaseOut };
            to.BeginAnimation(OpacityProperty, new System.Windows.Media.Animation.DoubleAnimation(0, 1, TimeSpan.FromMilliseconds(220)));
            move.BeginAnimation(TranslateTransform.YProperty, new System.Windows.Media.Animation.DoubleAnimation(14, 0, TimeSpan.FromMilliseconds(260)) { EasingFunction = ease });
        }

        void OnNav(object sender, RoutedEventArgs e)
        {
            if (sender == NavHistory) ShowHistory();
            Go(sender == NavHome ? PageHome : sender == NavGames ? PageGames : sender == NavHistory ? (FrameworkElement)PageHistory : sender == NavSettings ? (FrameworkElement)PageSettings : PageAbout);
        }

        void OnViewAll(object sender, RoutedEventArgs e) => NavGames.IsChecked = true;

        void Note(string text) => log.Insert(0, new LogLine { Time = DateTime.Now.ToString("HH:mm:ss"), Text = text });

        void SideState()
        {
            var work = busy || scanning;
            SideStatus.Text = T.Get(busy ? "working" : scanning ? "scanning" : "idle");
            SideDot.SetResourceReference(System.Windows.Shapes.Shape.FillProperty, work ? "Warn" : "Good");
            SideBar.IsIndeterminate = busy;
            SideBar.Value = scanning && cards.Count > 0 ? cards.Count(c => c.State != State.Scanning) / (double)cards.Count : scanning ? 0 : 1;
            RescanButton.IsEnabled = !work;
        }

        // ---------------------------------------------------------------- list of games
        async Task LoadGames()
        {
            if (scanning) return;
            scanning = true;
            SideState();
            try
            {
                var list = (await Task.Run(() => Games.FindAll())).Select(g => new Card(g)).ToList();
                cards = list;
                Filter();
                var covers = LoadCovers(list);
                foreach (var c in list)
                {
                    await c.Scan();
                    SideState();
                }
                Filter();
                Note(T.Get("found", cards.Count, cards.Select(c => c.Game.Store).Distinct().Count()));
                await covers;
            }
            catch (Exception x) when (!(x is OutOfMemoryException)) { Note(T.Get("error", x.Message)); }
            scanning = false;
            SideState();
        }

        static async Task LoadCovers(List<Card> list)
        {
            foreach (var c in list)
            {
                c.Poster = await Task.Run(() => Covers.Get(c.Game, false));
                c.Changed();
            }
        }

        void FillFilters()
        {
            var was = filling;
            filling = true;
            int a = Math.Max(0, ApiFilter.SelectedIndex), s = Math.Max(0, StateFilter.SelectedIndex);
            ApiFilter.ItemsSource = new[] { new Choice { Text = T.Get("all"), Fits = c => true } }
                .Concat(new[] { Api.DirectDraw, Api.D3D8, Api.D3D9, Api.D3D11 }.Select(x => new Choice { Text = Target.ApiName(x), Fits = c => c.Api == x }))
                .Concat(new[] { new Choice { Text = T.Get("other"), Fits = c => c.Api == Api.None } }).ToList();
            StateFilter.ItemsSource = new[]
            {
                new Choice { Text = T.Get("all"), Fits = c => true },
                new Choice { Text = T.Get("installed"), Fits = c => c.State == State.Installed },
                new Choice { Text = T.Get("canInstall"), Fits = c => c.State == State.Ready },
                new Choice { Text = T.Get("unsupported"), Fits = c => c.State == State.Unsupported },
                new Choice { Text = T.Get("blockedShort"), Fits = c => c.State == State.Blocked },
            };
            ApiFilter.SelectedIndex = a; StateFilter.SelectedIndex = s;
            filling = was;
        }

        void Filter()
        {
            bool Usable(Card c) => c.State != State.Unsupported && c.State != State.Blocked;
            var hide = HideSwitch.IsChecked == true && StateFilter.SelectedIndex <= 0; // asking for them shows them
            var api = (Choice)ApiFilter.SelectedItem; var state = (Choice)StateFilter.SelectedItem;
            var shown = cards.Where(c => c.Name.IndexOf(Search.Text, StringComparison.CurrentCultureIgnoreCase) >= 0 && api.Fits(c) && state.Fits(c) && (!hide || Usable(c))).ToList();
            string Store(Card c) => c.Game.Store == "PC" ? T.Get("manual") : c.Game.Store;
            Groups.ItemsSource = GroupSwitch.IsChecked == true
                ? shown.GroupBy(Store).OrderByDescending(g => g.Count()).Select(g => new Group { Name = g.Key, Items = g.ToList() }).ToList()
                : shown.Count == 0 ? new List<Group>() : new List<Group> { new Group { Name = T.Get("allGames"), Items = shown } };
            Shown.Text = T.Get("shown", shown.Count, cards.Count);
            NoGames.Visibility = shown.Count == 0 && cards.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
            ClearFilters.IsEnabled = Search.Text != "" || ApiFilter.SelectedIndex > 0 || StateFilter.SelectedIndex > 0;
            var mine = cards.Where(Usable).OrderByDescending(c => c.State == State.Installed).ToList(); // installed first, then what can be installed
            Recent.ItemsSource = mine;
            RecentCount.Text = mine.Count.ToString();
            ShowHomeLatency();
        }

        void OnFilter(object sender, EventArgs e) { if (!filling) Filter(); }

        void OnClearFilters(object sender, RoutedEventArgs e)
        {
            filling = true;
            Search.Text = ""; ApiFilter.SelectedIndex = StateFilter.SelectedIndex = 0;
            filling = false;
            Filter();
        }

        async void OnRescan(object sender, RoutedEventArgs e) { if (!busy) await LoadGames(); }

        void OnAdd(object sender, RoutedEventArgs e)
        {
            var d = new Microsoft.Win32.OpenFileDialog { Filter = "*.exe|*.exe" };
            if (d.ShowDialog(this) == true) AddPath(d.FileName);
        }

        void OnAddFolder(object sender, RoutedEventArgs e)
        {
            using (var d = new System.Windows.Forms.FolderBrowserDialog { Description = T.Get("addFolder"), ShowNewFolderButton = false })
                if (d.ShowDialog() == System.Windows.Forms.DialogResult.OK) AddPath(d.SelectedPath);
        }

        static string Dropped(DragEventArgs e)
        {
            var f = (e.Data.GetData(DataFormats.FileDrop) as string[])?.FirstOrDefault();
            return f != null && (Directory.Exists(f) || f.EndsWith(".exe", StringComparison.OrdinalIgnoreCase)) ? f : null;
        }

        void OnDragOver(object sender, DragEventArgs e)
        {
            e.Effects = !busy && answer == null && Dropped(e) != null ? DragDropEffects.Copy : DragDropEffects.None;
            e.Handled = true;
        }

        void OnDrop(object sender, DragEventArgs e) { if (!busy && answer == null && Dropped(e) is string f) AddPath(f); }

        // A game's folder or program.
        void AddPath(string path)
        {
            if (busy) return;
            path = path.Length > 3 ? path.TrimEnd('\\') : path;
            var folder = Directory.Exists(path);
            if (folder && Path.GetPathRoot(path).TrimEnd('\\').Equals(path.TrimEnd('\\'), StringComparison.OrdinalIgnoreCase))
            {
                Note(T.Get("wholeDrive")); NavHome.IsChecked = true; Go(PageHome);
                return;
            }
            bool Same(string a) => a != null && a.TrimEnd('\\').Equals(path, StringComparison.OrdinalIgnoreCase);
            var known = cards.FirstOrDefault(c => folder ? Same(c.Game.Root) && (c.Game.Store != "PC" || c.Game.ExeHint == null) : c.Game.Store == "PC" && Same(c.Game.ExeHint));
            if (known == null)
            {
                try { cards.Add(known = new Card(Games.Add(path))); }
                catch (Exception x) when (x is IOException || x is UnauthorizedAccessException) { Note(T.Get("error", x.Message)); return; }
                Note(T.Get("added", known.Name));
                Filter();
            }
            Open(known);
        }

        void OnForget(object sender, RoutedEventArgs e)
        {
            if (busy || card == null) return;
            Games.Forget(card.Game);
            cards.Remove(card);
            Filter();
            OnBack(null, null);
        }

        // ---------------------------------------------------------------- one game
        void OnCard(object sender, RoutedEventArgs e) => Open((Card)((FrameworkElement)sender).DataContext);

        void OnBack(object sender, RoutedEventArgs e)
        {
            var nav = backTo ?? NavGames;
            if (nav.IsChecked == true) OnNav(nav, null); else nav.IsChecked = true;
        }

        Target Current => Program.SelectedItem as Target;

        async void Open(Card c)
        {
            if (busy) return;
            if (page != PageDetail) backTo = NavHome.IsChecked == true ? NavHome : NavGames;
            foreach (var n in new[] { NavHome, NavGames, NavHistory, NavSettings, NavAbout }) n.IsChecked = false; // so a click on any of them works
            card = c;
            GameName.Text = c.Name; DetailInitial.Text = c.Initial; DetailPoster.ImageSource = c.Poster; Hero.ImageSource = null; HeroArt.Effect = null;
            Chips.ItemsSource = null; Facts.ItemsSource = null; PlayButton.Visibility = Visibility.Collapsed;
            ForgetButton.Visibility = c.Game.Store == "PC" ? Visibility.Visible : Visibility.Collapsed;
            Status.Text = T.Get("scanning"); Status.SetResourceReference(TextBlock.ForegroundProperty, "Muted"); Dot.SetResourceReference(System.Windows.Shapes.Shape.FillProperty, "Muted");
            Loading.Visibility = Visibility.Visible; DetailBody.Visibility = Visibility.Collapsed;
            PageDetail.ScrollToTop();
            Go(PageDetail);
            LoadHero(c);
            await c.Scan();
            Filter();
            if (card != c) return; // another game was picked meanwhile
            Loading.Visibility = Visibility.Collapsed; DetailBody.Visibility = Visibility.Visible;
            Say("", "Muted");
            filling = true;
            Program.ItemsSource = c.Targets;
            Program.SelectedItem = c.Best;
            filling = false;
            OnProgram(null, null);
        }

        // Rounded like the header around it; ClipToBounds would cut square corners.
        void OnHeroSize(object sender, SizeChangedEventArgs e) => HeroClip.Clip = new RectangleGeometry(new Rect(e.NewSize), 18, 18);

        async void LoadHero(Card c)
        {
            var wide = await Task.Run(() => Covers.Get(c.Game, true));
            if (card != c) return;
            Hero.ImageSource = wide ?? c.Poster;
            HeroArt.Effect = wide == null && c.Poster != null ? new System.Windows.Media.Effects.BlurEffect { Radius = 40 } : null; // a cover stretched wide looks better soft
        }

        void OnProgram(object sender, SelectionChangedEventArgs e)
        {
            if (filling) return;
            filling = true;
            var t = Current;
            ApiBox.ItemsSource = t?.Possible.Select(a => new ApiItem { Api = a }).ToList();
            ApiBox.SelectedItem = t == null ? null : ApiBox.Items.Cast<ApiItem>().FirstOrDefault(a => a.Api == t.Api);
            if (t != null)
            {
                var parts = int.TryParse(Installer.GetSetting(t.Exe, "Multiplier"), out var p) ? Math.Max(2, Math.Min(4, p)) : 2;
                Parts.ItemsSource = new[] { 2, 3, 4 }.Select(v => new PartsItem { Value = v }).ToList();
                Parts.SelectedItem = Parts.Items.Cast<PartsItem>().First(v => v.Value == parts);
                FillFps(t, parts);
            }
            filling = false;
            ShowState();
        }

        void FillKeepApi()
        {
            var api = (ApiBox.SelectedItem as ApiItem)?.Api;
            OnProgram(null, null);
            filling = true;
            if (api != null) ApiBox.SelectedItem = ApiBox.Items.Cast<ApiItem>().FirstOrDefault(a => a.Api == api);
            filling = false;
            ShowState();
        }

        void OnApi(object sender, SelectionChangedEventArgs e) { if (!filling) ShowState(); }

        void ShowState()
        {
            var t = Current;
            bool here = t != null && Installer.IsInstalled(t.Exe), ok = t != null && ApiBox.SelectedItem != null;
            Options.Visibility = KeysBox.Visibility = t != null && card.Risk == null ? Visibility.Visible : Visibility.Collapsed;
            FpsPanel.Visibility = PlayButton.Visibility = UninstallButton.Visibility = here ? Visibility.Visible : Visibility.Collapsed;
            InstallButton.Content = T.Get(here ? "update" : "install");
            InstallButton.Style = here ? (Style)FindResource(typeof(Button)) : (Style)FindResource("Primary");
            InstallButton.IsEnabled = ok;
            Shell.IsEnabled = !busy && answer == null;
            Grid.SetColumn(SidePanel, Options.Visibility == Visibility.Visible ? 2 : 0); // alone, it takes the whole width
            Grid.SetColumnSpan(SidePanel, Options.Visibility == Visibility.Visible ? 1 : 3);
            Describe(t, here);
            if (picking == null) ShowKeys(here);
            if (card.Risk != null) Set(T.Get("blocked"), "Bad", T.Get("blockedWhy", card.Risk));
            else if (card.Error != null) Set(T.Get("unsupported"), "Warn", T.Get("error", card.Error));
            else if (t == null) Set(T.Get("unsupported"), "Warn", T.Get("noexe"));
            else if (here) Set(T.Get("installed"), "Good", "");
            else if (t.Api == Api.None) Set(T.Get("unsupported"), "Warn", T.Get("unsupportedWhy", t.Found == "" ? T.Get("nothing") : t.Found));
            else Set(T.Get("ready"), "Muted", "");
        }

        // The header is always dark: its colours do not follow the theme.
        static readonly Dictionary<string, string> OnDark = new Dictionary<string, string> { ["Good"] = "#4CD98A", ["Warn"] = "#F2C14E", ["Bad"] = "#FF8A80", ["Muted"] = "#C9D2DE" };

        void Set(string status, string color, string why)
        {
            Status.Text = status; Why.Text = why;
            var c = (SolidColorBrush)new BrushConverter().ConvertFromString(OnDark[color]);
            Status.Foreground = Dot.Fill = c;
            StatusPill.BorderBrush = new SolidColorBrush(Color.FromArgb(0x66, c.Color.R, c.Color.G, c.Color.B));
            WhyBox.Visibility = why == "" ? Visibility.Collapsed : Visibility.Visible;
        }

        class Fact { public string Key { get; set; } public string Value { get; set; } }

        // The little labels in the header and the list on the right.
        void Describe(Target t, bool here)
        {
            var store = card.Game.Store == "PC" ? T.Get("manual") : card.Game.Store;
            var chips = new List<string> { store };
            if (t != null && t.Api != Api.None) chips.Add(Target.ApiName(t.Api));
            if (t != null) chips.Add(t.Is64 ? "64-bit" : "32-bit");
            Chips.ItemsSource = chips;
            var facts = new List<Fact> { new Fact { Key = T.Get("store"), Value = store } };
            if (t != null)
            {
                facts.Add(new Fact { Key = T.Get("arch"), Value = Path.GetFileName(t.Exe) + " · " + (t.Is64 ? "64-bit" : "32-bit") });
                facts.Add(new Fact { Key = T.Get("found"), Value = t.Found == "" ? T.Get("nothing") : t.Found });
                if (here && Parts.SelectedItem is PartsItem m) facts.Add(new Fact { Key = T.Get("multiplier"), Value = m.ToString() });
                if (here && Fps.SelectedItem is FpsItem f) facts.Add(new Fact { Key = T.Get("output"), Value = f.ToString() });
            }
            facts.Add(new Fact { Key = T.Get("folder"), Value = t == null ? card.Game.Root : Path.GetDirectoryName(t.Exe) });
            Facts.ItemsSource = facts;
        }

        void Say(string text, string color) { Message.Text = text; Message.Visibility = text == "" ? Visibility.Collapsed : Visibility.Visible; Message.SetResourceReference(TextBlock.ForegroundProperty, color); }

        // Runs slow work off the window's thread; problems become a message. True = it worked.
        async Task<bool> Work(Func<string> work)
        {
            busy = true;
            Say(T.Get("working"), "Muted");
            ShowState();
            SideState();
            var ok = false;
            string text;
            try { text = await Task.Run(work); ok = true; }
            catch (UserException x) { text = x.Message; }
            catch (Exception x) { text = T.Get("error", x.Message); }
            busy = false;
            Say(text, ok ? "Good" : "Bad");
            Note(card.Name + ": " + text);
            card.Refresh();
            Filter();
            FillKeepApi();
            SideState();
            return ok;
        }

        Task<bool> Ask(string title, string text, string ok = "t.install")
        {
            ModalTitle.Text = title; ModalText.Text = text;
            ModalOk.SetResourceReference(ContentControl.ContentProperty, ok);
            Modal.Visibility = Visibility.Visible;
            answer = new TaskCompletionSource<bool>();
            Shell.IsEnabled = false; // nothing behind the question can be reached, by keyboard either
            ModalOk.Focus();
            return answer.Task;
        }

        void Answer(bool yes)
        {
            var a = answer;
            answer = null;
            Modal.Visibility = Visibility.Collapsed;
            Shell.IsEnabled = true;
            a?.SetResult(yes);
        }

        void OnModalOk(object sender, RoutedEventArgs e) => Answer(true);
        void OnModalCancel(object sender, RoutedEventArgs e) => Answer(false);

        async void OnInstall(object sender, RoutedEventArgs e)
        {
            var t = Current;
            if (busy || card.Risk != null || t == null || !(ApiBox.SelectedItem is ApiItem api)) return;
            var missing = Installer.Needed(api.Api).Where(c => !Installer.IsCached(c)).ToList();
            var list = missing.Count == 0 ? "" : T.Get("willDownload", string.Join(", ", missing.Select(c => c.Name + " (" + new Uri(c.Url).Host + ", " + c.MB + " MB)")));
            var dir = Path.GetDirectoryName(t.Exe);
            if (!await Ask(T.Get("confirmTitle", card.Name), T.Get("confirm", dir, list))) return;
            var fresh = !Installer.IsInstalled(t.Exe) && Installer.GetSetting(t.Exe, "Multiplier") == null;
            var (parts, rate) = Suggestion();
            if (await Work(() =>
            {
                Installer.Install(t, api.Api);
                if (fresh) Installer.SetSetting(t.Exe, "LowLatency", Settings.On("LowLatency", true) ? "1" : "0"); // as on the home page
                if (fresh && parts > 0) // a first install starts with what suits the screen
                {
                    Installer.SetSetting(t.Exe, "Multiplier", parts.ToString());
                    Installer.SetSetting(t.Exe, "BaseFps", rate.ToString(CultureInfo.InvariantCulture));
                }
                return T.Get("done");
            }))
                HistoryItem.Add("install", card.Name, dir, Path.GetFileName(t.Exe) + " · " + Target.ApiName(api.Api));
        }

        async void OnUninstall(object sender, RoutedEventArgs e)
        {
            var t = Current;
            if (busy || t == null) return;
            if (await Work(() => { var kept = Installer.Uninstall(t.Exe); return kept.Count == 0 ? T.Get("removed") : T.Get("kept", string.Join(", ", kept)); }))
                HistoryItem.Add("uninstall", card.Name, Path.GetDirectoryName(t.Exe), Path.GetFileName(t.Exe));
        }

        void FillFps(Target t, int parts)
        {
            var now = Installer.GetSetting(t.Exe, "BaseFps") ?? "60";
            Fps.ItemsSource = (Rates.Contains(now) ? Rates : Rates.Concat(new[] { now }).Where(v => double.TryParse(v, NumberStyles.Float, CultureInfo.InvariantCulture, out _))).Select(v => new FpsItem { Value = v, Parts = parts }).ToList();
            Fps.SelectedItem = Fps.Items.Cast<FpsItem>().FirstOrDefault(v => v.Value == now);
            FpsHint();
        }

        // What reaches the screen, against what the screen can show.
        void FpsHint()
        {
            var hz = Display.RefreshRate();
            if (!(Fps.SelectedItem is FpsItem f) || !(Parts.SelectedItem is PartsItem p)) { FpsNote.Text = ""; return; }
            var over = f.Value != "0" && hz > 0 && f.Out > hz + 1;
            FpsNote.Text = over ? T.Get("fpsOver", hz) : T.Get("fpsNote", p.Value, f.Value == "0" ? T.Get("nocap") : f.Out.ToString(CultureInfo.InvariantCulture) + " fps", hz > 0 ? hz.ToString() : "?");
            FpsNote.SetResourceReference(TextBlock.ForegroundProperty, over ? "Warn" : "Muted");
            ShowSuggestion();
            var was = filling;
            filling = true; // we set it, not the player
            OverlaySwitch.IsChecked = Current != null && Installer.GetSetting(Current.Exe, "Overlay") == "2";
            LatencySwitch.IsChecked = Current != null && Installer.GetSetting(Current.Exe, "LowLatency") != "0";
            filling = was;
        }

        // What suits the screen: as many made frames as fit, with a base of at least about 55 fps (less delay, fewer
        // errors). 165 Hz: 3x 55, 144 Hz: 2x 72, 240 Hz: 4x 60, 120 Hz: 2x 60, 60 Hz: 2x 30. (0, 0) if the rate is unknown.
        static (int parts, double rate) Suggestion()
        {
            var hz = Display.RefreshRate();
            if (hz < 50) return (0, 0);
            var parts = Math.Max(2, Math.Min(4, hz / 55));
            return (parts, Math.Floor(hz / (double)parts));
        }

        void ShowSuggestion()
        {
            var (parts, rate) = Suggestion();
            var now = Fps.SelectedItem is FpsItem f && Parts.SelectedItem is PartsItem p && p.Value == parts && f.Value == rate.ToString(CultureInfo.InvariantCulture);
            SuggestButton.Visibility = parts == 0 || now ? Visibility.Collapsed : Visibility.Visible;
            SuggestButton.Content = T.Get("suggest", parts, rate);
        }

        void OnSuggest(object sender, RoutedEventArgs e)
        {
            var (parts, rate) = Suggestion();
            if (parts == 0 || Current == null) return;
            try
            {
                Installer.SetSetting(Current.Exe, "Multiplier", parts.ToString());
                Installer.SetSetting(Current.Exe, "BaseFps", rate.ToString(CultureInfo.InvariantCulture));
                FillKeepApi();
                Say(T.Get("suggested", parts, rate, parts * rate), "Good");
            }
            catch (UserException x) { Say(x.Message, "Bad"); }
        }

        // ---------------------------------------------------------------- low latency on the home page
        IEnumerable<Target> InstalledTargets() => cards.Where(c => c.State == State.Installed).SelectMany(c => c.Targets.Where(t => Installer.IsInstalled(t.Exe)).Take(1));

        void ShowHomeLatency()
        {
            var all = InstalledTargets().ToList();
            var on = all.Count(t => Installer.GetSetting(t.Exe, "LowLatency") != "0");
            var was = filling;
            filling = true;
            HomeLatency.IsChecked = Settings.On("LowLatency", true);
            filling = was;
            HomeLatencyState.Text = all.Count == 0 ? T.Get("latencyNone") : T.Get("latencyOn", on, all.Count);
            var color = all.Count > 0 && on == all.Count ? "Good" : on > 0 ? "Warn" : "Muted";
            HomeLatencyState.SetResourceReference(TextBlock.ForegroundProperty, color);
            HomeLatencyPill.SetResourceReference(Border.BorderBrushProperty, color);
        }

        async void OnHomeLatency(object sender, RoutedEventArgs e)
        {
            if (filling || busy) return;
            var on = HomeLatency.IsChecked == true;
            Settings.Set("LowLatency", on);
            var all = InstalledTargets().ToList();
            var skipped = await Task.Run(() =>
            {
                var left = new List<string>();
                foreach (var t in all)
                    try { Installer.SetSetting(t.Exe, "LowLatency", on ? "1" : "0"); }
                    catch (UserException) { left.Add(Path.GetFileName(t.Exe)); }
                return left;
            });
            Note(T.Get("latencyAll", T.Get("latencyWord").Split('|')[on ? 0 : 1], all.Count - skipped.Count) + (skipped.Count > 0 ? T.Get("latencySkipped", string.Join(", ", skipped)) : ""));
            ShowHomeLatency();
        }

        void OnLatency(object sender, RoutedEventArgs e)
        {
            if (filling || Current == null) return;
            try { Installer.SetSetting(Current.Exe, "LowLatency", LatencySwitch.IsChecked == true ? "1" : "0"); Say(T.Get("saved"), "Good"); ShowHomeLatency(); }
            catch (UserException x) { Say(x.Message, "Bad"); filling = true; LatencySwitch.IsChecked = !LatencySwitch.IsChecked; filling = false; }
        }

        void OnOverlay(object sender, RoutedEventArgs e)
        {
            if (filling || Current == null) return;
            try { Installer.SetSetting(Current.Exe, "Overlay", OverlaySwitch.IsChecked == true ? "2" : "1"); Say(T.Get("saved"), "Good"); }
            catch (UserException x) { Say(x.Message, "Bad"); OverlaySwitch.IsChecked = !OverlaySwitch.IsChecked; }
        }

        // ---------------------------------------------------------------- updates
        Updater.Release update;

        async void CheckUpdate()
        {
            if (!Settings.On("Updates", true)) return;
            var r = await Task.Run(() => Updater.Check());
            if (r == null) return;
            update = r;
            UpdateButton.Content = T.Get("updateButton", r.Tag);
            UpdateButton.Visibility = Visibility.Visible;
            Note(T.Get("updateFound", r.Tag));
        }

        async void OnUpdate(object sender, RoutedEventArgs e)
        {
            var r = update;
            if (r == null || busy) return;
            if (!await Ask(T.Get("updateTitle", r.Tag), T.Get("updateText", r.MB), "t.updateNow")) return;
            busy = true; SideState(); Shell.IsEnabled = false;
            try
            {
                var exe = await Task.Run(() => Updater.Install(r));
                Process.Start(new ProcessStartInfo(exe) { UseShellExecute = false, WorkingDirectory = Path.GetDirectoryName(exe) });
                Close();
                return;
            }
            catch (UserException x)
            {
                Note(x.Message);
                if (r.Page != null) Start(r.Page);
            }
            busy = false; SideState(); Shell.IsEnabled = true;
        }

        void OnUpdateSwitch(object sender, RoutedEventArgs e) => Settings.Set("Updates", UpdateSwitch.IsChecked == true);

        void OnParts(object sender, SelectionChangedEventArgs e)
        {
            if (filling || !(Parts.SelectedItem is PartsItem p) || Current == null) return;
            try
            {
                Installer.SetSetting(Current.Exe, "Multiplier", p.Value.ToString());
                filling = true; FillFps(Current, p.Value); filling = false;
                Say(T.Get("saved"), "Good"); Describe(Current, true);
            }
            catch (UserException x) { Say(x.Message, "Bad"); FillKeepApi(); }
        }

        // ---------------------------------------------------------------- keys in the game
        static string KeyName(int vk)
        {
            var k = KeyInterop.KeyFromVirtualKey(vk);
            var s = k == Key.None ? "0x" + vk.ToString("X2") : k.ToString();
            return s.Length == 2 && s[0] == 'D' && char.IsDigit(s[1]) ? s.Substring(1) : s.StartsWith("Oem") ? s.Substring(3) : s;
        }

        int KeyOf(string setting) => int.TryParse(Installer.GetSetting(Current.Exe, setting), out var v) && v > 0 ? v : DefaultKeys[setting];

        void ShowKeys(bool here)
        {
            foreach (var b in new[] { KeyToggleButton, KeyPartsButton, KeyMarkerButton })
            {
                b.Content = here && Current != null ? KeyName(KeyOf((string)b.Tag)) : KeyName(DefaultKeys[(string)b.Tag]);
                b.IsEnabled = here && !busy;
            }
            KeyReset.Visibility = here ? Visibility.Visible : Visibility.Collapsed;
            KeysHint.Text = T.Get(here ? "keysHint" : "keysLater");
        }

        void OnKeyPick(object sender, RoutedEventArgs e)
        {
            var b = (Button)sender;
            if (picking != null) StopPicking();
            picking = b;
            b.Content = "…";
            b.Uid = "waiting";
            KeysHint.Text = T.Get("keysPress");
            KeysHint.SetResourceReference(TextBlock.ForegroundProperty, "Accent");
        }

        void StopPicking()
        {
            var b = picking;
            picking = null;
            b.Uid = "";
            KeysHint.SetResourceReference(TextBlock.ForegroundProperty, "Muted");
            ShowKeys(Current != null && Installer.IsInstalled(Current.Exe));
        }

        void PickKey(KeyEventArgs e)
        {
            e.Handled = true;
            var key = e.Key == Key.System ? e.SystemKey : e.Key;
            var setting = (string)picking.Tag;
            if (key == Key.Escape) { StopPicking(); return; }
            var vk = KeyInterop.VirtualKeyFromKey(key);
            if (vk == 0) return;
            string problem = key == Key.Home ? T.Get("keyReserved", KeyName(vk)) : DefaultKeys.Keys.Any(k => k != setting && KeyOf(k) == vk) ? T.Get("keyTaken", KeyName(vk)) : null;
            StopPicking();
            if (problem != null) { Say(problem, "Warn"); return; }
            try { Installer.SetSetting(Current.Exe, setting, vk.ToString()); Say(T.Get("keySaved", KeyName(vk)), "Good"); }
            catch (UserException x) { Say(x.Message, "Bad"); }
            ShowKeys(true);
        }

        void OnKeyReset(object sender, RoutedEventArgs e)
        {
            if (Current == null) return;
            try
            {
                foreach (var k in DefaultKeys) Installer.SetSetting(Current.Exe, k.Key, k.Value.ToString());
                Say(T.Get("saved"), "Good");
            }
            catch (UserException x) { Say(x.Message, "Bad"); }
            ShowKeys(true);
        }

        void OnFps(object sender, SelectionChangedEventArgs e)
        {
            if (filling || !(Fps.SelectedItem is FpsItem f) || Current == null) return;
            try { Installer.SetSetting(Current.Exe, "BaseFps", f.Value); Say(T.Get("saved"), "Good"); Describe(Current, true); FpsHint(); }
            catch (UserException x) { Say(x.Message, "Bad"); }
        }

        void OnPlay(object sender, RoutedEventArgs e)
        {
            if (card.Game.LaunchUri != null) Start(card.Game.LaunchUri);
            else Try(() => Process.Start(new ProcessStartInfo(Current.Exe) { WorkingDirectory = Path.GetDirectoryName(Current.Exe) }));
        }

        void OnOpenFolder(object sender, RoutedEventArgs e) => Start(Path.GetDirectoryName(Current.Exe));

        void Start(string what) => Try(() => Process.Start(new ProcessStartInfo(what) { UseShellExecute = true }));

        void Try(Action a)
        {
            try { a(); }
            catch (Exception x) when (!(x is OutOfMemoryException)) { Say(T.Get("error", x.Message), "Bad"); Note(T.Get("error", x.Message)); }
        }

        // ---------------------------------------------------------------- other pages
        void ShowHistory()
        {
            var all = HistoryItem.All();
            HistoryList.ItemsSource = all;
            NoHistory.Visibility = all.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
        }

        void Copy(IEnumerable<string> lines) { var s = string.Join("\r\n", lines); if (s != "") Try(() => Clipboard.SetDataObject(s, true)); }
        void OnCopyHistory(object sender, RoutedEventArgs e) => Copy(HistoryItem.All().Select(h => h.When + "  " + h.ActionText + "  " + h.Name + "  " + h.Folder + "  " + h.Detail));
        void OnCopyLog(object sender, RoutedEventArgs e) => Copy(log.Select(l => l.Time + "  " + l.Text));
        void OnClearLog(object sender, RoutedEventArgs e) => log.Clear();

        void OnGroup(object sender, RoutedEventArgs e) { Settings.Set("Group", GroupSwitch.IsChecked == true); Filter(); }
        void OnHide(object sender, RoutedEventArgs e) { Settings.Set("Hide", HideSwitch.IsChecked == true); Filter(); }
        void OnCovers(object sender, RoutedEventArgs e) => Settings.Set("Covers", CoverSwitch.IsChecked == true);
        void OnOpenData(object sender, RoutedEventArgs e) => Start(Games.DataDir);
        void OnGitHub(object sender, RoutedEventArgs e) => Start("https://github.com/Tunakal/InBetween");
    }
}
