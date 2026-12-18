// A private guest owned by one Pi4Control process. No desktop pipe, no
// persistent SD, no keyboard bootstrap, and no access to a profile's share.
using System;
using System.Diagnostics;
using System.IO;
using System.Threading;
using J = System.Collections.Generic.Dictionary<string,object>;

namespace Pi4 {
internal sealed class Lab : IDisposable {
    const string TemplateHash="db6e5972ef64248a85270435fcac8d29e32e5c7653aab87e0c5239155faaf535";
    const string PortableHash="f440771048d2da16bd28244c394778e923c7f9506515eb8805664ac96fe137ae";
    readonly int ram;
    Bridge bridge;
    Qmp q;
    string session, card, share;
    public Lab(int memory) { ram=memory; }
    void Boot() {
        if (bridge!=null) return;
        Profile p=Profile.Builtin(false);
        Settings s=new Settings { Memory=ram, Sound=false, Network=false, Bridge=true,
            BaseImage=Settings.Load().BaseImage };
        Machine.CheckMemory(ram);
        // Only a copy of the known clean overlay may become writable.
        string source=Util.Here("Persistent-kit","Pi4-Studio-lab.qcow2");
        string expected=Profile.Portable?PortableHash:TemplateHash;
        if (Profile.FileHash(source)!=expected) throw new IOException("The offline lab SD checksum failed.");
        session=Util.Here("State","Labs",Guid.NewGuid().ToString("N"));
        if (Directory.Exists(session)) throw new IOException("A lab already uses this folder.");
        try {
            share=p.Share=Path.Combine(session,"HostFS");
            Directory.CreateDirectory(share);
            card=p.Card=Path.Combine(session,"Lab.qcow2");
            File.Copy(source,card,false);
            if (Profile.FileHash(card)!=expected) throw new IOException("The lab SD copy failed verification.");
            q=new Qmp(Machine.Exe,Machine.Arguments(p,s,true),false,null,true);
            bridge=new Bridge(q,p,s,Console.Error.WriteLine,false);
            Stopwatch timer=Stopwatch.StartNew();
            int stable=0;
            while (stable<12) {
                if (timer.Elapsed.TotalSeconds>=100) throw new TimeoutException("PiControl did not load in the clean guest.");
                Thread.Sleep(200);
                stable=bridge.Ready?stable+1:0;
            }
        } catch { Dispose(); throw; }
    }
    public object Invoke(string name,J args) {
        if (name=="pi4_lab_stop") {
            Dispose();
            return "Private Pi 4 stopped.";
        }
        if (name=="pi4_connect") Boot();
        if (bridge==null) {
            if (name=="pi4_status") return Util.Obj("session","lab","running",false,"control","stopped",
                "ram_gb",ram,"hostnet_sockets",false);
            throw new InvalidOperationException("Start this private guest with pi4_connect first.");
        }
        if (name=="pi4_connect" || name=="pi4_status") {
            J info=(J)bridge.Call("pi4_status",new J());
            info["hostfs"]=share;
            return info;
        }
        return bridge.Call(name,args);
    }
    public int Run(string[] args,int first) {
        if (first>=args.Length) throw new ArgumentException("Supply one or more quoted RISC OS commands.");
        Boot();
        for (int i=first;i<args.Length;i++) {
            J response=(J)bridge.Call("riscos_run",Util.Obj("command",args[i]));
            Console.Write(response["output"]);
            foreach (string note in (string[])response["notices"]) Console.Error.WriteLine(note);
            int rc=(int)response["return_code"];
            if (rc!=0) return rc;
        }
        return 0;
    }
    public void Dispose() {
        try {
            if (bridge!=null) bridge.Dispose();
            if (q!=null) q.Dispose();
        } finally {
            bridge=null; q=null;
            string path=session; session=null;
            if (path!=null) {
                // Never recurse into guest output. Keep files a command created.
                try {
                    if (card!=null && File.Exists(card)) File.Delete(card);
                    if (Directory.Exists(share) && (File.GetAttributes(share)&FileAttributes.ReparsePoint)==0) {
                        string module=Path.Combine(share,Share.Module);
                        if (File.Exists(module) && (File.GetAttributes(module)&FileAttributes.ReparsePoint)==0 &&
                            Util.Hash(Util.ReadSmall(module,65536))=="dcc65d8adfd2a725b4d706bad6369ac523d3c84dabbe70855600b9a01d81ba0e")
                            File.Delete(module);
                        if (Directory.GetFileSystemEntries(share).Length==0) Directory.Delete(share);
                    }
                    if (Directory.Exists(path) && Directory.GetFileSystemEntries(path).Length==0)
                        Directory.Delete(path);
                    else if (Directory.Exists(path)) Console.Error.WriteLine("Lab files retained in "+path);
                } catch (Exception e) { Console.Error.WriteLine("Check lab files in "+path+". "+e.Message); }
                card=share=null;
            }
        }
    }
}
}
