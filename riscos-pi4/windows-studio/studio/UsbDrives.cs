// SPDX-License-Identifier: GPL-2.0-or-later
using System;
using System.Collections.Generic;
using System.IO;
using System.Management;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Win32.SafeHandles;

namespace Pi4 {
// A drive letter alone does not identify a USB device. Only share mounted
// removable volumes on the USB bus, never a whole physical disk.
internal sealed class UsbVolume {
    public string Letter, Id, Label;
    public bool ReadOnly;
    public long TotalBytes;
    public uint Serial;
    public bool Same(UsbVolume b) {
        return b!=null && Letter==b.Letter && Serial==b.Serial && TotalBytes==b.TotalBytes &&
            String.Equals(Id,b.Id,StringComparison.OrdinalIgnoreCase);
    }
    public string Folder { get {return Letter+"\\";} }
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode)]
    static extern bool GetVolumeInformation(string path,StringBuilder label,int labelSize,
        out uint serial,out uint maxName,out uint flags,StringBuilder format,int formatSize);
    public bool Present() {
        uint serial,max,flags;
        var current=new StringBuilder(64);
        var fs=new StringBuilder(32);
        return GetVolumeNameForVolumeMountPoint(Folder,current,64) &&
            String.Equals(Id,current.ToString(),StringComparison.OrdinalIgnoreCase) &&
            GetVolumeInformation(Folder,null,0,out serial,out max,out flags,fs,fs.Capacity) &&
            serial==Serial && String.Equals(fs.ToString(),"FAT32",StringComparison.OrdinalIgnoreCase);
    }
    public string DiscName {
        get {
            var name=new StringBuilder(11);
            foreach (char c in (Label??"").Normalize(NormalizationForm.FormD)) {
                if ((c>='A' && c<='Z') || (c>='a' && c<='z') ||
                    (c>='0' && c<='9') || (c=='-' && name.Length!=0)) name.Append(c);
                if (name.Length==11) break;
            }
            return name.Length==0?"USB"+Letter.Substring(0,1):name.ToString();
        }
    }

    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    static extern SafeFileHandle CreateFile(string name,uint access,uint sharing,
        IntPtr security,uint mode,uint flags,IntPtr template);
    [DllImport("kernel32.dll", SetLastError=true)]
    static extern bool DeviceIoControl(SafeFileHandle file,uint code,byte[] input,int inSize,
        [Out] byte[] output,int outSize,out int count,IntPtr overlap);
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode)]
    static extern bool GetVolumeNameForVolumeMountPoint(string root,StringBuilder id,int size);

    static bool IsUsb(string id) {
        // Query metadata only. STORAGE_DEVICE_DESCRIPTOR.BusType is at offset 28.
        using (SafeFileHandle h=CreateFile(id.TrimEnd('\\'),0,7,IntPtr.Zero,3,0,IntPtr.Zero)) {
            if (h.IsInvalid) return false;
            byte[] input=new byte[12], output=new byte[1024];
            int count;
            return DeviceIoControl(h,0x002d1400,input,input.Length,output,output.Length,
                out count,IntPtr.Zero) && count>=32 && BitConverter.ToInt32(output,28)==7;
        }
    }
    static bool InUse(string root,string path) {
        if (String.IsNullOrEmpty(path)) return false;
        string drive=Path.GetPathRoot(Path.GetFullPath(path));
        return String.Equals(root,drive,StringComparison.OrdinalIgnoreCase);
    }
    public static List<UsbVolume> Scan(string card) {
        var result=new List<UsbVolume>();
        foreach (DriveInfo drive in DriveInfo.GetDrives()) {
            try {
                string root=drive.Name;
                if (root.Length!=3 || drive.DriveType!=DriveType.Removable ||
                    InUse(root,Util.Home) || InUse(root,card) || InUse(root,Environment.SystemDirectory)) continue;
                StringBuilder id=new StringBuilder(64);
                if (!GetVolumeNameForVolumeMountPoint(root,id,64) || id.Length!=49 ||
                    !IsUsb(id.ToString()) || !drive.IsReady) continue;
                string format=drive.DriveFormat.ToUpperInvariant();
                if (format!="FAT32") continue;
                uint serial,max,flags;
                if (!GetVolumeInformation(root,null,0,out serial,out max,out flags,null,0)) continue;
                string label=null;
                try { label=drive.VolumeLabel; }
                catch (IOException) {} catch (UnauthorizedAccessException) {}
                long capacity=drive.TotalSize;
                if(capacity<=0) continue;
                result.Add(new UsbVolume{Id=id.ToString(),Letter=root.Substring(0,2),ReadOnly=(flags & 0x80000)!=0,
                    Label=label,TotalBytes=capacity,Serial=serial});
            } catch (IOException) {} catch (UnauthorizedAccessException) {}
        }
        return result;
    }

    // Resolve the volume to its own disk device just before ejection. Never
    // walk up the USB tree to a shared hub or force a volume dismount.
    [DllImport("cfgmgr32.dll", CharSet=CharSet.Unicode,ExactSpelling=true)]
    static extern uint CM_Locate_DevNodeW(out uint dev,string id,uint flags);
    [DllImport("cfgmgr32.dll", CharSet=CharSet.Unicode,ExactSpelling=true)]
    static extern uint CM_Request_Device_EjectW(uint dev,out uint veto,StringBuilder name,uint length,uint flags);

    uint DiskNumber() {
        if(!Present() || !IsUsb(Id) || new DriveInfo(Folder).TotalSize!=TotalBytes)
            throw new IOException("The FAT32 volume has changed.");
        using(SafeFileHandle h=CreateFile(Id.TrimEnd('\\'),0,7,IntPtr.Zero,3,0,IntPtr.Zero)) {
            byte[] number=new byte[12];
            int count;
            // IOCTL_STORAGE_GET_DEVICE_NUMBER, FILE_DEVICE_DISK
            if(h.IsInvalid || !DeviceIoControl(h,0x002d1080,null,0,number,12,out count,IntPtr.Zero) ||
                count!=12 || BitConverter.ToUInt32(number,0)!=7)
                throw new IOException("Could not identify the disk.");
            return BitConverter.ToUInt32(number,4);
        }
    }
    internal uint EjectTarget() {
        uint index=DiskNumber();
        string instance=null;
        // Only used on a guest dismount. The normal scan never starts WMI.
        using(var query=new ManagementObjectSearcher(
            "SELECT PNPDeviceID, Partitions FROM Win32_DiskDrive WHERE Index="+
            index.ToString(System.Globalization.CultureInfo.InvariantCulture)))
        using(var disks=query.Get()) {
            foreach(ManagementObject disk in disks) using(disk) {
                if(instance!=null || Convert.ToUInt32(disk["Partitions"])!=1)
                    throw new IOException("Use Windows Eject for a disk with multiple partitions.");
                instance=(string)disk["PNPDeviceID"];
            }
        }
        uint dev;
        if(String.IsNullOrEmpty(instance) || CM_Locate_DevNodeW(out dev,instance,0)!=0 || DiskNumber()!=index)
            throw new IOException("Could not confirm the USB disk identity.");
        return dev;
    }
    public void Eject() {
        uint dev=EjectTarget();
        uint veto;
        var name=new StringBuilder(260);
        // All our file and metadata handles are closed. Let the Windows PnP
        // stack flush the filesystem and reject removal if anyone is using it.
        uint rc=CM_Request_Device_EjectW(dev,out veto,name,260,0);
        if(rc!=0) throw new IOException(String.Format(
            "Windows refused safe removal (CM {0:X}, veto {1}). Close open files and try again.",rc,veto));
        for(int n=0;n<40;n++) {
            if(!Present()) return;
            Thread.Sleep(125);
        }
        throw new IOException("Windows has not confirmed removal.");
    }
}

