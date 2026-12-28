using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using J = System.Collections.Generic.Dictionary<string,object>;

namespace Pi4 {
internal sealed class Settings {
    public string Profile = "531";
    public int Memory = 4;
    public string Mode = "";
    public int Refresh = 60;
    public string Colours = "Auto";
    public string DnsMode = "Auto", DnsAddress = "";
    // Previous profiles stored a positive opt-in flag, often false by
    // default. The new setting is explicitly opt-out, including on upgrade.
    public bool NoUsbAutoConnect = false;
    public bool Sound = true, Network = true, Bridge = false;
    public bool FullCopy = false, RelativePC = false, FileRam = false;
    public string BaseImage = "";
    public static string PathName { get { return Util.Here("State","Pi4.json"); } }
    static string LastBoot { get { return Util.Here("State","Pi4-Boot.txt"); } }
    public static bool LastWasHost() {
        return File.Exists(LastBoot) && Util.Utf8.GetString(Util.ReadSmall(LastBoot,64)).Trim()=="HostFS";
    }
    static string SettingsPath(bool host) {
        return host ? Util.Here("State","Pi4-HostFS.json") : PathName;
    }
    static string ProfilePath(string id,bool host) {
        if (!Regex.IsMatch(id??"", @"\A(?:530|531|[a-f0-9]{16})\z"))
            throw new InvalidDataException("Invalid ROM profile number.");
        return Util.Here("State",host?"HostFS-Profiles":"Profiles",id+".json");
    }
    public static readonly string[] Sizes = {"", "640x480", "800x600", "1024x768", "1152x720", "1280x720",
        "1280x800", "1280x1024", "1440x900", "1600x1200", "1920x1080", "1920x1200"};
    public void Validate() {
        if (DnsMode!="Auto" && DnsMode!="Manual" && DnsMode!="SD")
            throw new InvalidDataException("Choose a DNS mode.");
        if (Network && DnsMode=="Manual" && !HostDns.Valid(DnsAddress))
            throw new InvalidDataException("Enter a DNS server as four decimal IPv4 numbers, or choose Automatic.");
        if ((Memory != 2 && Memory != 4 && Memory != 8) ||
            (Refresh != 30 && Refresh != 60) || Array.IndexOf(Sizes, Mode) < 0 ||
            (Colours != "Auto" && Colours != "Normal" && Colours != "Swap") ||
            String.IsNullOrWhiteSpace(Profile))
            throw new InvalidDataException("Check memory, refresh rate, monitor, ROM and colour order.");
    }
    public void Save(bool host=false) {
        Validate();
        if (host && Profile!="531") throw new InvalidOperationException("HostFS boot requires the built-in 5.31 ROM.");
        // A shared base-image override belongs to this installation.
        // All other choices, including bridge access, belong to the ROM.
        Settings perRom=(Settings)MemberwiseClone();
        perRom.BaseImage="";
        string path=ProfilePath(Profile,host);
        Directory.CreateDirectory(Path.GetDirectoryName(path));
        Util.Atomic(path, Util.Utf8.GetBytes(Util.Encode(perRom)+Environment.NewLine), true);
        Util.Atomic(SettingsPath(host), Util.Utf8.GetBytes(Util.Encode(this) + Environment.NewLine), true);
        if (host || File.Exists(LastBoot))
            Util.Atomic(LastBoot,Util.Utf8.GetBytes(host?"HostFS":"SDFS"),true);
    }
    public static Settings Load(string id=null,bool host=false) {
        string path=id==null?SettingsPath(host):ProfilePath(id,host);
        if (!File.Exists(path)) return new Settings{Profile=id??"531"};
        Settings s = Util.Json().Deserialize<Settings>(Util.Utf8.GetString(Util.ReadSmall(path, 16384)));
        if (s == null) throw new InvalidDataException("Empty settings file.");
        s.Validate();
        if (id!=null && s.Profile!=id) throw new InvalidDataException("The settings file belongs to a different ROM.");
        return s;
    }
}
// Only the factory DNS destination is aliased. The guest keeps its own
// resolver configuration and the launcher never edits a user's SD layer.
internal static class HostDns {
    [DllImport("iphlpapi.dll")]
    static extern uint GetBestInterface(uint destination, out uint index);

