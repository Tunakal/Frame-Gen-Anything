// How many images per second the screen shows.
using System.Runtime.InteropServices;

namespace FrameGenAnything
{
    static class Display
    {
        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        struct DevMode
        {
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string Name;
            public short SpecVersion, DriverVersion, Size, DriverExtra;
            public int Fields, X, Y, Orientation, FixedOutput;
            public short Color, Duplex, YResolution, TTOption, Collate;
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string FormName;
            public short LogPixels;
            public int BitsPerPel, PelsWidth, PelsHeight, DisplayFlags, DisplayFrequency;
        }

        [DllImport("user32.dll", CharSet = CharSet.Unicode)]
        static extern bool EnumDisplaySettings(string device, int mode, ref DevMode dm);

        /// <summary>Of the main screen; 0 if Windows does not say.</summary>
        public static int RefreshRate()
        {
            var dm = new DevMode { Size = (short)Marshal.SizeOf(typeof(DevMode)) };
            return EnumDisplaySettings(null, -1 /* current */, ref dm) && dm.DisplayFrequency > 1 ? dm.DisplayFrequency : 0;
        }
    }
}