internal sealed class UsbDrives {
    const string Channel="/machine/soc/peripherals/vmchannel";
    readonly UsbVolume[] slots=new UsbVolume[4];
    readonly Qmp q;
    readonly string card;
    readonly Action<string> report,warning,notice;
    readonly AutoResetEvent wake=new AutoResetEvent(false);
    volatile bool stopping;
    Task worker;
    string last="";
    public UsbDrives(Qmp q,string card,Action<string> report,Action<string> warning,Action<string> notice) {
        this.q=q;this.card=card;this.report=report;this.warning=warning;this.notice=notice;
    }
    public void Start() { worker=Task.Run((Action)Watch); }
    public void Wake() { if(!stopping) wake.Set(); }
    public async Task Stop() {
        stopping=true;
        wake.Set();
        if(worker!=null) await worker;
        wake.Dispose();
    }
    void Watch() {
        var clock=System.Diagnostics.Stopwatch.StartNew();
        long scan=0;
        bool changed=true;
        while(!stopping) {
            try {
                bool mounted=Array.Exists(slots,v=>v!=null);
                if(mounted) ProcessRequests();
                if(changed || clock.ElapsedMilliseconds>=scan) {
                    Refresh(UsbVolume.Scan(card));
                    scan=clock.ElapsedMilliseconds+3000;
                }
            } catch(Exception e) {
                Publish("USB connection failed. "+e.Message);
            }
            if(!stopping) changed=wake.WaitOne(Array.Exists(slots,v=>v!=null)?1000:3000);
        }
    }
    void Publish(string text) {
        if(!stopping && last!=text) { last=text; report(text); }
    }
    void Bind(int i,string value) {
        q.Call("qom-set","path",Channel,"property","pi-usb","value",i.ToString()+value);
    }
    void ProcessRequests() {
        string mask=(string)q.Call("qom-get","path",Channel,"property","pi-usb");
        for(int i=0;i<slots.Length && !stopping;i++) {
            UsbVolume v=slots[i];
            if(v==null || mask.IndexOf((char)('A'+i))<0)continue;
            // The guest released the grant only after all its handles closed.
            // Acknowledge once, even if Windows vetoes the removal.
            Bind(i,"");
            slots[i]=null;
            Publish("Ejecting "+v.DiscName+". Leave it connected until Windows confirms removal.");
            try {
                v.Eject();
                string done=v.DiscName+" was ejected. It is safe to unplug.";
                Publish(done);
                notice(done);
            } catch(Exception e) {
                string reason="Could not eject "+v.DiscName+". Do not unplug it. "+e.Message;
                Publish(reason);
                warning(reason);
            }
            // On a veto the still-mounted stick gets a fresh grant and icon.
            Wake();
        }
    }
    internal void Refresh(List<UsbVolume> volumes) {
        for(int i=0;i<slots.Length;i++) {
            var slot=slots[i];
            if(slot==null || volumes.Exists(v=>slot.Same(v)))continue;
            Bind(i,"");
            slots[i]=null;
        }
        foreach(var v in volumes) {
            if(stopping || Array.Exists(slots,t=>v.Same(t)))continue;
            int i=Array.IndexOf(slots,null);
            if(i<0)break;
            if(!v.Present())continue;
            string alias=v.DiscName+"-"+Guid.NewGuid().ToString("N").Substring(0,8);
            string grant=String.Join("|","",v.Folder,v.Id,
                v.Serial.ToString(System.Globalization.CultureInfo.InvariantCulture),
                alias,v.ReadOnly?"ro":"rw");
            Bind(i,grant);
            slots[i]=v;
            notice(v.DiscName+" connected to RISC OS "+(v.ReadOnly?"(write protected).":"(read/write)."));
        }
        var names=new List<string>();
        foreach(var v in slots) if(v!=null)
            names.Add(v.Letter+" "+v.DiscName+(v.ReadOnly?" (write protected)":" (read/write)"));
        if(names.Count>0)Publish(String.Join("   ",names.ToArray()));
        else if(!last.EndsWith("safe to unplug."))Publish("Waiting for a removable FAT32 USB stick.");
    }
}
}
