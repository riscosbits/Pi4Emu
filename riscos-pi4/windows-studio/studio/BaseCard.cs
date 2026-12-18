using System;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using Microsoft.Win32.SafeHandles;

namespace Pi4 {
// Avoid hashing a 2 GiB base at every boot. The cache protects against
// accidental replacement, not tampering by the local Windows user.
// For removable or remote volumes always check the contents.
internal static class BaseCard {
    [StructLayout(LayoutKind.Sequential)]
    struct BasicInfo {
        public long created,accessed,written,changed;
        public uint attributes;
    }
    [StructLayout(LayoutKind.Sequential)]
    struct HandleInfo {
        public uint attr,createdLow,createdHigh,accessedLow,accessedHigh,writtenLow,writtenHigh;
        public uint serial,sizeHigh,sizeLow,links,indexHigh,indexLow;
    }
    [DllImport("kernel32.dll",SetLastError=true)]
    static extern bool GetFileInformationByHandleEx(SafeFileHandle f,int infoClass,out BasicInfo info,int size);
    [DllImport("kernel32.dll",SetLastError=true)]
    static extern bool GetFileInformationByHandle(SafeFileHandle f,out HandleInfo info);
    static string Stamp(FileStream file) {
        BasicInfo time;
        HandleInfo id;
        try {
            DriveInfo drive=new DriveInfo(Path.GetPathRoot(file.Name));
            if (!drive.IsReady || drive.DriveType!=DriveType.Fixed || drive.DriveFormat!="NTFS") return null;
        } catch (Exception) {return null;}
        if (!GetFileInformationByHandleEx(file.SafeFileHandle,0,out time,Marshal.SizeOf(typeof(BasicInfo))) ||
            !GetFileInformationByHandle(file.SafeFileHandle,out id) || time.changed<=0 ||
            (id.indexHigh==0 && id.indexLow==0)) return null;
        string key=String.Format(CultureInfo.InvariantCulture,"{0}|{1}|{2}|{3}|{4}|{5}|{6}|{7}|{8}",
            Profile.OriginalCardHash,file.Name,id.serial,id.indexHigh,id.indexLow,file.Length,
            time.created,time.written,time.changed);
        return Util.Hash(Util.Utf8.GetBytes(key));
    }
    public static void Verify(string path) {
        if (!File.Exists(path)) throw new FileNotFoundException("Choose the matching 2 GB card.img under Advanced.");
        using(FileStream file=new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.Read,1048576,FileOptions.SequentialScan)) {
            if (file.Length!=2147483648L) throw new InvalidDataException("Choose the matching 2 GB card.img under Advanced.");
            string cache=Util.Here("State","Pi4-base.check");
            string stamp=Stamp(file);
            if (stamp!=null && File.Exists(cache)) {
                try {
                    if (System.Text.Encoding.ASCII.GetString(Util.ReadSmall(cache,64))==stamp) return;
                } catch(IOException) {} catch(UnauthorizedAccessException) {} catch(InvalidDataException) {}
            }
            using(SHA256 hash=new SHA256CryptoServiceProvider())
                if (BitConverter.ToString(hash.ComputeHash(file)).Replace("-","").ToLowerInvariant()!=Profile.OriginalCardHash)
                    throw new InvalidDataException("This file differs from the original card.img. Using a different base would damage the saved SD.");
            if(stamp!=null && stamp==Stamp(file)) {
                try { Util.Atomic(cache,Util.Utf8.GetBytes(stamp),true); }
                catch(IOException) {} catch(UnauthorizedAccessException) {}
            }
        }
    }
}
}
