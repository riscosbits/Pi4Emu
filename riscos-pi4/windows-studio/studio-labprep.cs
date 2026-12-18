// Development utility only. Run from a new, private fixture containing
// the Studio binaries, 5.31 ROM, and a copy of the original clean template.
using System;
using System.IO;
using System.Text;
using System.Threading;
using Pi4;
using J=System.Collections.Generic.Dictionary<string,object>;
class PrepareLab {
    const string Startup="SDFS::0.$.!Boot.Choices.Internet.Startup";
    const string Services="SDFS::0.$.!Boot.Choices.Boot.PreDesk.ZPi4Host";
    const string Intro="| Pi 4 offline test guest\n"+
        "RMEnsure HostFS 2.05 RMLoad SDFS::0.$.Pi4Boot.HostFS\n"+
        "RMEnsure HostFSFiler 0.01 RMLoad SDFS::0.$.Pi4Boot.HostFSFiler\n"+
        "HostFSTime\n"+
        "RMEnsure GVFill 1.03 RMLoad SDFS::0.$.Pi4Boot.GVFill\n"+
        "RMEnsure PiControl 0.01 RMLoad SDFS::0.$.Pi4Boot.PiControl\n";
    static string Run(Bridge bridge,string cmd) {
        J result=(J)bridge.Call("riscos_run",Util.Obj("command",cmd));
        string output=(string)result["output"];
        if ((int)result["return_code"]!=0) throw new IOException(cmd+" failed. "+output);
        return output;
    }
    static void Main() {
        Profile p=Profile.Builtin(false);
        p.Card=Util.Here("Lab.qcow2");
        p.Share=Util.Here("Transfer");
        if (Directory.Exists(p.Share) || File.Exists(p.Card)) throw new IOException("Use a new directory.");
        Profile.CopyCard(Util.Here("Persistent-kit","Pi4-Studio-clean.qcow2"),p.Card);
        if (Profile.FileHash(p.Card)!="3853f5dd599397bb1a1240e2c748c634fc280e563e67fd2fe9c860f17476be82")
            throw new InvalidDataException("Check original clean template.");
        Directory.CreateDirectory(p.Share);
        File.WriteAllText(Path.Combine(p.Share,"Offline,feb"),Intro,Encoding.ASCII);
        Settings s=new Settings {Memory=2,Bridge=true,Network=true,Sound=false};
        using (Qmp q=new Qmp(Machine.Exe,Machine.Arguments(p,s,true),false,Util.Here("prep.log"),true))
        using (Bridge b=new Bridge(q,p,s,Console.WriteLine,false)) {
            for (int i=0;i<240 && !b.Ready;i++) Thread.Sleep(500);
            if (!b.Ready) throw new IOException("PiControl did not start.");
            Thread.Sleep(5000);
            // PreDesk automatically loads modules. Keeping this binary in
            // PreDesk too could restart the bridge during a client call.
            Run(b,"Rename SDFS::0.$.!Boot.Choices.Boot.PreDesk.ZPi4Ctl SDFS::0.$.Pi4Boot.PiControl");
            Console.WriteLine(Run(b,"Info SDFS::0.$.Pi4Boot.PiControl"));
            foreach (string path in new[]{Startup,Services}) {
                Run(b,"Copy HostFS:$.Offline "+path+" ~C~DF~Q~P~R~V");
                string text=Run(b,"Type "+path);
                if (!text.Contains("RMEnsure PiControl") || text.Contains("HostNet"))
                    throw new IOException("Check "+path+" "+text);
                Console.WriteLine(Run(b,"Info "+path));
            }
            Console.WriteLine(Run(b,"SDFS:Dismount 0"));
            Thread.Sleep(1500);
        }
        Console.WriteLine(Profile.FileHash(p.Card));
    }
}
