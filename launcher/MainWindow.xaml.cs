using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

namespace FrameGenAnything
{
    public partial class MainWindow : Window
    {
        static readonly Brush Good = new SolidColorBrush(Color.FromRgb(0x4C, 0xD1, 0x7E)), Bad = new SolidColorBrush(Color.FromRgb(0xFF, 0x8A, 0x80)),
            Warn = new SolidColorBrush(Color.FromRgb(0xF2, 0xC1, 0x4E)), Plain = new SolidColorBrush(Color.FromRgb(0x8A, 0x91, 0xA3));
        static readonly string[] Rates = { "30", "40", "60", "72", "82.5", "120", "0" };

        List<Game> games = new List<Game>();
        Game game;
        string risk;
        bool filling, busy; // filling: we set the boxes ourselves, not the user

        class ApiItem { public Api Api; public override string ToString() => Target.ApiName(Api); }
        class FpsItem { public string Value; public override string ToString() => Value == "0" ? T.Get("nocap") : Value + " → " + (double.Parse(Value, System.Globalization.CultureInfo.InvariantCulture) * 2) + " fps"; }

        public MainWindow()
        {
            InitializeComponent();
            SearchLabel.Text = T.Get("search"); AddButton.Content = T.Get("add"); Hint.Text = T.Get("pick");
            ProgramLabel.Text = T.Get("program"); ApiLabel.Text = T.Get("api"); FpsLabel.Text = T.Get("fps"); FpsNote.Text = T.Get("fpsNote");
            PlayButton.Content = T.Get("play"); UninstallButton.Content = T.Get("uninstall"); Keys.Text = T.Get("keys");
            Loaded += async (s, e) => { games = await Task.Run(() => Games.FindAll()); Filter(); };
        }

        Target Current => Program.SelectedItem as Target;

        void Filter()
        {
            var keep = game;
            List.ItemsSource = games.Where(g => g.Name.IndexOf(Search.Text, StringComparison.CurrentCultureIgnoreCase) >= 0).ToList();
            if (keep != null && List.Items.Contains(keep)) List.SelectedItem = keep;
        }

        void OnSearch(object sender, TextChangedEventArgs e) => Filter();

        void OnAdd(object sender, RoutedEventArgs e)
        {
            var d = new Microsoft.Win32.OpenFileDialog { Filter = "*.exe|*.exe" };
            if (d.ShowDialog(this) != true) return;
            var g = Games.Add(d.FileName);
            var known = games.FirstOrDefault(x => x.Store == "PC" && string.Equals(x.ExeHint, g.ExeHint, StringComparison.OrdinalIgnoreCase));
            if (known == null) games.Add(known = g);
            Search.Text = "";
            Filter();
            List.SelectedItem = known;
            List.ScrollIntoView(known);
        }

        async void OnSelect(object sender, SelectionChangedEventArgs e)
        {
            if (!(List.SelectedItem is Game g) || g == game) return;
            game = g;
            Detail.Visibility = Visibility.Collapsed;
            Hint.Visibility = Visibility.Visible;
            Hint.Text = T.Get("loading");
            string r = null;
            List<Target> targets;
            try
            {
                r = await Task.Run(() => Games.BanRisk(g));
                targets = r != null ? new List<Target>() : await Task.Run(() => Games.Candidates(g));
            }
            catch (Exception x) { if (game == g) Hint.Text = T.Get("error", x.Message); return; }
            if (game != g) return; // another game was picked meanwhile
            risk = r;
            Hint.Visibility = Visibility.Collapsed;
            Detail.Visibility = Visibility.Visible;
            GameName.Text = g.Name;
            Say("", Plain);
            filling = true;
            Program.ItemsSource = targets;
            Program.SelectedItem = targets.FirstOrDefault(t => Installer.IsInstalled(t.Exe)) ?? targets.FirstOrDefault();
            filling = false;
            OnProgram(null, null);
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
                var now = Installer.GetSetting(t.Exe, "BaseFps") ?? "60";
                Fps.ItemsSource = (Rates.Contains(now) ? Rates : Rates.Concat(new[] { now }).Where(v => double.TryParse(v, System.Globalization.NumberStyles.Float, System.Globalization.CultureInfo.InvariantCulture, out _))).Select(v => new FpsItem { Value = v }).ToList();
                Fps.SelectedItem = Fps.Items.Cast<FpsItem>().FirstOrDefault(v => v.Value == now);
            }
            filling = false;
            Show();
        }