    internal static bool Valid(string text) {
        IPAddress ip;
        if (!IPAddress.TryParse(text??"", out ip) ||
            ip.AddressFamily!=AddressFamily.InterNetwork || ip.ToString()!=text)
            return false;
        byte first=ip.GetAddressBytes()[0];
        return first>0 && first<224;
    }

    internal static string Automatic() {
        // Route lookup only, no packet is sent. Do not pick an unrelated
        // VPN or virtual adapter merely because it comes first in the list.
        try {
            uint index;
            if (GetBestInterface(0x01010101, out index)!=0) return null;
            foreach (NetworkInterface nic in NetworkInterface.GetAllNetworkInterfaces()) {
                if (nic.OperationalStatus!=OperationalStatus.Up ||
                    !nic.Supports(NetworkInterfaceComponent.IPv4)) continue;
                IPInterfaceProperties props;
                try {
                    props=nic.GetIPProperties();
                    var v4=props.GetIPv4Properties();
                    if (v4==null || v4.Index!=index) continue;
                } catch (NetworkInformationException) { continue; }
                foreach (IPAddress ip in props.DnsAddresses)
                    if (Valid(ip.ToString())) return ip.ToString();
                break;
            }
        } catch (NetworkInformationException) { }
        return null;
    }

    internal static string Resolve(Settings s) {
        if (!s.Network || s.DnsMode=="SD") return null;
        return s.DnsMode=="Manual" ? s.DnsAddress : Automatic();
    }
}

internal sealed class Profile {
    public const string OriginalCardHash = "ea3ab005e2f13b99036b21b1ab4d45d05c68fb2febbdb64b651cb018129783e0";
    public static readonly bool Portable=File.Exists(Util.Here("Pi4-portable.txt"));
    public static string DefaultCard { get {
        string original=Path.Combine(Original,"card.img");
        string local=Util.Here("card.img");
        return Portable && (File.Exists(local) || !File.Exists(original))?local:original;
    } }
    public static string BasePath(Settings settings) {
        return String.IsNullOrEmpty(settings.BaseImage)?DefaultCard:settings.BaseImage;
    }
    public const string Hash531 = "f0d5a86aa9dddeda95437b4b02c08615c9e13532c4f0a04ae47fba5cde2c3229";
    public const string Hash530 = "3cf0268222237851df854450ae142c107e8f8e1ae0c730f0127efa3015d7ee50";
    public const string Cmos530 = "ef398555ae374ee65212cb2493f3205f9e02465771a83c6dceac3dba7fb632e1";
    public const string Cmos531 = "dd7c9859726cec5a61f3cf6c99ea0241a18bf95ed0cff847600b9164ea8abb8c";
    public string Id, Title, Image, Cmos, Card, Share, Digest, CmosHash;
    public bool Specialist;
    public bool HostBoot { get; private set; }
    public string Key { get { return HostBoot?"hostfs":Id; } }
    public string BackupDir { get { return Util.Here("State",HostBoot?"HostFS-Backups":"Backups"); } }
    // The HostFS card mounts the share and runs its !Boot. The standard
    // card retains its independent SDFS boot, including on the same ROM.
    public static Profile HostProfile() {
        Profile p=Builtin(false);
        p.HostBoot=true;
        p.Title="RISC OS 5.31   /   HostFS boot";
        p.Card=Util.Here("State","Pi4-HostFS.qcow2");
        return p;
    }
    public override string ToString() { return Title; }
    public static string Original { get { return Path.Combine(Environment.GetFolderPath(
        Environment.SpecialFolder.UserProfile), "Desktop", "Pi 4 Emu"); } }
    public static string Library { get { return Util.Here("Pi4-ROMs"); } }
    public static Profile Builtin(bool stable) {
        string folder = stable ? Original : Util.Here("Pi4-531");
        return new Profile {
            Id = stable ? "530" : "531",
            Title = stable ? "RISC OS 5.30   /   Original" : "RISC OS 5.31   /   Development",
            Image = Path.Combine(folder, "RISCOS.IMG"), Cmos = Path.Combine(folder, "cmos.bin"),
            Card = Util.Here("State", stable ? "Pi4-SD.qcow2" : "Pi4-531.qcow2"),
            Share = Util.Here(stable ? "HostFS" : "HostFS-531"),
            Digest = stable ? Hash530 : Hash531, CmosHash = stable ? Cmos530 : Cmos531
        };
    }
    public static Profile FromFolder(string dir) {
        string id = Path.GetFileName(dir);
        if (!Regex.IsMatch(id, "^[0-9a-f]{16}$")) throw new InvalidDataException("Invalid ROM folder.");
        J m = Util.Parse(Util.Utf8.GetString(Util.ReadSmall(Path.Combine(dir,"profile.json"),8192)));
        string sha = Util.Str(m,"sha256"), cmos = Util.Str(m,"cmos"), label = Util.Str(m,"title");
        if (!Regex.IsMatch(sha, "^[0-9a-f]{64}$") || !Regex.IsMatch(cmos, "^[0-9a-f]{64}$") ||
            !sha.StartsWith(id, StringComparison.Ordinal) || label.Length > 80)
            throw new InvalidDataException("Check the ROM profile metadata.");
        bool special = Util.Flag(m,"specialist",false) && sha!=Hash530 && sha!=Hash531;
        return new Profile { Id = id, Title = label + (special ? "   /   Specialist" : "") + "   /   " + id.Substring(0,6),
            Image = Path.Combine(dir,"RISCOS.IMG"), Cmos = Path.Combine(dir,"cmos.bin"),
            Card = Path.Combine(dir,"SD.qcow2"), Share = Path.Combine(dir,"HostFS"),
            Specialist = special, Digest = sha, CmosHash = cmos };
    }
    public static List<Profile> All(Action<string> warning=null) {
        List<Profile> list = new List<Profile> { Builtin(false) };
        if (!Portable) list.Add(Builtin(true));
        if (Directory.Exists(Library)) {
            string[] dirs;
            try { dirs=Directory.GetDirectories(Library); }
            catch (Exception e) {
                if (warning==null) throw;
                warning("Cannot open the imported ROM library. "+e.Message);
                return list;
            }
            Array.Sort(dirs, StringComparer.Ordinal);
            foreach (string dir in dirs) {
                if (!Regex.IsMatch(Path.GetFileName(dir), "^[0-9a-f]{16}$")) continue;
                try { list.Add(FromFolder(dir)); }
                catch(Exception e) {
                    if (warning==null) throw;
                    warning(Path.GetFileName(dir)+"    "+e.Message);
                }
            }
        }
        return list;
    }
    public static void CopyCard(string source, string target) {
        // Require a stopped machine and reject partial or chained copies.
        using (FileStream f = new FileStream(source, FileMode.Open, FileAccess.Read, FileShare.None)) {
            CheckCard(f);
            f.Position = 0;
            using (FileStream dest = new FileStream(target, FileMode.CreateNew, FileAccess.Write, FileShare.None)) {
                f.CopyTo(dest);
                dest.Flush(true);
            }
        }
    }
    static string CheckCard(Stream f) {
        BinaryReader reader = new BinaryReader(f);
        if (reader.ReadUInt32()!=0xfb494651) throw new InvalidDataException("Expected a persistent QCOW2 SD image.");
        f.Position=8;
        long offset=System.Net.IPAddress.NetworkToHostOrder(reader.ReadInt64());
        int count=System.Net.IPAddress.NetworkToHostOrder(reader.ReadInt32());
        if (offset < 72 || offset > 1048576 || count <= 0 || count > 4096 || offset+count>f.Length)
            throw new InvalidDataException("Cannot find the base SD image in this overlay.");
        f.Position=offset;
        string backing=Util.Utf8.GetString(reader.ReadBytes(count));
        f.Position=24;
        long size=System.Net.IPAddress.NetworkToHostOrder(reader.ReadInt64());
        if (Portable && size==2147483648L && backing=="card.img") return "card.img";
        if (size!=2147483648L || !Path.IsPathRooted(backing) ||
            !String.Equals(Path.GetFileName(backing),"card.img",StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("This file does not match a supported Pi 4 SD overlay.");
        return Path.GetFullPath(backing);
    }
    internal static string FileHash(string path) {
        using (FileStream f=new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.Read,1048576,FileOptions.SequentialScan))
        using (SHA256 hash=new SHA256CryptoServiceProvider())
            return BitConverter.ToString(hash.ComputeHash(f)).Replace("-","").ToLowerInvariant();
    }
    public static void CheckBase(string path) {
        BaseCard.Verify(path);
    }
    public int Validate(Settings s) {
        s.Validate();
        if (s.Memory == 8 && (!Specialist || Digest==Hash530 || Digest==Hash531))
            throw new InvalidOperationException("Select a specialist 8 GB ROM, or choose 2 or 4 GB.");
        string backing;
        using (FileStream f = new FileStream(Card, FileMode.Open, FileAccess.Read, FileShare.None)) backing=CheckCard(f);
        if (!Portable && String.IsNullOrEmpty(s.BaseImage)) {
            if (!String.Equals(backing,DefaultCard,StringComparison.OrdinalIgnoreCase) || !File.Exists(DefaultCard))
                throw new FileNotFoundException("Choose the matching card.img in Advanced. The old location was "+backing);
        } else CheckBase(BasePath(s));
        byte[] rom = Util.ReadSmall(Image, Rom.Limit);
        if (Digest != Util.Hash(rom) || CmosHash != Util.Hash(Util.ReadSmall(Cmos, 2052)))
            throw new InvalidDataException("The ROM or CMOS changed. Import the new image as a separate profile.");
        int offset = Rom.Size(rom) + 0x20000;
        EnsureShare();
        return offset;
    }
    public void EnsureShare() {
        // ZIP tools can omit empty directories. Never replace a populated
        // share, or silently recreate a missing imported profile.
        if (Id == "531") Directory.CreateDirectory(Share);
        else if (!Directory.Exists(Share))
            throw new DirectoryNotFoundException("Missing HostFS folder. " + Share);
    }
    public string Backup() {
        string dir = BackupDir;
        Directory.CreateDirectory(dir);
        string final = Path.Combine(dir,Id + "-" + DateTime.Now.ToString("yyyyMMdd-HHmmss-fff") + ".qcow2");
        string tmp = final + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try {
            CopyCard(Card,tmp);
            string digest=FileHash(tmp);
            File.Move(tmp,final);
            Util.Atomic(final+".sha256",Util.Utf8.GetBytes(digest),false);
            return final;
        }
        finally { if (File.Exists(tmp)) File.Delete(tmp); }
    }
    public string Restore(string source) {
        string dir=BackupDir;
        if (!String.Equals(Path.GetDirectoryName(Path.GetFullPath(source)),dir,StringComparison.OrdinalIgnoreCase)
            || !Regex.IsMatch(Path.GetFileName(source),"^"+Regex.Escape(Id)+@"-\d{8}-\d{6}-\d{3}\.qcow2$"))
            throw new InvalidDataException("Select a backup made for this ROM profile.");
        string expected=Util.Utf8.GetString(Util.ReadSmall(source+".sha256",80));
        string tmp=Card+"."+Guid.NewGuid().ToString("N")+".tmp";
        try {
            CopyCard(source,tmp);
            if (FileHash(tmp)!=expected) throw new InvalidDataException("The backup checksum failed. Your current card is unchanged.");
            string safety=Backup();
            using (FileStream active=new FileStream(Card,FileMode.Open,FileAccess.Read,FileShare.Read|FileShare.Delete)) {
                CheckCard(active);
                File.Replace(tmp,Card,null);
            }
            return safety;
        } finally { if (File.Exists(tmp)) File.Delete(tmp); }
    }
}
internal static class Machine {
    public static string Exe { get { return Util.Here("Pi4-Studio", "qemu-system-aarch64.exe"); } }
    [StructLayout(LayoutKind.Sequential)]
    struct MemoryInfo {
        public uint length, load;
        public ulong total, free, limit, available, virtualTotal, virtualAvailable, extended;
    }
    [DllImport("kernel32.dll",SetLastError=true)]
    static extern bool GlobalMemoryStatusEx(ref MemoryInfo info);
    public static double Available() {
        MemoryInfo info = new MemoryInfo();
        info.length = (uint)Marshal.SizeOf(info);
        return GlobalMemoryStatusEx(ref info) ? info.available / 1073741824.0 : Double.NaN;
    }
    public static void CheckMemory(int gb) {
        double available = Available();
        if (available < gb + 0.5)
            throw new InvalidOperationException(String.Format(
                "Windows can commit {0:F1} GB. Allow at least {1:F1} GB including emulator overhead. Close other programs, choose less RAM or try temporary RAM under Advanced.",
                available, gb + 0.5));
    }
    public static List<string> BaseArgs(int gb, bool relative) {
        string board = "raspi4b-4k" + (gb == 2 ? "" : "-" + gb + "g");
        return new List<string> {"-M",board,"-cpu","cortex-a72,aarch64=off" +
            (relative ? "" : ",x-tcg-fixed-pc=on"),"-accel","tcg,thread=single",
            "-net","none","-serial","null","-global","bcm2835-vchiq.audiodev=snd0"};
    }
    public static List<string> Arguments(Profile p, Settings s, bool headless) {
        int cmos = p.Validate(s);
        if (!s.FileRam) CheckMemory(s.Memory);
        else if (Available() < 1.0)
            throw new InvalidOperationException("Free at least 1 GB of Windows commit for the emulator before starting with temporary RAM.");
        List<string> a = BaseArgs(s.Memory,s.RelativePC);
        if (s.FileRam) {
            a[1]+=",memory-backend=pi4ram";
            a.AddRange(new string[]{"-object","memory-backend-ram,id=pi4ram,size="+s.Memory+"G,reserve=off,share=off"});
        }
        string backing=!Profile.Portable && String.IsNullOrEmpty(s.BaseImage)?"":",backing.driver=raw,backing.read-only=on,"+
            "backing.file.driver=file,backing.file.filename="+Profile.BasePath(s).Replace(",",",,");
        a.AddRange(new string[] { "-kernel",p.Image,
            "-device","loader,file=" + p.Cmos.Replace(",",",,") + ",addr=0x" + cmos.ToString("x") + ",force-raw=on",
            "-drive","file=" + p.Card.Replace(",",",,") + ",if=sd,format=qcow2"+backing,
            "-global","bcm2838-peripherals.vmchannel-root=" + p.Share,
            "-global","hostnet.sockets=" + (s.Network ? "on" : "off"),
            "-global","bcm2835-vsyncgen.hz=" + s.Refresh,
            "-device","usb-hub,bus=usb-bus.0,port=1,ports=2",
            "-device","usb-kbd,bus=usb-bus.0,port=1.1",
            "-device","usb-tablet,bus=usb-bus.0,port=1.2",
            "-audiodev", (!headless && s.Sound ? "dsound" : "none") + ",id=snd0",
            "-display",headless ? "none" : "dx11"
        });
        string dns=HostDns.Resolve(s);
        if (!String.IsNullOrEmpty(dns) && dns!="192.168.1.254")
            a.AddRange(new string[]{"-global","hostnet.dns="+dns});
        if (s.Mode != "") a.AddRange(new string[]{"-global","bcm2835-property.mode=" + s.Mode});
        if (s.Colours=="Swap" || (s.Colours=="Auto" && p.Digest!=Profile.Hash530))
            a.AddRange(new string[]{"-global","bcm2835-fb.reverse-pixel-order=on"});
        if (!s.NoUsbAutoConnect) a.AddRange(new string[]{"-global","vmchannel.usb-direct=on"});
        if (s.Bridge) a.AddRange(new string[]{"-global","vmchannel.control=on"});
        return a;
    }
}
}
