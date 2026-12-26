using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Runtime.InteropServices.ComTypes;
using System.Text.RegularExpressions;

namespace Pi4 {
// Windows Shell link, not a script. Use a fixed switch and an allowlisted
// profile ID. The user's ROM label never becomes a command-line argument.
internal static class Shortcut {
    [ComImport,Guid("00021401-0000-0000-C000-000000000046")]
    class ShellLink {}
    [ComImport,Guid("000214F9-0000-0000-C000-000000000046"),InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IShellLinkW {
        void GetPath(IntPtr buffer,int count,IntPtr findData,uint flags);
        void GetIDList(out IntPtr id);
        void SetIDList(IntPtr id);
        void GetDescription(IntPtr buffer,int count);
        void SetDescription([MarshalAs(UnmanagedType.LPWStr)] string text);
        void GetWorkingDirectory(IntPtr buffer,int count);
        void SetWorkingDirectory([MarshalAs(UnmanagedType.LPWStr)] string path);
        void GetArguments(IntPtr buffer,int count);
        void SetArguments([MarshalAs(UnmanagedType.LPWStr)] string args);
        void GetHotkey(out ushort key);
        void SetHotkey(ushort key);
        void GetShowCmd(out int mode);
        void SetShowCmd(int mode);
        void GetIconLocation(IntPtr buffer,int count,out int icon);
        void SetIconLocation([MarshalAs(UnmanagedType.LPWStr)] string path,int icon);
        void SetRelativePath([MarshalAs(UnmanagedType.LPWStr)] string path,uint reserved);
        void Resolve(IntPtr window,uint flags);
        void SetPath([MarshalAs(UnmanagedType.LPWStr)] string path);
    }
    public static bool Valid(string id) {
        return Regex.IsMatch(id??"",@"\A(?:530|531|hostfs|[a-f0-9]{16})\z");
    }
    public static void Create(string destination,Profile profile) {
        if (!Valid(profile.Key)) throw new ArgumentException("Unknown ROM identifier.");
        string path=Path.GetFullPath(destination);
        if (!path.EndsWith(".lnk",StringComparison.OrdinalIgnoreCase) || File.Exists(path))
            throw new IOException("Choose a new .lnk file for this shortcut.");
        string exe=Util.Here("Pi4.exe");
        if (!File.Exists(exe)) throw new FileNotFoundException("Cannot locate Pi4.exe.");
        string temporary=Path.Combine(Path.GetDirectoryName(path),Guid.NewGuid().ToString("N")+".lnk");
        IShellLinkW link=(IShellLinkW)new ShellLink();
        try {
            link.SetPath(exe);
            link.SetWorkingDirectory(Path.GetDirectoryName(exe));
            link.SetArguments("/start "+profile.Key);
            link.SetIconLocation(exe,0);
            link.SetDescription("Start Pi 4 with "+profile.Title);
            ((IPersistFile)link).Save(temporary,true);
            File.Move(temporary,path);
        } finally {
            Marshal.FinalReleaseComObject(link);
            if (File.Exists(temporary)) File.Delete(temporary);
        }
    }
}
}
