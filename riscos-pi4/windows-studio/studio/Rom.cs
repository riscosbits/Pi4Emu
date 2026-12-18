using System;
using System.IO;
using System.IO.Compression;
using System.Collections.Generic;
using System.Text;
using System.Threading;

namespace Pi4 {
internal static class Rom {
    public const int Limit = 64 * 1024 * 1024;
    static uint Word(byte[] b,int p) { return BitConverter.ToUInt32(b,p); }
    public static int Size(byte[] bytes) {
        const int pos = 65536;
        if (bytes.Length < pos + 28 || Word(bytes,pos) != 0x6d49534f)
            throw new InvalidDataException("This is not a Pi RISC OS image. The OSIm header is missing.");
        uint size = Word(bytes,pos+8);
        uint packed = (Word(bytes,pos+4) & 1) != 0 ? Word(bytes,pos+20) : size;
        if (size < 0x10000 || size > Limit-pos || packed < 28 || packed > size ||
            (size & 3) != 0 || packed + pos > bytes.Length)
            throw new InvalidDataException("The Pi image is incomplete or its length is invalid.");
        return (int)size;
    }
    public static byte[] ReadImage(string path) {
        if (!path.EndsWith(".zip", StringComparison.OrdinalIgnoreCase)) return Util.ReadSmall(path,Limit);
        using (FileStream stream=File.OpenRead(path)) {
            if (stream.Length > 128*1024*1024) throw new InvalidDataException("Choose a Pi ROM download under 128 MB.");
            using (ZipArchive archive = new ZipArchive(stream,ZipArchiveMode.Read)) {
                ZipArchiveEntry entry=null;
                foreach (ZipArchiveEntry e in archive.Entries) {
                    if (String.Equals(e.Name,"RISCOS.IMG",StringComparison.OrdinalIgnoreCase)) {
                        if (entry!=null) throw new InvalidDataException("Multiple RISCOS.IMG files. Select one image directly.");
                        entry=e;
                    }
                }
                if (entry==null || entry.Length>Limit)
                    throw new InvalidDataException("Expected one RISCOS.IMG file in the ROM download.");
                using (Stream f=entry.Open()) {
                    byte[] image = new BinaryReader(f).ReadBytes((int)entry.Length);
                    if (image.Length!=entry.Length || f.ReadByte()!=-1)
                        throw new InvalidDataException("The zipped image length is incorrect.");
                    return image;
                }
            }
        }
    }
    // Same module-chain convention as riscos-pi4/tools/mkrom.py. Check
    // every offset and bound the walk, including for damaged images.
    public static int EtherIndex(byte[] data) {
        int best = 39, result = -1;
        for (int start=0x10040; start<=Math.Min(0x80000,data.Length-4); start+=4) {
            int pos=start, count=0, index=-1;
            while (pos+4<=data.Length && count<=512) {
                int size=(int)Word(data,pos-4);
                if (size==0) {
                    if (count>best) { best=count; result=index; }
                    break;
                }
                if (size<32 || size>data.Length-pos || (size & 3)!=0) break;
                int title=(int)Word(data,pos+16);
                if (title<=16 || title>=size) break;
                int begin=pos+title, end=begin, limit=Math.Min(pos+size,begin+90);
                while (end<limit && data[end]>=32 && data[end]<=126) end++;
                if (end==limit || end<=begin || data[end]!=0) break;
                string name=Encoding.ASCII.GetString(data,begin,end-begin);
                if (count==0 && name!="UtilityModule") break;
                if (name=="EtherGENET") index=count;
                count++;
                pos+=size;
            }
        }
        return result;
    }
    static readonly int[] Unplug = {173,174,175,176,6,7,217,218,219,18,19,9,130,131,141,142,231};
    static void Toggle(byte[] cmos, int index, bool value) {
        int n=index-8;
        if (n<0 || n>=Unplug.Length*8) throw new InvalidDataException("EtherGENET is outside the supported CMOS table.");
        int offset=Unplug[n/8], mask=1 << (n%8);
        cmos[offset]=(byte)(value ? cmos[offset] | mask : cmos[offset] & ~mask);
    }
    static byte Checksum(byte[] bytes) {
        int sum=1;
        for (int i=0;i<2048;i++) if (i<0xef || i>=0x100) sum+=bytes[i];
        return (byte)(sum & 255);
    }
    public static byte[] MakeCmos(int index) {
        byte[] data = Util.ReadSmall(Profile.Builtin(false).Cmos,2052);
        if (Util.Hash(data)!=Profile.Cmos531)
            throw new InvalidDataException("Restore the original 5.31 cmos.bin before importing a new ROM.");
        Toggle(data,105,false);
        Toggle(data,index,true);
        data[0xef]=Checksum(data);
        return data;
    }
    static void CheckCmos(byte[] data) {
        if (data.Length!=2052 || Checksum(data)!=data[0xef])
            throw new InvalidDataException("Expected a 2,052-byte Pi CMOS file with a valid checksum.");
    }
    public static int Probe(string path, int size) {
        // Let the image's own Pi HAL unpack it. No SD, HostFS, HostNet,
        // control module, audio, display or attached input devices.
        Machine.CheckMemory(2);
        List<string> a = Machine.BaseArgs(2,false);
        a.AddRange(new string[] { "-kernel",path,"-global","hostnet.sockets=off",
            "-audiodev","none,id=snd0","-display","none" });
        string dump = Path.Combine(Path.GetDirectoryName(path),Guid.NewGuid().ToString("N") + ".raw");
        try {
            using (Qmp q = new Qmp(Machine.Exe,a,false,null)) {
                foreach (int wait in new int[]{4500,4000,7000}) {
                    Thread.Sleep(wait);
                    try {
                        q.Call("memsave","val",0xfc000000L,"size",size+65536,"filename",dump,"cpu-index",0);
                    } catch (InvalidOperationException) { continue; }
                    byte[] expanded=Util.ReadSmall(dump,Limit);
                    if (expanded.Length==size+65536 && Word(expanded,65536)==0x6d49534f) {
                        int n=EtherIndex(expanded);
                        if (n>=0) return n;
                    }
                }
            }
        } finally { if (File.Exists(dump)) File.Delete(dump); }
        throw new InvalidDataException("Could not locate EtherGENET in the expanded Pi ROM. Supply matching CMOS if this is a specialist image.");
    }
    public static Profile Import(string file, string label, bool special, string customCmos, string sourceCard, Action<string> status) {
        if (String.IsNullOrWhiteSpace(label) || label.Length>64) throw new ArgumentException("Enter a ROM name of up to 64 characters.");
        status("Checking the ROM header and image size...");
        byte[] data=ReadImage(file);
        int size=Size(data);
        string sha=Util.Hash(data);
        if (special && (sha==Profile.Hash530 || sha==Profile.Hash531))
            throw new InvalidDataException("This is a stock ROM. Clear the specialist option for this file.");
        string folder=Path.Combine(Profile.Library,sha.Substring(0,16));
        if (Directory.Exists(folder)) throw new IOException("This ROM is already in the library. Select it in the ROM list.");
        Directory.CreateDirectory(Profile.Library);
        string temp=Path.Combine(Profile.Library, ".import-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(temp);
        string path=Path.Combine(temp,"RISCOS.IMG");
        try {
            File.WriteAllBytes(path,data);
            byte[] cmos;
            int index=-1;
            if (!String.IsNullOrEmpty(customCmos)) cmos=Util.ReadSmall(customCmos,2052);
            else {
                index=EtherIndex(data);
                if (index<0) {
                    status("Checking the compressed ROM without an SD card or host access...");
                    index=Probe(path,size);
                }
                cmos=MakeCmos(index);
            }
            CheckCmos(cmos);
            string hash=Util.Hash(cmos);
            if (String.IsNullOrEmpty(customCmos) && ((sha==Profile.Hash531 && hash!=Profile.Cmos531) ||
                (sha==Profile.Hash530 && hash!=Profile.Cmos530)))
                throw new InvalidDataException("The generated CMOS does not match the reference ROM.");
            File.WriteAllBytes(Path.Combine(temp,"cmos.bin"),cmos);
            status("Copying the stopped SD card to the new profile...");
            Profile.CopyCard(sourceCard,Path.Combine(temp,"SD.qcow2"));
            Directory.CreateDirectory(Path.Combine(temp,"HostFS"));
            File.WriteAllText(Path.Combine(temp,"profile.json"), Util.Encode(Util.Obj(
                "title",label.Trim(),"sha256",sha,"cmos",hash,"specialist",special,"etherGENET",index)), Util.Utf8);
            Directory.Move(temp,folder);
            return Profile.FromFolder(folder);
        } finally {
            if (Directory.Exists(temp) && Path.GetDirectoryName(Path.GetFullPath(temp))==Path.GetFullPath(Profile.Library)
                && Path.GetFileName(temp).StartsWith(".import-",StringComparison.Ordinal))
                Directory.Delete(temp,true);
        }
    }
}
}
