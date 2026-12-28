using System;
using System.Collections.Generic;
using System.IO;
using System.Text;
using System.Text.RegularExpressions;
using J = System.Collections.Generic.Dictionary<string,object>;

namespace Pi4 {
internal sealed class Share {
    public const string Module = "PiControl,ffa";
    const string PreDesk = "!Boot/Choices/Boot/PreDesk/ZPi4Ctl,ffa";
    const string Resources = "!Boot/Resources/Pi4Boot";
    readonly string root;
    static readonly Regex Devices = new Regex(@"^(CON|PRN|AUX|NUL|COM[0-9¹²³]|LPT[0-9¹²³]|CONIN\$|CONOUT\$)([ .]|$)",
        RegexOptions.IgnoreCase|RegexOptions.CultureInvariant);
    static readonly Regex Suffix = new Regex(@",[a-fA-F0-9]{3}\z");
    static readonly Encoding Latin = Encoding.GetEncoding(28591,EncoderFallback.ExceptionFallback,DecoderFallback.ExceptionFallback);
    public Share(string folder) {
        root=Path.GetFullPath(folder).TrimEnd('\\');
        Check(root);
    }
    static void Check(string path) {
        try {
            if ((File.GetAttributes(path) & FileAttributes.ReparsePoint)!=0)
                throw new IOException("HostFS links and junctions are unavailable through the bridge.");
        } catch (FileNotFoundException) {} catch (DirectoryNotFoundException) {}
    }
    string Resolve(string path,bool directory,bool create=false) {
        Check(root);
        if (directory && path==".") return root;
        if (String.IsNullOrWhiteSpace(path) || path.Length>240 || path.Contains("\\") || Path.IsPathRooted(path))
            throw new ArgumentException("Use a HostFS relative path with / separators.");
        string[] parts=path.Split('/');
        string target=root;
        for (int i=0;i<parts.Length;i++) {
            string p=parts[i];
            if (String.IsNullOrWhiteSpace(p) || p=="." || p==".." || p!=p.Trim() || p.EndsWith(".") ||
                p.IndexOfAny(Path.GetInvalidFileNameChars())>=0 || Devices.IsMatch(p))
                throw new ArgumentException("Invalid HostFS path component.");
            target=Path.GetFullPath(Path.Combine(target,p));
            if (!target.StartsWith(root+"\\",StringComparison.OrdinalIgnoreCase))
                throw new ArgumentException("The path is outside HostFS.");
            Check(target);
            if (create && i<parts.Length-1 && !Directory.Exists(target)) {
                Directory.CreateDirectory(target);
                Check(target);
            }
        }
        return target;
    }
    public List<string> List(string path) {
        List<string> result=new List<string>();
        foreach (string item in Directory.EnumerateFileSystemEntries(Resolve(path,true))) {
            FileAttributes attr=File.GetAttributes(item);
            if ((attr & FileAttributes.ReparsePoint)!=0) continue;
            if (result.Count>=8192) throw new IOException("This folder has more than 8,192 entries.");
            result.Add(Path.GetFileName(item) + ((attr&FileAttributes.Directory)!=0 ? "/" : ""));
        }
        result.Sort(StringComparer.OrdinalIgnoreCase);
        return result;
    }
    public string Read(string path,bool binary=false) {
        string file=Resolve(path,false);
        if (!File.Exists(file) && !Suffix.IsMatch(file)) {
            string parent=Path.GetDirectoryName(file);
            string selected=null;
            foreach (string item in Directory.EnumerateFiles(parent)) {
                if (Suffix.IsMatch(item) && String.Equals(item.Substring(0,item.Length-4),file,StringComparison.OrdinalIgnoreCase)) {
                    if (selected!=null) throw new ArgumentException("Specify the ,xxx suffix because multiple filetypes match.");
                    selected=item;
                }
            }
            if (selected!=null) file=selected;
        }
        Check(file);
        byte[] data=Util.ReadSmall(file,1024*1024);
        return binary?Convert.ToBase64String(data):Latin.GetString(data);
    }
    public string Write(J args) {
        string path=Util.Str(args,"path"), type=Util.Str(args,"filetype","fff");
        if (type.Length!=0 && !Regex.IsMatch(type,@"\A[A-Fa-f0-9]{3}\z")) throw new ArgumentException("Use three hex digits or an empty filetype.");
        if (type.Length!=0 && !Suffix.IsMatch(path)) path+=","+type.ToLowerInvariant();
        if (String.Equals(path,Module,StringComparison.OrdinalIgnoreCase) ||
            String.Equals(path,Resources+"/"+Module,StringComparison.OrdinalIgnoreCase))
            throw new IOException("The bridge module is reserved.");
        string content=Util.Str(args,"content");
        byte[] data=Util.Flag(args,"base64",false)?Convert.FromBase64String(content):Latin.GetBytes(content);
        if (data.Length>1024*1024) throw new IOException("HostFS bridge writes are limited to 1 MB.");
        string file=Resolve(path,false,true);
        Util.Atomic(file,data,true);
        return file;
    }
    // A running bridge needs no bootstrap file. Resolve one only if the
    // user requests a manual load or installs automatic loading on SD.
    public string PrepareUsbTask(bool hostBoot) {
        string index=Resolve("Pi4USB",true);
        if (Directory.Exists(index) || File.Exists(index))
            throw new IOException("Direct USB needs the name Pi4USB at the root of HostFS. Rename that item or choose working copies in Drive access.");
        byte[] bytes;
        using (Stream resource=typeof(Share).Assembly.GetManifestResourceStream("Pi4USB")) {
            if(resource==null) throw new IOException("Missing embedded Pi4USB task.");
            bytes=new BinaryReader(resource).ReadBytes((int)resource.Length);
        }
        const string tasks="!Boot/Choices/Boot/Tasks";
        string folder=hostBoot || Directory.Exists(Resolve(tasks,true)) ? tasks+"/" : "";
        string path=Resolve(folder+"Pi4USBTask,ff8",false,hostBoot);
        if(!File.Exists(path)) Util.Atomic(path,bytes,false);
        else if(Util.Hash(Util.ReadSmall(path,65536))!=Util.Hash(bytes))
            throw new IOException("An existing Pi4USBTask differs from the supplied version. It was left unchanged.");
        return "HostFS:$."+folder.Replace('/','.')+"Pi4USBTask";
    }
    public string PrepareModule(out string guest) {
        byte[] bytes;
        using (Stream resource=typeof(Share).Assembly.GetManifestResourceStream("PiControl")) {
            if (resource==null) throw new IOException("Missing embedded PiControl module.");
            bytes=new BinaryReader(resource).ReadBytes((int)resource.Length);
        }
        string installed=Resolve(PreDesk,false);
        if (File.Exists(installed) && new FileInfo(installed).Length==bytes.Length &&
            Util.Hash(Util.ReadSmall(installed,65536))==Util.Hash(bytes)) {
            guest="HostFS:$.!Boot.Choices.Boot.PreDesk.ZPi4Ctl";
            return installed;
        }
        // Do not manufacture a partial !Boot on a data-only share.
        bool internalBoot=Directory.Exists(Resolve(Resources,true));
        string path=Resolve(internalBoot?Resources+"/"+Module:Module,false);
        guest=internalBoot?"HostFS:$.!Boot.Resources.Pi4Boot.PiControl":"HostFS:$.PiControl";
        if (!File.Exists(path)) Util.Atomic(path,bytes,false);
        else if (Util.Hash(Util.ReadSmall(path,65536))!=Util.Hash(bytes))
            throw new IOException("A different module already exists at "+guest+". Move it aside before using Control Bridge.");
        return path;
    }
}
}
