// Colours, the launcher's own settings, the install history and cover pictures.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Net;
using System.Text;
using System.Web.Script.Serialization;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using Microsoft.Win32;

namespace FrameGenAnything
{
    static class Look
    {
        //                       key           dark         light
        static readonly string[] Colors = {
            "Side",       "#E610151D", "#B3FFFFFF",
            "Card",       "#FF151B24", "#FFFFFFFF",
            "Input",      "#FF1C2430", "#FFEAF0F7",
            "Line",       "#FF2A3441", "#FFCDD8E5",
            "Hover",      "#14FFFFFF", "#120A74C9",
            "Text",       "#FFF2F5F9", "#FF111A26",
            "Muted",      "#FF97A4B5", "#FF4F5E72",
            "Accent",     "#FF4CC2FF", "#FF0A72C4",
            "OnAccent",   "#FF04202F", "#FFFFFFFF",
            "AccentSoft", "#FF12293A", "#FFDCEDFB",
            "Good",       "#FF4CD98A", "#FF0E7A3F",
            "Warn",       "#FFF2C14E", "#FF8A5B00",
            "WarnSoft",   "#FF2B2516", "#FFFFF3D6",
            "Bad",        "#FFFF8A80", "#FFB3261E",
        };
        //                   brush   stop      dark         light
        static readonly string[] Stops = {
            "Bg",    "0",  "#FF0E141D", "#FFEEF3F9",   // top
            "Bg",    "1",  "#FF07090D", "#FFDCE5F0",   // bottom
            "Glow",  "0",  "#301B7FB8", "#5C4CB4FF",   // lower left, blue
            "Glow",  "1",  "#001B7FB8", "#004CB4FF",
            "Glow2", "0",  "#1C7B6CFF", "#407B6CFF",   // upper right, violet
            "Glow2", "1",  "#007B6CFF", "#007B6CFF",
            "Fade",  "0",  "#000E141D", "#00EEF3F9",   // over a game's wide picture: see-through at the top,
            "Fade",  "1",  "#FF0B1018", "#FFE6EDF5",   // the window's colour at the bottom
        };

        static Color C(string s) => (Color)ColorConverter.ConvertFromString(s);

        /// <summary>Same brushes all the time, only their colours change: so they can glide from one theme to the other.</summary>
        public static void Apply(bool light, bool glide = false)
        {
            // A brush that is being animated cannot be frozen, and the resources freeze what they can: so every colour is an animation, even a zero-length one, from the start.
            var r = Application.Current.Resources;
            var time = TimeSpan.FromMilliseconds(glide ? 380 : 0);
            void Set(System.Windows.Media.Animation.Animatable a, DependencyProperty p, string color) =>
                a.BeginAnimation(p, new System.Windows.Media.Animation.ColorAnimation(C(color), time) { EasingFunction = new System.Windows.Media.Animation.CubicEase() });
            var fresh = !(r["Bg"] is GradientBrush);
            var made = new Dictionary<string, Brush>();
            Brush Get(string key, Func<Brush> make) => fresh ? (made.TryGetValue(key, out var b) ? b : made[key] = make()) : (Brush)r[key];
            GradientStopCollection Two(double first) => new GradientStopCollection { new GradientStop { Offset = first }, new GradientStop { Offset = 1 } };
            for (int i = 0; i < Colors.Length; i += 3) Set((SolidColorBrush)Get(Colors[i], () => new SolidColorBrush()), SolidColorBrush.ColorProperty, Colors[i + (light ? 2 : 1)]);
            for (int i = 0; i < Stops.Length; i += 4) Set(((GradientBrush)Get(Stops[i], () => Stops[i] == "Fade" ? new LinearGradientBrush(Two(0.25), 90) : Stops[i] == "Bg" ? (Brush)new LinearGradientBrush(Two(0), 90) : new RadialGradientBrush(Two(0)))).GradientStops[int.Parse(Stops[i + 1])], GradientStop.ColorProperty, Stops[i + (light ? 3 : 2)]);
            foreach (var m in made) r[m.Key] = m.Value;
        }
    }

    static class Settings
    {
        static string FilePath => Path.Combine(Games.DataDir, "settings.txt");

        public static string Get(string key, string otherwise)
        {
            try { return (File.Exists(FilePath) ? File.ReadAllLines(FilePath).FirstOrDefault(l => l.StartsWith(key + "="))?.Substring(key.Length + 1) : null) ?? otherwise; }
            catch (IOException) { return otherwise; }
        }

        public static bool On(string key, bool otherwise) => Get(key, otherwise ? "1" : "0") == "1";

        public static void Set(string key, string value)
        {
            try { File.WriteAllLines(FilePath, (File.Exists(FilePath) ? File.ReadAllLines(FilePath) : new string[0]).Where(l => !l.StartsWith(key + "=")).Concat(new[] { key + "=" + value })); }
            catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) { } // only a preference
        }

