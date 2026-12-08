// Looks into a program file: 32 or 64 bit, and which graphics API it uses.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;

namespace FrameGenAnything
{
    public enum Api { None, DirectDraw, D3D8, D3D9, D3D11 }

    public class Target
    {
        public string Exe;
        public bool Is64;
        public Api Api;            // our guess; None = nothing we support
        public string Found = "";  // graphics DLLs seen, for the user

        static readonly string[] Graphics = { "ddraw.dll", "d3d8.dll", "d3d9.dll", "d3d10.dll", "d3d10_1.dll", "d3d11.dll", "d3d12.dll", "opengl32.dll", "vulkan-1.dll" };

        public static string ApiName(Api a) => a == Api.DirectDraw ? "DirectX 1-7" : a == Api.D3D8 ? "DirectX 8" : a == Api.D3D9 ? "DirectX 9" : a == Api.D3D11 ? "DirectX 11" : "?";

        /// <summary>What can be installed for this program, whatever we guessed.</summary>
        public IEnumerable<Api> Possible => Is64 ? new[] { Api.D3D9, Api.D3D11 } : new[] { Api.DirectDraw, Api.D3D8, Api.D3D9, Api.D3D11 };

        public override string ToString() => Path.GetFileName(Exe) + (Is64 ? "  (64-bit)" : "  (32-bit)");

        public static Target Read(string exe)
        {
            var t = new Target { Exe = exe };
            try
            {
                var found = new HashSet<string>(Imports(exe, out t.Is64).Where(Graphics.Contains));
                var dir = Path.GetDirectoryName(exe);
                if (found.Count == 0) // engines often live in DLLs next to the program
                    foreach (var dll in Games.Files(dir, 0, IsEngine).Concat(Directory.Exists(Path.Combine(dir, "bin")) ? Games.Files(Path.Combine(dir, "bin"), 0, IsEngine) : new string[0]).Take(150))
                        try { found.UnionWith(Imports(dll, out _).Where(x => Graphics.Contains(x) && (!t.Is64 || x != "d3d9.dll"))); } catch (Exception e) when (e is IOException || e is UnauthorizedAccessException || e is InvalidDataException) { }
                var unity = Path.Combine(dir, "UnityPlayer.dll");
                if (File.Exists(unity)) found.UnionWith(Mentions(unity));
                if (found.Count == 0) // loaded by name at run time. A weak hint: 64-bit programs often just mention DirectX 9
                    found.UnionWith(Mentions(exe).Where(x => !t.Is64 || x != "d3d9.dll"));
                if (t.Is64 && found.SetEquals(new[] { "d3d9.dll" })) // Red Dead Redemption 2 imports DirectX 9 but draws with 12 or Vulkan
                {
                    var newer = Mentions(exe).Where(x => x == "d3d12.dll" || x == "vulkan-1.dll").ToList();
                    if (newer.Count > 0) found = new HashSet<string>(newer);
                }
                t.Found = string.Join(", ", found.OrderBy(x => x).Select(x => x.Replace(".dll", "")));
                t.Api = found.Contains("d3d11.dll") ? Api.D3D11 : found.Contains("d3d9.dll") ? Api.D3D9
                    : found.Contains("d3d12.dll") || found.Contains("vulkan-1.dll") || found.Contains("opengl32.dll") || t.Is64 ? Api.None
                    : found.Contains("d3d8.dll") ? Api.D3D8 : found.Contains("ddraw.dll") ? Api.DirectDraw : Api.None;
            }
            catch (Exception e) when (e is IOException || e is UnauthorizedAccessException || e is InvalidDataException) { }
            return t;
        }

        static bool IsEngine(string f)
        {
            var n = Path.GetFileName(f).ToLowerInvariant();
            return n.EndsWith(".dll") && !Graphics.Contains(n) && !new[] { "dxgi", "d3d", "nvngx", "sl.", "libcef", "eossdk", "steam", "gfsdk", "amd_", "ffx", "cef" }.Any(n.StartsWith);
        }

        static IEnumerable<string> Mentions(string file)
        {
            if (new FileInfo(file).Length > 300 << 20) return new string[0];
            var text = Encoding.GetEncoding(28591).GetString(File.ReadAllBytes(file));
            return Graphics.Where(g => text.IndexOf(g, StringComparison.OrdinalIgnoreCase) >= 0 || text.IndexOf(string.Join("\0", g.ToCharArray()), StringComparison.OrdinalIgnoreCase) >= 0);
        }

        // Names in the import and delay-import tables, lower case.
        static List<string> Imports(string file, out bool is64)
        {
            using (var s = new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.ReadWrite))
            using (var r = new BinaryReader(s))
            {
                byte[] At(long pos, int n)
                {
                    if (pos < 0 || pos + n > s.Length) throw new InvalidDataException();
                    s.Position = pos;
                    return r.ReadBytes(n);
                }
                uint U32(long pos) => BitConverter.ToUInt32(At(pos, 4), 0);
                ushort U16(long pos) => BitConverter.ToUInt16(At(pos, 2), 0);
                if (U16(0) != 0x5A4D) throw new InvalidDataException();
                long pe = U32(0x3C);
                if (U32(pe) != 0x4550) throw new InvalidDataException();
                int sections = U16(pe + 6), optional = U16(pe + 20);
                is64 = U16(pe + 24) == 0x20B;
                long dirs = pe + 24 + (is64 ? 112 : 96), table = pe + 24 + optional;
                long imageBase = is64 ? 0 : U32(pe + 24 + 28);
                long Offset(long rva)
                {
                    for (int i = 0; i < Math.Min(sections, 96); i++)
                    {
                        long h = table + 40 * i, va = U32(h + 12), size = Math.Max(U32(h + 8), U32(h + 16));
                        if (rva >= va && rva < va + size) return rva - va + U32(h + 20);
                    }
                    throw new InvalidDataException();
                }
                string Name(long rva)
                {
                    long o = Offset(rva);
                    var b = At(o, (int)Math.Min(64, s.Length - o));
                    int n = Array.IndexOf(b, (byte)0);
                    return Encoding.ASCII.GetString(b, 0, n < 0 ? b.Length : n).ToLowerInvariant();
                }
                var names = new List<string>();
                uint count = U32(dirs - 4), imp = count > 1 ? U32(dirs + 8) : 0, delay = count > 13 ? U32(dirs + 13 * 8) : 0;
                if (imp != 0)
                    for (long d = Offset(imp), i = 0; i < 500 && U32(d + 12) != 0; d += 20, i++) names.Add(Name(U32(d + 12)));
                if (delay != 0)
                    for (long d = Offset(delay), i = 0; i < 200 && U32(d + 4) != 0; d += 32, i++)
                        names.Add(Name((U32(d) & 1) != 0 ? U32(d + 4) : U32(d + 4) - imageBase)); // very old linkers store addresses
                return names;
            }
        }
    }
}
