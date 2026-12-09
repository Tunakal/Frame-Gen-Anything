// Finds installed games (Steam, Epic, GOG, added by hand) and the program inside a game's folder that draws the picture.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using System.Web.Script.Serialization;
using Microsoft.Win32;

namespace InBetween
{
    public class Game
    {
        public string Name { get; set; }
        public string Store { get; set; }
        public string Root;       // the game's folder
        public string ExeHint;    // the program the store starts, if known
        public string LaunchUri;  // how the store starts it; null = start the program itself
        public string SteamId, EpicId;
    }

    static class Games
    {
        public static string DataDir => dataDir.Value;
        // The launcher was called Frame Gen Anything before: its settings, history and covers move over once.
        static readonly Lazy<string> dataDir = new Lazy<string>(() =>
        {
            var local = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
            string dir = Path.Combine(local, "InBetween"), old = Path.Combine(local, "FrameGenAnything");
            if (!Directory.Exists(dir) && Directory.Exists(old))
                try { Directory.Move(old, dir); }
                catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) { } // in use: start fresh
            return Directory.CreateDirectory(dir).FullName;
        });
        static string ManualFile => Path.Combine(DataDir, "games.txt");
        public static string ComponentsDir => Directory.CreateDirectory(Path.Combine(DataDir, "components")).FullName;

        public static List<Game> FindAll()
        {
            var all = new List<Game>();
            foreach (var find in new Func<IEnumerable<Game>>[] { Steam, Epic, Gog, Manual })
                try { all.AddRange(find()); } catch (Exception e) when (!(e is OutOfMemoryException)) { } // one broken store must not hide the others
            return all.Where(g => Directory.Exists(g.Root))
                .GroupBy(g => (g.Store == "PC" ? g.ExeHint ?? g.Root : g.Root).ToLowerInvariant()).Select(g => g.First())
                .OrderBy(g => g.Name, StringComparer.CurrentCultureIgnoreCase).ToList();
        }

        static IEnumerable<Game> Steam()
        {
            var steam = Registry.GetValue(@"HKEY_CURRENT_USER\Software\Valve\Steam", "SteamPath", null) as string;
            if (steam == null) yield break;
            var vdf = Path.Combine(steam, "steamapps", "libraryfolders.vdf");
            if (!File.Exists(vdf)) yield break;
            var libraries = Regex.Matches(File.ReadAllText(vdf), "\"path\"\\s+\"([^\"]+)\"").Cast<Match>().Select(m => m.Groups[1].Value.Replace(@"\\", @"\"));
            foreach (var apps in libraries.Select(l => Path.Combine(l, "steamapps")).Where(Directory.Exists))
                foreach (var file in Directory.GetFiles(apps, "appmanifest_*.acf"))
                {
                    var text = File.ReadAllText(file);
                    string Get(string key) => Regex.Match(text, "\"" + key + "\"\\s+\"([^\"]*)\"").Groups[1].Value;
                    var id = Get("appid");
                    if (id == "228980" || id == "431960" || id == "365670" || Get("name").StartsWith("Proton") || Get("installdir") == "") continue; // not games
                    yield return new Game { Name = Get("name"), Store = "Steam", SteamId = id, Root = Path.Combine(apps, "common", Get("installdir")), LaunchUri = "steam://rungameid/" + id };
                }
        }

        static IEnumerable<Game> Epic()
        {
            var dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData), @"Epic\EpicGamesLauncher\Data\Manifests");
            if (!Directory.Exists(dir)) yield break;
            foreach (var file in Directory.GetFiles(dir, "*.item"))
            {
                Dictionary<string, object> m;
                try { m = new JavaScriptSerializer { MaxJsonLength = int.MaxValue }.Deserialize<Dictionary<string, object>>(File.ReadAllText(file)); }
                catch (Exception) { continue; }
                string Get(string key) => m.TryGetValue(key, out var v) ? v as string ?? "" : "";
                var isGame = m.TryGetValue("AppCategories", out var c) && c is System.Collections.IEnumerable list && list.Cast<object>().Any(x => (x as string) == "games");
                if (!isGame || Get("InstallLocation") == "") continue;
                var id = Uri.EscapeDataString(Get("CatalogNamespace") + ":" + Get("CatalogItemId") + ":" + Get("AppName"));
                yield return new Game
                {
                    Name = Get("DisplayName"), Store = "Epic", EpicId = Get("CatalogItemId"), Root = Get("InstallLocation"), LaunchUri = "com.epicgames.launcher://apps/" + id + "?action=launch&silent=true",
                    ExeHint = Get("LaunchExecutable") == "" ? null : Path.Combine(Get("InstallLocation"), Get("LaunchExecutable").Replace('/', '\\'))
                };
            }
        }