        public static void Set(string key, bool value) => Set(key, value ? "1" : "0");
    }

    class HistoryItem
    {
        public DateTime Time;
        public string Action, Detail_;
        public string Name { get; set; }
        public string Folder { get; set; }
        public string Detail => Detail_;
        public string When => Time.ToString("g", CultureInfo.GetCultureInfo(T.Turkish ? "tr-TR" : "en-US"));
        public string ActionText => T.Get(Action == "install" ? "wasInstalled" : "wasRemoved");

        static string FilePath => Path.Combine(Games.DataDir, "history.txt");

        public static void Add(string action, string name, string folder, string detail)
        {
            try { File.AppendAllText(FilePath, string.Join("\t", DateTime.Now.ToString("s"), action, name.Replace('\t', ' '), folder, detail) + "\r\n"); }
            catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) { } // the installation itself worked
        }

        /// <summary>Newest first.</summary>
        public static List<HistoryItem> All()
        {
            try
            {
                if (!File.Exists(FilePath)) return new List<HistoryItem>();
                return File.ReadAllLines(FilePath).Select(l => l.Split('\t')).Where(p => p.Length == 5 && DateTime.TryParse(p[0], CultureInfo.InvariantCulture, DateTimeStyles.None, out _))
                    .Select(p => new HistoryItem { Time = DateTime.Parse(p[0], CultureInfo.InvariantCulture), Action = p[1], Name = p[2], Folder = p[3], Detail_ = p[4] }).Reverse().ToList();
            }
            catch (IOException) { return new List<HistoryItem>(); }
        }
    }

    static class Covers
    {
        static Dictionary<string, Dictionary<string, string>> epic; // catalogue id -> picture type -> address

        /// <summary>Not on the window's thread: reads files and may download. Null if there is no picture.</summary>
        public static ImageSource Get(Game g, bool wide)
        {
            try
            {
                string file = g.SteamId != null ? Steam(g.SteamId, wide) : g.EpicId != null ? Epic(g.EpicId, wide) : null;
                return file == null ? null : Load(file, wide ? 1100 : 364);
            }
            catch (Exception e) when (!(e is OutOfMemoryException)) { return null; } // a picture is never worth an error
        }

        static ImageSource Load(string file, int width)
        {
            var b = new BitmapImage();
            b.BeginInit();
            b.CacheOption = BitmapCacheOption.OnLoad;
            b.DecodePixelWidth = width;
            b.UriSource = new Uri(file);
            b.EndInit();
            b.Freeze();
            return b;
        }

        // Steam keeps every game's pictures on the disk, in one of two layouts.
        static string Steam(string id, bool wide)
        {
            var steam = Registry.GetValue(@"HKEY_CURRENT_USER\Software\Valve\Steam", "SteamPath", null) as string;
            var dir = steam == null ? null : Path.Combine(steam.Replace('/', '\\'), "appcache", "librarycache", id);
            if (dir == null || !Directory.Exists(dir)) return null;
            var names = wide ? new[] { "library_hero.jpg", "library_header.jpg", "header.jpg" } : new[] { "library_600x900.jpg", "library_capsule.jpg", "library_header.jpg", "header.jpg" };
            return names.SelectMany(n => Directory.GetFiles(dir, n, SearchOption.AllDirectories)).FirstOrDefault();
        }

        // Epic keeps only the addresses.
        static string Epic(string id, bool wide)
        {
            var file = Path.Combine(Directory.CreateDirectory(Path.Combine(Games.DataDir, "covers")).FullName, string.Concat(id.Where(char.IsLetterOrDigit)) + (wide ? "-wide" : "") + ".jpg");
            if (File.Exists(file)) return file;
            if (!Settings.On("Covers", true)) return null;
            lock (typeof(Covers))
                if (epic == null)
                {
                    epic = new Dictionary<string, Dictionary<string, string>>();
                    var cat = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData), @"Epic\EpicGamesLauncher\Data\Catalog\catcache.bin");
                    if (File.Exists(cat))
                        foreach (var item in new JavaScriptSerializer { MaxJsonLength = int.MaxValue }.Deserialize<List<Dictionary<string, object>>>(Encoding.UTF8.GetString(Convert.FromBase64String(File.ReadAllText(cat)))))
                            if (item.TryGetValue("id", out var i) && i is string key && item.TryGetValue("keyImages", out var k) && k is System.Collections.IEnumerable list)
                                epic[key] = list.OfType<Dictionary<string, object>>().Where(p => p.ContainsKey("type") && p.ContainsKey("url")).GroupBy(p => p["type"] as string ?? "").ToDictionary(p => p.Key, p => p.First()["url"] as string);
                }
            if (!epic.TryGetValue(id, out var pictures) || !pictures.TryGetValue(wide ? "DieselGameBox" : "DieselGameBoxTall", out var url)) return null;
            if (!Uri.TryCreate(url, UriKind.Absolute, out var u) || u.Scheme != "https" || !u.Host.EndsWith(".epicgames.com")) return null;
            ServicePointManager.SecurityProtocol |= SecurityProtocolType.Tls12;
            var part = file + "." + Guid.NewGuid().ToString("N");
            using (var web = new WebClient()) { web.Headers["User-Agent"] = "FrameGenAnything"; web.DownloadFile(u.AbsoluteUri + (wide ? "?w=1280&h=720&resize=1" : "?w=480&h=640&resize=1"), part); }
            if (File.Exists(file)) File.Delete(part); else File.Move(part, file);
            return file;
        }
    }
}