        void OnApi(object sender, SelectionChangedEventArgs e) { if (!filling) Show(); }

        new void Show()
        {
            var t = Current;
            bool here = t != null && Installer.IsInstalled(t.Exe), ok = t != null && ApiBox.SelectedItem != null;
            Options.Visibility = t != null ? Visibility.Visible : Visibility.Collapsed;
            FpsPanel.Visibility = PlayButton.Visibility = UninstallButton.Visibility = here ? Visibility.Visible : Visibility.Collapsed;
            InstallButton.Content = T.Get(here ? "update" : "install");
            InstallButton.Style = here ? (Style)FindResource(typeof(Button)) : (Style)FindResource("Primary");
            InstallButton.IsEnabled = ok && !busy;
            UninstallButton.IsEnabled = PlayButton.IsEnabled = !busy;
            List.IsEnabled = AddButton.IsEnabled = Options.IsEnabled = !busy;
            if (risk != null) Set(T.Get("blocked"), Bad, T.Get("blockedWhy", risk));
            else if (t == null) Set(T.Get("unsupported"), Warn, T.Get("noexe"));
            else if (here) Set(T.Get("installed"), Good, "");
            else if (t.Api == Api.None) Set(T.Get("unsupported"), Warn, T.Get("unsupportedWhy", t.Found == "" ? T.Get("nothing") : t.Found));
            else Set(T.Get("ready"), Plain, "");
        }

        void Set(string status, Brush color, string why)
        {
            Status.Text = status; Status.Foreground = Dot.Fill = color; Why.Text = why;
            Why.Visibility = why == "" ? Visibility.Collapsed : Visibility.Visible;
        }

        void Say(string text, Brush color) { Message.Text = text; Message.Foreground = color; }

        // Runs slow work off the window's thread; problems become a message.
        async Task Work(Func<string> work)
        {
            busy = true;
            Say(T.Get("working"), Plain);
            Show();
            try { Say(await Task.Run(work), Good); }
            catch (UserException x) { Say(x.Message, Bad); }
            catch (Exception x) { Say(T.Get("error", x.Message), Bad); }
            busy = false;
            OnProgramKeepApi();
        }

        void OnProgramKeepApi()
        {
            var api = (ApiBox.SelectedItem as ApiItem)?.Api;
            OnProgram(null, null);
            filling = true;
            if (api != null) ApiBox.SelectedItem = ApiBox.Items.Cast<ApiItem>().FirstOrDefault(a => a.Api == api);
            filling = false;
            Show();
        }

        async void OnInstall(object sender, RoutedEventArgs e)
        {
            var t = Current;
            if (risk != null || t == null || !(ApiBox.SelectedItem is ApiItem api)) return;
            var missing = Installer.Needed(api.Api).Where(c => !Installer.IsCached(c)).ToList();
            var list = missing.Count == 0 ? "" : T.Get("willDownload", string.Join(", ", missing.Select(c => c.Name + " (" + new Uri(c.Url).Host + ", " + c.MB + " MB)")));
            if (MessageBox.Show(this, T.Get("confirm", game.Name, Path.GetDirectoryName(t.Exe), list), Title, MessageBoxButton.OKCancel) != MessageBoxResult.OK) return;
            await Work(() => { Installer.Install(t, api.Api); return T.Get("done"); });
        }

        async void OnUninstall(object sender, RoutedEventArgs e)
        {
            var t = Current;
            if (t != null) await Work(() => { var kept = Installer.Uninstall(t.Exe); return kept.Count == 0 ? T.Get("removed") : T.Get("kept", string.Join(", ", kept)); });
        }

        void OnFps(object sender, SelectionChangedEventArgs e)
        {
            if (filling || !(Fps.SelectedItem is FpsItem f) || Current == null) return;
            try { Installer.SetSetting(Current.Exe, "BaseFps", f.Value); Say(T.Get("saved"), Good); }
            catch (UserException x) { Say(x.Message, Bad); }
        }

        void OnPlay(object sender, RoutedEventArgs e)
        {
            try
            {
                if (game.LaunchUri != null) Process.Start(game.LaunchUri);
                else Process.Start(new ProcessStartInfo(Current.Exe) { WorkingDirectory = Path.GetDirectoryName(Current.Exe) });
            }
            catch (Exception x) { Say(T.Get("error", x.Message), Bad); }
        }
    }
}
