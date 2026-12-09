// Puts the files into a game's folder and takes them out again. Never overwrites or deletes a file it did not write.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Net;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;

namespace InBetween
{
    /// <summary>A problem the user can understand. Already translated.</summary>
    public class UserException : Exception { public UserException(string m) : base(m) { } }

    static class Installer
    {
        const string ManifestName = "inbetween.txt"; // one line per file: sha256 *relative path
        const string OldManifestName = "frame-gen-anything.txt"; // written before the launcher was renamed; still read

        // The list in this folder, under the new name or the old one; null if there is none.
        static string ManifestPath(string dir) => new[] { ManifestName, OldManifestName }.Select(n => Path.Combine(dir, n)).FirstOrDefault(File.Exists);

        // Not ours to redistribute, so they come from their makers. Pinned: a different file is refused.
        public class Component { public string Name, Url, Sha, File; public double MB; }
        public static readonly Component DgVoodoo = new Component { Name = "dgVoodoo 2.87.6", MB = 9.2, File = "dgVoodoo2_87_6.zip", Url = "https://github.com/dege-diosg/dgVoodoo2/releases/download/2.87.6/dgVoodoo2_87_6.zip", Sha = "9afa493396feec7108f42a2d97661eef96bbaac5addf0dfb5cfbc3001cd76a0a" };
        public static readonly Component ReShade = new Component { Name = "ReShade 6.8.0", MB = 4.3, File = "ReShade_Setup_6.8.0_Addon.exe", Url = "https://reshade.me/downloads/ReShade_Setup_6.8.0_Addon.exe", Sha = "afe4c8f13048306307983b8b3d41d5bf00a86820440b0e57dea10950e1176445" };

        public static IEnumerable<Component> Needed(Api api) => api == Api.D3D11 ? new[] { ReShade } : new[] { ReShade, DgVoodoo };
        public static bool IsCached(Component c) { var p = Path.Combine(Games.ComponentsDir, c.File); return File.Exists(p) && Hash(File.ReadAllBytes(p)) == c.Sha; }

        static string Hash(byte[] b) { using (var h = SHA256.Create()) return string.Concat(h.ComputeHash(b).Select(x => x.ToString("x2"))); }

        static byte[] Fetch(Component c)
        {
            var path = Path.Combine(Games.ComponentsDir, c.File);
            if (File.Exists(path)) { var have = File.ReadAllBytes(path); if (Hash(have) == c.Sha) return have; }
            ServicePointManager.SecurityProtocol |= SecurityProtocolType.Tls12;
            byte[] data;
            try
            {
                using (var web = new WebClient()) { web.Headers["User-Agent"] = "InBetween"; data = web.DownloadData(c.Url); }
            }
            catch (WebException e) { throw new UserException(T.Get("download", c.Name, e.Message)); }
            if (Hash(data) != c.Sha) throw new UserException(T.Get("hash", c.Name));
            File.WriteAllBytes(path, data);
            return data;
        }

        // The ReShade installer is a program with a zip behind it, and a signature behind that: cut the zip out.
        static ZipArchive Zip(byte[] b)
        {
            for (int e = b.Length - 22; e >= 0; e--)
                if (b[e] == 0x50 && b[e + 1] == 0x4B && b[e + 2] == 5 && b[e + 3] == 6)
                {
                    long size = BitConverter.ToUInt32(b, e + 12), offset = BitConverter.ToUInt32(b, e + 16), start = e - size - offset;
                    if (start < 0) continue;
                    return new ZipArchive(new MemoryStream(b, (int)start, e + 22 - (int)start), ZipArchiveMode.Read);
                }
            throw new InvalidDataException("no zip");
        }

        static byte[] Entry(ZipArchive zip, string name)
        {
            var entry = zip.Entries.First(x => x.FullName.Replace('\\', '/').Equals(name, StringComparison.OrdinalIgnoreCase));
            using (var s = entry.Open()) using (var m = new MemoryStream()) { s.CopyTo(m); return m.ToArray(); }
        }

        static byte[] Resource(string name)
        {
            using (var s = Assembly.GetExecutingAssembly().GetManifestResourceStream(name)) using (var m = new MemoryStream()) { s.CopyTo(m); return m.ToArray(); }
        }

