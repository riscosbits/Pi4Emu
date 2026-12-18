using System;
using System.IO;
using System.Text;
using Pi4;
class LinkCheck {
    [STAThread]
    static void Main() {
        string target=Util.Here("check-"+Guid.NewGuid().ToString("N")+".lnk");
        Shortcut.Create(target,Profile.Builtin(false));
        byte[] data=File.ReadAllBytes(target);
        if(BitConverter.ToUInt32(data,0)!=76)throw new Exception("Header");
        string text=Encoding.Unicode.GetString(data)+" "+Encoding.Unicode.GetString(data,1,data.Length-1);
        if(!text.Contains("/start 531")||text.IndexOf("Pi4.exe",StringComparison.OrdinalIgnoreCase)<0)
            throw new Exception("Target");
        if(Shortcut.Valid("531 /extra"))throw new Exception("Args");
        try { Shortcut.Create(target,Profile.Builtin(true));throw new Exception("Replaced"); }
        catch(IOException){}
        Console.WriteLine("Checked profile shortcut, arguments, target and overwrite protection.");
    }
}