        static IEnumerable<Game> Gog()
        {
            using (var key = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry32).OpenSubKey(@"SOFTWARE\GOG.com\Games"))
            {
                if (key == null) yield break;
                foreach (var name in key.GetSubKeyNames())
                    using (var g = key.OpenSubKey(name))
                        if (g?.GetValue("path") is string path)
                            yield return new Game { Name = g.GetValue("gameName") as string ?? name, Store = "GOG", Root = path, ExeHint = g.GetValue("exe") as string };
            }
        }

        static IEnumerable<Game> Manual() => File.Exists(ManualFile) ? File.ReadAllLines(ManualFile).Where(p => File.Exists(p) || Directory.Exists(p)).Select(FromPath) : Enumerable.Empty<Game>();

        // A program, or a whole folder whose program we look for ourselves.
        static Game FromPath(string path) => Directory.Exists(path) ? new Game { Name = Path.GetFileName(path), Store = "PC", Root = path }
            : new Game { Name = Path.GetFileNameWithoutExtension(path), Store = "PC", Root = Path.GetDirectoryName(path), ExeHint = path };

        public static Game Add(string path)
        {
            var known = File.Exists(ManualFile) ? File.ReadAllLines(ManualFile) : new string[0];
            if (!known.Contains(path, StringComparer.OrdinalIgnoreCase)) File.AppendAllLines(ManualFile, new[] { path });
            return FromPath(path);
        }

        /// <summary>Takes a game added by hand off the list. Its files stay.</summary>
        public static void Forget(Game g)
        {
            if (File.Exists(ManualFile)) File.WriteAllLines(ManualFile, File.ReadAllLines(ManualFile).Where(l => !l.Equals(g.ExeHint ?? g.Root, StringComparison.OrdinalIgnoreCase)).ToArray());
        }

        public static IEnumerable<string> Files(string dir, int depth, Func<string, bool> keep)
        {
            string[] files, dirs;
            try { files = Directory.GetFiles(dir); dirs = depth > 0 ? Directory.GetDirectories(dir) : new string[0]; }
            catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) { yield break; }
            foreach (var f in files.Where(keep)) yield return f;
            foreach (var d in dirs)
            {
                try { if ((File.GetAttributes(d) & FileAttributes.ReparsePoint) != 0) continue; } // no links: could loop
                catch (IOException) { continue; }
                foreach (var f in Files(d, depth - 1, keep)) yield return f;
            }
        }

        static readonly Regex NotTheGame = new Regex("unins|setup|redist|crash|report|vc_|vcredist|dxwebsetup|helper|overlay|touchup|cleanup|dotnet|prereq|install|server|editor|config|benchmark|dgvoodoocpl|launcher|vconsole", RegexOptions.IgnoreCase);

        /// <summary>Programs that could be the game, best guess first.</summary>
        public static List<Target> Candidates(Game game)
        {
            if (game.Store == "PC" && game.ExeHint != null) return new List<Target> { Target.Read(game.ExeHint) };
            return Files(game.Root, 5, f => f.EndsWith(".exe", StringComparison.OrdinalIgnoreCase) && !NotTheGame.IsMatch(Path.GetFileName(f)))
                .OrderByDescending(f => new FileInfo(f).Length).Take(12).Select(Target.Read)
                .OrderByDescending(t => t.Api != Api.None)
                .ThenBy(t => Path.GetFileName(t.Exe).StartsWith("launch", StringComparison.OrdinalIgnoreCase))
                .ThenByDescending(t => t.Api != Api.None && string.Equals(t.Exe, game.ExeHint, StringComparison.OrdinalIgnoreCase))
                .ThenByDescending(t => new FileInfo(t.Exe).Length).ToList();
        }

        static readonly HashSet<string> OnlineSteam = new HashSet<string> { "10", "240", "440", "550", "570", "730", "252490", "359550", "578080", "1085660", "1172470", "1422450", "1938090", "2767030" };
        static readonly Regex OnlineName = new Regex("^(fortnite|valorant|league of legends|rocket league|counter-strike|dota 2|team fortress 2|deadlock|apex legends|marvel rivals|pubg|destiny 2|overwatch|genshin|roblox)", RegexOptions.IgnoreCase);
        static readonly Regex AntiCheat = new Regex(@"easyanticheat|battleye|^be(service|client)|start_protected_game|eaanticheat|anticheatexpert|^ace-|xigncode|gameguard|nprotect|punkbuster|^vgk|vanguard|mhyprot|faceit|equ8|anticheat", RegexOptions.IgnoreCase);

        /// <summary>Why installing here could get the player banned, or null.</summary>
        public static string BanRisk(Game game)
        {
            if ((game.SteamId != null && OnlineSteam.Contains(game.SteamId)) || OnlineName.IsMatch(game.Name)) return game.Name;
            return BanRisk(game.Root);
        }

        static string BanRisk(string root)
        {
            foreach (var f in Files(root, 3, _ => true))
            {
                var name = Path.GetFileName(f);
                if (AntiCheat.IsMatch(name)) return name;
                var dir = Path.GetFileName(Path.GetDirectoryName(f));
                if (Path.GetDirectoryName(f).Length > root.TrimEnd('\\').Length && AntiCheat.IsMatch(dir)) return dir;
            }
            return null;
        }
    }
}
