// Bounded, read-only inspection of the Pi 4's emulated main core.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Text;
using System.Text.RegularExpressions;
using J=System.Collections.Generic.Dictionary<string,object>;
namespace Pi4 {
internal sealed class ArmDebug {
    readonly Qmp q;
    readonly int memory;
    public ArmDebug(Qmp machine,int gb) { q=machine;memory=gb; }
    string Monitor(string op) {
        return (string)q.Call("human-monitor-command","command-line",op,"cpu-index",0);
    }
    internal static ulong Address(string raw) {
        string text=raw.Trim();
        if (text.StartsWith("&")) text=text.Substring(1);
        else if (text.StartsWith("0x",StringComparison.OrdinalIgnoreCase)) text=text.Substring(2);
        if (!Regex.IsMatch(text,@"\A[0-9a-fA-F]{1,9}\z"))
            throw new ArgumentException("Use a hexadecimal ARM address, for example &FC000000.");
        return UInt64.Parse(text,NumberStyles.AllowHexSpecifier,CultureInfo.InvariantCulture);
    }
    ulong Map(ulong address,bool physical) {
        ulong translated=address;
        if (!physical) {
            string line=Monitor("gva2gpa 0x"+address.ToString("x"));
            Match m=Regex.Match(line,@"\bgpa:\s*0x([0-9A-Fa-f]+)\b");
            if (!m.Success) throw new ArgumentException("Unmapped ARM address &"+address.ToString("X8"));
            translated=Address(m.Groups[1].Value);
        }
        if (translated>=((ulong)memory<<30) || (translated>=0xfc000000UL && translated<0x100000000UL))
            throw new ArgumentException("This address is outside Pi RAM. Device registers cannot be inspected here.");
        return translated;
    }
    public J Inspect(bool disassemble,J args) {
        bool physical=Util.Flag(args,"physical",false);
        ulong address=Address(Util.Str(args,"address"));
        int count=disassemble?Util.Num(args,"count",1,256,16):Util.Num(args,"length",1,4096,64);
        int length=disassemble?4*count:count;
        ulong last=address+(uint)length-1;
        if (last>=(physical?(1UL<<33):(1UL<<32))) throw new ArgumentException("Address out of range.");
        if (disassemble && (address&1)!=0) throw new ArgumentException("Use an even instruction address.");
        bool resume=(bool)((J)q.Call("query-status"))["running"];
        // Stabilise the guest page tables and CPU mode. A machine paused
        // by its owner stays paused, even when a mapping check fails.
        if (resume) q.Call("stop");
        try {
            StringBuilder data=new StringBuilder();
            for (ulong a=address; a<=last;) {
                int bytes=Math.Min((int)(last-a+1),4096-(int)(a&4095));
                ulong pa=Map(a,physical);
                Map(a+(uint)bytes-1,physical);
                if (!disassemble) {
                    // All operands are integers rendered here. No client-
                    // supplied monitor syntax or filesystem paths.
                    string dump=Monitor("xp /"+bytes+"xb 0x"+pa.ToString("x"));
                    int start=data.Length;
                    foreach (Match m in Regex.Matches(dump,@"\b0x([0-9A-Fa-f]{2})\b"))
                        data.Append(m.Groups[1].Value);
                    if (data.Length-start!=bytes*2) throw new IOException("Incomplete guest RAM read.");
                }
                a+=(uint)bytes;
            }
            if (disassemble) {
                string listing=Monitor((physical?"xp /":"x /")+count+"i 0x"+address.ToString("x"));
                string[] lines=listing.Split(new[]{'\n','\r'},StringSplitOptions.RemoveEmptyEntries);
                return Util.Obj("lines",lines);
            }
            return Util.Obj("addr",address.ToString("x8"),"physical",physical,"len",length,"data",data.ToString());
        } finally { if (resume) q.Call("cont"); }
    }
}
}