        static byte[] Config(byte[] original, Api api)
        {
            var latin = Encoding.GetEncoding(28591);
            var text = latin.GetString(original);
            void Set(string key, string value, string only = null) =>
                text = Regex.Replace(text, "(?m)^(" + key + @"[ \t]*=)[ \t]*" + (only ?? @"[^\r\n]*"), m => m.Groups[1].Value + " " + value);
            Set("OutputAPI", "d3d11_fl11_0"); Set("CaptureMouse", "false"); Set("dgVoodooWatermark", "false");
            Set("PresentationModel", "flip_discard"); Set("ForceVerticalSync", "false"); Set("VRAM", "1024", @"256(?=[ \t]*\r?$)");
            if (api != Api.D3D9) // old games switch the screen to 640x480: keep them in a borderless window instead
            {
                Set("FullScreenMode", "false"); Set("AppControlledScreenMode", "false"); Set("WindowedAttributes", "borderless, fullscreensize");
            }
            return latin.GetBytes(text);
        }

        static Dictionary<string, byte[]> Build(Target t, Api api)
        {
            var files = new Dictionary<string, byte[]>();
            using (var rs = Zip(Fetch(ReShade))) files["dxgi.dll"] = Entry(rs, t.Is64 ? "ReShade64.dll" : "ReShade32.dll");
            files[t.Is64 ? "dx9fg.addon64" : "dx9fg.addon32"] = Resource(t.Is64 ? "addon64" : "addon32");
            files["ReShade.ini"] = Encoding.ASCII.GetBytes("[DX9FG]\r\nEnabled=1\r\nBaseFps=60\r\n\r\n[OVERLAY]\r\nTutorialProgress=4\r\n");
            if (api == Api.D3D11) return files;
            using (var dg = Zip(Fetch(DgVoodoo)))
            {
                var dir = t.Is64 ? "MS/x64/" : "MS/x86/";
                files["dgVoodoo.conf"] = Config(Entry(dg, "dgVoodoo.conf"), api);
                if (api == Api.D3D9 && !t.Is64) // see src/d3d9_switch.cpp: keeps game launchers working
                {
                    files["D3D9.dll"] = Resource("switch");
                    files[@"dx9fg\D3D9.dll"] = Entry(dg, dir + "D3D9.dll");
                    files[@"dx9fg\dgVoodoo.conf"] = files["dgVoodoo.conf"];
                }
                else if (api == Api.D3D9) files["D3D9.dll"] = Entry(dg, dir + "D3D9.dll");
                else if (api == Api.D3D8) files["D3D8.dll"] = Entry(dg, dir + "D3D8.dll");
                else { files["DDraw.dll"] = Entry(dg, dir + "DDraw.dll"); files["D3DImm.dll"] = Entry(dg, dir + "D3DImm.dll"); }
            }
            return files;
        }

        // Files people (or ReShade) edit: they stay ours when changed.
        static bool IsSettings(string name) => name.EndsWith(".ini", StringComparison.OrdinalIgnoreCase) || name.EndsWith(".conf", StringComparison.OrdinalIgnoreCase);

        static Dictionary<string, string> Manifest(string dir)
        {
            var path = ManifestPath(dir);
            var map = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            if (path != null)
                foreach (var m in File.ReadAllLines(path).Select(l => Regex.Match(l, @"^([0-9a-f]{64}) \*([\w.\\-]+)$")).Where(m => m.Success))
                    if (!m.Groups[2].Value.Contains("..") && !Path.IsPathRooted(m.Groups[2].Value)) map[m.Groups[2].Value] = m.Groups[1].Value;
            return map;
        }

        public static bool IsInstalled(string exe) => ManifestPath(Path.GetDirectoryName(exe)) != null;

        static void RefuseIfRunning(string dir)
        {
            foreach (var p in Process.GetProcesses())
                using (p)
                {
                    string path = null;
                    try { path = p.MainModule.FileName; } catch (Exception e) when (e is System.ComponentModel.Win32Exception || e is InvalidOperationException) { }
                    if (path != null && path.StartsWith(dir.TrimEnd('\\') + "\\", StringComparison.OrdinalIgnoreCase)) throw new UserException(T.Get("running", Path.GetFileName(path)));
                }
        }

