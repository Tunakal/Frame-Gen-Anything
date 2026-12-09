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
            ["loading"] = new[] { "Looking at the game…", "Oyun inceleniyor…" },
            ["program"] = new[] { "Game program", "Oyun programı" },
            ["api"] = new[] { "Graphics", "Grafik" },
            ["fps"] = new[] { "Base frame rate", "Taban kare hızı" },
            ["parts"] = new[] { "Frame generation", "Kare üretimi" },
            ["fpsNote"] = new[] { "The screen gets {0} times as many: {1}. Keep it at or below your screen's refresh rate ({2} Hz).", "Ekrana {0} katı gider: {1}. Ekranının yenileme hızını ({2} Hz) geçmemeli." },
            ["fpsOver"] = new[] { "That is more than your screen shows ({0} Hz): pick a lower base frame rate or multiplier.", "Bu, ekranının gösterebileceğinden fazla ({0} Hz): taban kare hızını veya çarpanı düşür." },
            ["keysHint"] = new[] { "Click a key to change it.", "Değiştirmek için tuşa tıkla." },
            ["keysLater"] = new[] { "Keys can be changed after installing.", "Tuşlar kurulumdan sonra değiştirilebilir." },
            ["keysPress"] = new[] { "Press the new key. Esc: cancel.", "Yeni tuşa bas. Esc: vazgeç." },
            ["keysReset"] = new[] { "Default keys", "Varsayılan tuşlar" },
            ["keyTaken"] = new[] { "{0} is already used for the other action.", "{0} zaten diğer işlem için kullanılıyor." },
            ["keyReserved"] = new[] { "{0} opens ReShade's own menu. Choose another key.", "{0}, ReShade'in kendi menüsünü açar. Başka bir tuş seç." },
            ["keySaved"] = new[] { "Saved: {0}", "Kaydedildi: {0}" },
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
            ["confirm"] = new[] { "Folder: {0}\n{1}\nUse it in single player only: in online games it can get you banned.", "Klasör: {0}\n{1}\nYalnızca tek oyunculu kullan: çevrim içi oyunlarda ban sebebi olabilir." },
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
            ["home"] = new[] { "Home", "Ana sayfa" },
            ["games"] = new[] { "Games", "Oyunlar" },
            ["history"] = new[] { "History", "Geçmiş" },
            ["settings"] = new[] { "Settings", "Ayarlar" },
            ["about"] = new[] { "About", "Hakkında" },
            ["theme"] = new[] { "Light or dark", "Açık veya koyu tema" },
            ["pickExe"] = new[] { "Choose its program", "Programını seç" },
            ["addTitle"] = new[] { "Add a game", "Oyun ekle" },
            ["drop"] = new[] { "Drop its folder anywhere on this window, or choose it:", "Klasörünü pencereye sürükle ya da seç:" },
            ["dropNote"] = new[] { "or choose it yourself", "ya da kendin seç" },
            ["browse"] = new[] { "Choose a folder", "Klasör seç" },
            ["yourGames"] = new[] { "Your games", "Oyunların" },
            ["viewAll"] = new[] { "View all", "Tümünü gör" },
            ["log"] = new[] { "Activity", "Etkinlik" },
            ["copy"] = new[] { "Copy", "Kopyala" },
            ["clear"] = new[] { "Clear", "Temizle" },
            ["rescan"] = new[] { "Rescan", "Yeniden tara" },
            ["addFolder"] = new[] { "Add a folder…", "Klasör ekle…" },
            ["searchHint"] = new[] { "Name of the game", "Oyunun adı" },
            ["status"] = new[] { "Status", "Durum" },
            ["all"] = new[] { "All", "Hepsi" },
            ["other"] = new[] { "Other", "Diğer" },
            ["allGames"] = new[] { "All games", "Tüm oyunlar" },
            ["manual"] = new[] { "Added by you", "Senin eklediklerin" },
            ["shown"] = new[] { "{0} of {1} shown", "{0} / {1} gösteriliyor" },
            ["noGames"] = new[] { "No game matches.", "Eşleşen oyun yok." },
            ["back"] = new[] { "← Back", "← Geri" },
            ["openFolder"] = new[] { "Open folder", "Klasörü aç" },
            ["forget"] = new[] { "Remove from the list", "Listeden çıkar" },
            ["noHistory"] = new[] { "Nothing installed yet.", "Henüz kurulum yapılmadı." },
            ["group"] = new[] { "Group games by store", "Oyunları mağazaya göre grupla" },
            ["groupNote"] = new[] { "Off: one alphabetical list.", "Kapalıyken tek bir alfabetik liste olur." },
            ["hide"] = new[] { "Hide games that cannot be used", "Kurulamayan oyunları gizle" },
            ["hideNote"] = new[] { "Unsupported games and those with a ban risk.", "Desteklenmeyenler ve ban riski olanlar." },
            ["covers"] = new[] { "Download covers", "Kapakları indir" },
            ["coversNote"] = new[] { "Epic games only, from Epic. Steam covers are already on your disk.", "Yalnızca Epic oyunları için, Epic'ten. Steam kapakları zaten diskinde." },
            ["data"] = new[] { "Launcher files", "Launcher dosyaları" },
            ["open"] = new[] { "Open", "Aç" },
            ["aboutText"] = new[] { "Adds frame generation to older games, and takes it out again whenever you want.", "Eski oyunlara frame generation ekler, istediğinde geri kaldırır." },
            ["credits"] = new[] { "Uses dgVoodoo2 by Dege and ReShade by crosire.\nBoth are downloaded from their makers.", "Dege'nin dgVoodoo2'sini ve crosire'ın ReShade'ini kullanır.\nİkisi de yapımcılarından indirilir." },
            ["cancel"] = new[] { "Cancel", "Vazgeç" },
            ["scanning"] = new[] { "Scanning…", "Taranıyor…" },
            ["idle"] = new[] { "Ready", "Hazır" },
            ["canInstall"] = new[] { "Compatible", "Uyumlu" },
            ["blockedShort"] = new[] { "Ban risk", "Ban riski" },
            ["wasInstalled"] = new[] { "Installed", "Kuruldu" },
            ["wasRemoved"] = new[] { "Uninstalled", "Kaldırıldı" },
            ["found"] = new[] { "Games found: {0}, sources: {1}", "{1} kaynakta {0} oyun bulundu" },
            ["added"] = new[] { "Added: {0}", "Eklendi: {0}" },
            ["wholeDrive"] = new[] { "That is a whole drive. Choose the game's own folder.", "Bu bütün bir sürücü. Oyunun kendi klasörünü seç." },
            ["confirmTitle"] = new[] { "Install frame generation into {0}?", "{0} oyununa frame gen kurulsun mu?" },
            ["backShort"] = new[] { "Back", "Geri" },
            ["setup"] = new[] { "Frame generation", "Frame gen kurulumu" },
            ["info"] = new[] { "About the game", "Oyun bilgileri" },
            ["store"] = new[] { "Store", "Mağaza" },
            ["arch"] = new[] { "Program", "Program" },
            ["found"] = new[] { "Graphics files", "Grafik dosyaları" },
            ["folder"] = new[] { "Folder", "Klasör" },
            ["output"] = new[] { "On the screen", "Ekrana giden" },
            ["multiplier"] = new[] { "Frame generation", "Kare üretimi" },
            ["keysTitle"] = new[] { "Keys in the game", "Oyun içi tuşlar" },
            ["keyF9"] = new[] { "Frame generation on/off", "Frame gen aç/kapat" },
            ["keyF10"] = new[] { "Test marker (flashes!)", "Test işareti (yanıp söner!)" },
            ["keysNote"] = new[] { "Turn off vsync and the frame limit in the game's options. Use it in single player only.", "Oyun ayarlarından vsync'i ve FPS sınırını kapat. Yalnızca tek oyunculu oyunlarda kullan." },
            ["error"] = new[] { "Something went wrong: {0}", "Bir sorun oluştu: {0}" },
        };

        /// <summary>For the XAML: every text as t.key.</summary>
        public static void ToResources()
        {
            foreach (var t in Texts) System.Windows.Application.Current.Resources["t." + t.Key] = t.Value[Turkish ? 1 : 0];
        }

        public static string Get(string key, params object[] args)
        {
            var text = Texts[key][Turkish ? 1 : 0];
            return args.Length == 0 ? text : string.Format(text, args);
        }
    }
}
