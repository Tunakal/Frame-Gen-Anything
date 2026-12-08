using System;
using System.IO;
using System.Linq;
using System.Windows;

namespace FrameGenAnything
{
    static class EntryPoint
    {
        // Without arguments: the window. For tests, writing to a file because a window program has no console:
        //   --scan out.txt | --install game.exe Api out.txt | --uninstall game.exe out.txt
        [STAThread]
        static int Main(string[] args)
        {
            if (args.Length == 0)
            {
                new Application().Run(new MainWindow());
                return 0;
            }
            using (var o = new StreamWriter(args.Last()))
                try
                {
                    if (args[0] == "--scan")
                        foreach (var g in Games.FindAll())
                        {
                            var risk = Games.BanRisk(g);
                            var t = risk != null ? null : Games.Candidates(g).FirstOrDefault();
                            o.WriteLine(g.Store + " | " + g.Name + " | " + (risk != null ? "BLOCKED " + risk : t == null ? "no exe" : t + " | " + t.Api + " | " + t.Found));
                        }
                    else if (args[0] == "--install")
                    {
                        var t = Target.Read(args[1]);
                        var risk = Games.BanRisk(new Game { Name = Path.GetFileNameWithoutExtension(t.Exe), Root = Path.GetDirectoryName(t.Exe) });
                        if (risk != null) throw new UserException(T.Get("blockedWhy", risk));
                        Installer.Install(t, args.Length > 3 ? (Api)Enum.Parse(typeof(Api), args[2]) : t.Api);
                        o.WriteLine("installed");
                    }
                    else if (args[0] == "--uninstall") o.WriteLine("removed; kept: " + string.Join(", ", Installer.Uninstall(args[1])));
                    return 0;
                }
                catch (UserException e) { o.WriteLine(e.Message); return 1; }
        }
    }
}
