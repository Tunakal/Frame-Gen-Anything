// Is there a newer InBetween on GitHub? If so, fetch it and put it in place of this program.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net;
using System.Reflection;
using System.Security.Cryptography;
using System.Web.Script.Serialization;

namespace InBetween
{
    static class Updater
    {
        const string Latest = "https://api.github.com/repos/Tunakal/InBetween/releases/latest";

        public class Release { public Version Version; public string Tag, Url, Page, Sha; public double MB; }

        public static Version Current => Assembly.GetExecutingAssembly().GetName().Version;
        static string Self => Process.GetCurrentProcess().MainModule.FileName;

        /// <summary>Not on the window's thread. The newer release, or null (also when offline).</summary>
        public static Release Check()
        {
            try
            {
                ServicePointManager.SecurityProtocol |= SecurityProtocolType.Tls12;
                string json;
                using (var web = new WebClient()) { web.Headers["User-Agent"] = "InBetween"; json = web.DownloadString(Latest); }
                var r = new JavaScriptSerializer().Deserialize<Dictionary<string, object>>(json);
                var tag = r["tag_name"] as string ?? "";
                if (!Version.TryParse(tag.TrimStart('v'), out var v) || Norm(v) <= Norm(Current)) return null;
                var asset = ((System.Collections.ArrayList)r["assets"]).OfType<Dictionary<string, object>>()
                    .FirstOrDefault(a => (a["name"] as string ?? "").EndsWith(".exe", StringComparison.OrdinalIgnoreCase));
                var page = r["html_url"] as string;
                if (asset == null) return new Release { Version = v, Tag = tag, Page = page };
                var digest = asset.TryGetValue("digest", out var d) ? d as string : null;
                return new Release
                {
                    Version = v, Tag = tag, Page = page, Url = asset["browser_download_url"] as string,
                    Sha = digest != null && digest.StartsWith("sha256:") ? digest.Substring(7) : null,
                    MB = Math.Round(Convert.ToDouble(asset["size"]) / (1 << 20), 1),
                };
            }
            catch (Exception e) when (!(e is OutOfMemoryException)) { return null; } // a check that fails says nothing
        }

        // 0.2.0 and 0.2.0.0 are the same version.
        static Version Norm(Version v) => new Version(v.Major, v.Minor, Math.Max(v.Build, 0), Math.Max(v.Revision, 0));

        /// <summary>Not on the window's thread. Downloads the new program and swaps it in; then start it and close this one.
        /// Throws UserException if that is not possible here (the release page can be opened instead).</summary>
        public static string Install(Release r)
        {
            if (r.Url == null || !Uri.TryCreate(r.Url, UriKind.Absolute, out var u) || u.Scheme != "https" || !(u.Host == "github.com" || u.Host.EndsWith(".githubusercontent.com")))
                throw new UserException(T.Get("updateManual"));
            var dir = Directory.CreateDirectory(Path.Combine(Games.DataDir, "update")).FullName;
            var file = Path.Combine(dir, "InBetween.exe");
            byte[] data;
            try
            {
                ServicePointManager.SecurityProtocol |= SecurityProtocolType.Tls12;
                using (var web = new WebClient()) { web.Headers["User-Agent"] = "InBetween"; data = web.DownloadData(u); }
            }
            catch (WebException e) { throw new UserException(T.Get("download", "InBetween " + r.Tag, e.Message)); }
            using (var h = SHA256.Create())
                if (r.Sha == null || !string.Concat(h.ComputeHash(data).Select(b => b.ToString("x2"))).Equals(r.Sha, StringComparison.OrdinalIgnoreCase))
                    throw new UserException(T.Get("hash", "InBetween " + r.Tag));
            File.WriteAllBytes(file, data);
            // A running program cannot be overwritten, but it can be renamed: the old one steps aside.
            var self = Self;
            var old = self + ".old";
            try
            {
                if (File.Exists(old)) File.Delete(old);
                File.Move(self, old);
                try { File.Copy(file, self); }
                catch { File.Move(old, self); throw; }
            }
            catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) { throw new UserException(T.Get("updateManual")); }
            return self;
        }

        /// <summary>After an update: the old program that stepped aside. It may still be closing, so try for a few seconds.</summary>
        public static void CleanUp()
        {
            var old = Self + ".old";
            if (!File.Exists(old)) return;
            System.Threading.Tasks.Task.Run(async () =>
            {
                for (int i = 0; i < 40 && File.Exists(old); i++)
                {
                    try { File.Delete(old); }
                    catch (Exception e) when (e is IOException || e is UnauthorizedAccessException) { await System.Threading.Tasks.Task.Delay(250); }
                }
            });
        }
    }
}
