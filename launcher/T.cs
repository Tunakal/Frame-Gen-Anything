// Texts: Turkish on a Turkish Windows, English elsewhere.
using System.Collections.Generic;
using System.Globalization;

namespace FrameGenAnything
{
    static class T
    {
        public static bool Turkish = CultureInfo.CurrentUICulture.TwoLetterISOLanguageName == "tr";

        static readonly Dictionary<string, string[]> Texts = new Dictionary<string, string[]>
        {
            ["search"] = new[] { "Search games", "Oyun ara" },
            ["add"] = new[] { "Add a game…", "Oyun ekle…" },
            ["pick"] = new[] { "Pick a game on the left.", "Soldan bir oyun seç." },
            ["loading"] = new[] { "Looking at the game…", "Oyun inceleniyor…" },
            ["program"] = new[] { "Game program", "Oyun programı" },
            ["api"] = new[] { "Graphics", "Grafik" },
            ["fps"] = new[] { "Base frame rate", "Taban kare hızı" },
            ["fpsNote"] = new[] { "The screen gets twice as many. Best: half of your screen's refresh rate or less.", "Ekrana iki katı gider. En iyisi: ekran yenileme hızının yarısı veya daha azı." },
            ["nocap"] = new[] { "No limit", "Sınırsız" },
            ["install"] = new[] { "Install", "Kur" },
            ["update"] = new[] { "Reinstall", "Yeniden kur" },
            ["uninstall"] = new[] { "Uninstall", "Kaldır" },
            ["play"] = new[] { "Play", "Oyna" },
            ["installed"] = new[] { "Installed", "Kurulu" },
            ["ready"] = new[] { "Not installed", "Kurulu değil" },
            ["blocked"] = new[] { "Blocked: ban risk", "Engellendi: ban riski" },
            ["blockedWhy"] = new[] { "This looks like an online game or one with anti-cheat ({0}). Frame generation loads files into the game, which can get your account banned.", "Bu oyun çevrim içi veya anti-cheat'li görünüyor ({0}). Frame gen oyuna dosya yüklediği için hesabın banlanabilir." },
            ["unsupported"] = new[] { "Not supported", "Desteklenmiyor" },
            ["unsupportedWhy"] = new[] { "Found: {0}. Supported are DirectX 1-9 and 11. If you know that the game can use one of them, choose it below.", "Bulunan: {0}. Desteklenenler DirectX 1-9 ve 11. Oyunun bunlardan birini kullanabildiğini biliyorsan aşağıdan seç." },
            ["nothing"] = new[] { "nothing known", "bilinen bir şey yok" },
            ["noexe"] = new[] { "No game program found in this folder.", "Bu klasörde oyun programı bulunamadı." },
            ["keys"] = new[] { "In the game:  F9 frame generation on/off   ·   F10 test marker (flashes!)\nTurn off vsync and the frame limit in the game's options. Use it in single player only.", "Oyunda:  F9 frame gen aç/kapat   ·   F10 test işareti (yanıp söner!)\nOyun ayarlarından vsync'i ve FPS sınırını kapat. Yalnızca tek oyunculu oyunlarda kullan." },
            ["confirm"] = new[] { "Install frame generation into {0}?\n\nFolder: {1}\n{2}\nUse it in single player only: in online games it can get you banned.", "{0} oyununa frame gen kurulsun mu?\n\nKlasör: {1}\n{2}\nYalnızca tek oyunculu kullan: çevrim içi oyunlarda ban sebebi olabilir." },
            ["willDownload"] = new[] { "To be downloaded first, from their makers: {0}\n", "Önce yapımcılarından indirilecek: {0}\n" },
            ["working"] = new[] { "Working…", "Çalışıyor…" },
            ["done"] = new[] { "Installed. Start the game.", "Kuruldu. Oyunu başlatabilirsin." },
            ["removed"] = new[] { "Uninstalled.", "Kaldırıldı." },
            ["kept"] = new[] { "Uninstalled. Left in place, because something else changed them: {0}", "Kaldırıldı. Başka bir şey değiştirdiği için bırakılanlar: {0}" },
            ["saved"] = new[] { "Saved.", "Kaydedildi." },
            ["download"] = new[] { "Could not download {0}: {1}", "{0} indirilemedi: {1}" },
            ["hash"] = new[] { "{0} is not the expected file, so it was not used.", "{0} beklenen dosya değil, bu yüzden kullanılmadı." },
            ["running"] = new[] { "Close the game first ({0} is running).", "Önce oyunu kapat ({0} çalışıyor)." },
            ["foreign"] = new[] { "Another mod is already here, nothing was changed. Files in the way: {0}", "Burada başka bir mod var, hiçbir şey değiştirilmedi. Çakışan dosyalar: {0}" },
            ["denied"] = new[] { "Windows does not allow writing to the game's folder. Start this program as administrator and try again.", "Windows oyun klasörüne yazmaya izin vermiyor. Programı yönetici olarak açıp yeniden dene." },
            ["io"] = new[] { "Could not change the files: {0}", "Dosyalar değiştirilemedi: {0}" },
            ["error"] = new[] { "Something went wrong: {0}", "Bir sorun oluştu: {0}" },
        };

        public static string Get(string key, params object[] args)
        {
            var text = Texts[key][Turkish ? 1 : 0];
            return args.Length == 0 ? text : string.Format(text, args);
        }
    }
}