        public static void Install(Target t, Api api)
        {
            if (!t.Possible.Contains(api)) throw new UserException(T.Get("unsupported"));
            var dir = Path.GetDirectoryName(t.Exe);
            RefuseIfRunning(dir);
            var files = Build(t, api);
            var old = Manifest(dir);
            bool Ours(string name)
            {
                if (!old.TryGetValue(name, out var sha)) return false;
                return IsSettings(name) || Hash(File.ReadAllBytes(Path.Combine(dir, name))) == sha;
            }
            var foreign = files.Keys.Where(f => File.Exists(Path.Combine(dir, f)) && !Ours(f)).ToList();
            if (foreign.Count > 0) throw new UserException(T.Get("foreign", string.Join(", ", foreign)));
            Guarded(() =>
            {
                // An update to another API must not leave the old one's files behind.
                foreach (var f in old.Keys.Where(f => !files.ContainsKey(f) && File.Exists(Path.Combine(dir, f)) && Ours(f))) File.Delete(Path.Combine(dir, f));
                // First the list, then the files: if this stops half way, uninstall still knows everything.
                File.WriteAllLines(Path.Combine(dir, ManifestName), new[] { "Files installed by InBetween (frame generation). Uninstall with its launcher." }.Concat(files.Select(f => Hash(f.Value) + " *" + f.Key)));
                File.Delete(Path.Combine(dir, OldManifestName)); // the new list replaces the one from before the rename
                foreach (var f in files)
                {
                    var path = Path.Combine(dir, f.Key);
                    if (File.Exists(path) && f.Key == "ReShade.ini") continue; // keep the player's settings
                    Directory.CreateDirectory(Path.GetDirectoryName(path));
                    File.WriteAllBytes(path, f.Value);
                }
            });
        }

        /// <summary>Returns files that were changed by someone else and therefore left in place.</summary>
        public static List<string> Uninstall(string exe)
        {
            var dir = Path.GetDirectoryName(exe);
            RefuseIfRunning(dir);
            var kept = new List<string>();
            if (!IsInstalled(exe)) return kept;
            Guarded(() =>
            {
                foreach (var f in Manifest(dir))
                {
                    var path = Path.Combine(dir, f.Key);
                    if (!File.Exists(path)) continue;
                    if (IsSettings(f.Key) || Hash(File.ReadAllBytes(path)) == f.Value) File.Delete(path); else kept.Add(f.Key);
                }
                File.Delete(Path.Combine(dir, "ReShade.log"));
                var sub = Path.Combine(dir, "dx9fg");
                if (Directory.Exists(sub) && !Directory.EnumerateFileSystemEntries(sub).Any()) Directory.Delete(sub);
                File.Delete(Path.Combine(dir, ManifestName));
                File.Delete(Path.Combine(dir, OldManifestName));
            });
            return kept;
        }

        static void Guarded(Action a)
        {
            try { a(); }
            catch (UnauthorizedAccessException) { throw new UserException(T.Get("denied")); }
            catch (IOException e) { throw new UserException(T.Get("io", e.Message)); }
        }

        // ---------------------------------------------------------------- settings in ReShade.ini, [DX9FG]
        public static string GetSetting(string exe, string key)
        {
            var path = Path.Combine(Path.GetDirectoryName(exe), "ReShade.ini");
            var section = "";
            if (File.Exists(path))
                foreach (var line in File.ReadAllLines(path))
                    if (line.StartsWith("[")) section = line.Trim();
                    else if (section == "[DX9FG]" && line.StartsWith(key + "=")) return line.Substring(key.Length + 1).Trim();
            return null;
        }

        public static void SetSetting(string exe, string key, string value)
        {
            var dir = Path.GetDirectoryName(exe);
            RefuseIfRunning(dir); // ReShade writes the file too
            var path = Path.Combine(dir, "ReShade.ini");
            var lines = File.Exists(path) ? File.ReadAllLines(path).ToList() : new List<string>();
            int head = lines.FindIndex(l => l.Trim() == "[DX9FG]");
            if (head < 0) { lines.Insert(0, "[DX9FG]"); head = 0; }
            int end = lines.FindIndex(head + 1, l => l.StartsWith("[")); if (end < 0) end = lines.Count;
            int at = lines.FindIndex(head + 1, end - head - 1, l => l.StartsWith(key + "="));
            if (at >= 0) lines[at] = key + "=" + value; else lines.Insert(head + 1, key + "=" + value);
            Guarded(() => File.WriteAllLines(path, lines));
        }
    }
}
