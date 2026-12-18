using System;
using System.Collections.Generic;
using System.IO;
using System.Text.RegularExpressions;
using J=System.Collections.Generic.Dictionary<string,object>;

namespace Pi4 {
// A per-session address map. Load only through the same HostFS boundary
// used for text transfers. A failed load leaves the old map in place.
internal sealed class Symbols {
    readonly SortedList<uint,string> labels=new SortedList<uint,string>();
    readonly Dictionary<string,uint> names=new Dictionary<string,uint>(StringComparer.Ordinal);
    public Symbols(string source=null) {
        if(source==null) return;
        int line=0;
        foreach(string raw in source.Split('\n')) {
            line++;
            string s=raw.Trim();
            if (s.Length==0 || s[0]=='#' || s[0]==';') continue;
            Match match=Regex.Match(s,@"\A(?:&|0[xX])?([a-fA-F0-9]{1,8})[ \t]+([!-~]{1,120})\z");
            if (!match.Success) throw new InvalidDataException("Invalid symbol on line "+line+".");
            uint address=Convert.ToUInt32(match.Groups[1].Value,16);
            string label=match.Groups[2].Value;
            if (names.ContainsKey(label) || labels.ContainsKey(address))
                throw new InvalidDataException("Duplicate symbol or address on line "+line+".");
            if (names.Count==16384) throw new InvalidDataException("Symbol maps may contain up to 16384 labels.");
            labels.Add(address,label);
            names.Add(label,address);
        }
        if (names.Count==0) throw new InvalidDataException("No symbols in the map.");
    }
    public int Count { get {return names.Count;} }
    public string Find(string name) {
        uint address;
        if (!names.TryGetValue(name,out address)) throw new ArgumentException("Unknown symbol "+name+".");
        return address.ToString("x8");
    }
    public string Resolve(string raw) {
        if (raw.StartsWith("@",StringComparison.Ordinal)) return Find(raw.Substring(1));
        return raw;
    }
    public J Lookup(uint address) {
        int lo=0,hi=labels.Count;
        while(lo<hi) {
            int mid=(lo+hi)/2;
            if (labels.Keys[mid]>address) hi=mid;
            else lo=mid+1;
        }
        bool valid=lo>0 && (lo<labels.Count || address==labels.Keys[lo-1]);
        return Util.Obj("address",address.ToString("x8"),"symbol",valid?labels.Values[lo-1]:null,
            "offset",valid?(object)(address-labels.Keys[lo-1]):null);
    }
    public void Annotate(J result) {
        if (Count==0) return;
        string[] lines=(string[])result["lines"];
        for(int i=0;i<lines.Length;i++) {
            Match m=Regex.Match(lines[i],@"^\s*(?:0x)?0*([A-Fa-f0-9]{1,8})\s*:");
            if (!m.Success) continue;
            J hit=Lookup(Convert.ToUInt32(m.Groups[1].Value,16));
            if (hit["symbol"]!=null) lines[i]+="    <"+hit["symbol"]+"+"+hit["offset"]+">";
        }
    }
}
internal sealed partial class Execution {
    Symbols symbols=new Symbols();
    public J SymbolCommand(J args,Share share) {
        string action=Util.Str(args,"action","lookup");
        switch(action) {
        case "clear": symbols=new Symbols();break;
        case "load": symbols=new Symbols(share.Read(Util.Str(args,"path")));break;
        case "find": return Util.Obj("address",symbols.Find(Util.Str(args,"name")));
        case "lookup":
            ulong value=ArmDebug.Address(Util.Str(args,"address"));
            if (value>UInt32.MaxValue) throw new ArgumentException("Use a 32-bit address.");
            return symbols.Lookup((uint)value);
        default: throw new ArgumentException("Use load, find, lookup or clear.");
        }
        return Util.Obj("count",symbols.Count);
    }
    public J Inspect(bool listing,J args) {
        J copy=new J(args);
        copy["address"]=symbols.Resolve(Util.Str(args,"address"));
        J result=reader.Inspect(listing,copy);
        if(listing && !Util.Flag(args,"physical",false)) symbols.Annotate(result);
        return result;
    }
    static uint Word(string data,int index) {
        uint v=0;
        for (int i=3;i>=0;i--) v=(v<<8)|Convert.ToByte(data.Substring(index*8+i*2,2),16);
        return v;
    }
    static uint Reg(J regs,string name) {return Convert.ToUInt32(Util.Str(regs,name),16);}
    bool ValidLink(uint lr) {
        if (lr<4 || (lr&3)==2) return false;
        try {
            reader.Inspect(false,Util.Obj("address",(lr&~1u).ToString("x8"),"length",2));
            return true;
        } catch (ArgumentException) {return false;}
    }
    // APCS stack backtrace data structure ending at [fp]. There is no
    // assumed layout for assembler routines or for arbitrary stack words.
    bool Caller(uint fp,uint sp,out uint next,out uint savedSp,out uint link) {
        next=savedSp=link=0;
        if (fp<12 || (fp&3)!=0 || fp-12<sp || fp-sp>0x1000000) return false;
        string data;
        try { data=(string)reader.Inspect(false,Util.Obj("address",(fp-12).ToString("x8"),"length",16))["data"]; }
        catch (ArgumentException) {return false;}
        next=Word(data,0); savedSp=Word(data,1); link=Word(data,2);
        return savedSp>fp && (savedSp&3)==0 && savedSp-fp<=0x1000000 &&
            (next==0 || ((next&3)==0 && next>=savedSp && next-savedSp<=0x1000000)) &&
            Word(data,3)!=0 && ValidLink(link);
    }
    J Backtrace(J args) {
        int limit=Util.Num(args,"depth",1,64,16);
        bool resume=Running();
        if (resume) q.Call("stop");
        try {
            J regs=registers();
            uint pc=Reg(regs,"pc"), sp=Reg(regs,"r13"), fp=Reg(regs,"r11");
            List<J> frames=new List<J>();
            bool truncated=true;
            while(frames.Count<limit) {
                J mark=symbols.Lookup(pc);
                uint next,savedSp,link;
                bool valid=Caller(fp,sp,out next,out savedSp,out link);
                string lr=frames.Count==0?Util.Str(regs,"r14"):(valid?link.ToString("x8"):null);
                frames.Add(Util.Obj("level",frames.Count,"pc",pc.ToString("x8"),"sp",sp.ToString("x8"),
                    "fp",fp.ToString("x8"),"lr",lr,"symbol",mark["symbol"],"offset",mark["offset"]));
                if (!valid) {truncated=fp!=0 || frames.Count==1; break;}
                pc=link&~1u;sp=savedSp;fp=next;
            }
            return Util.Obj("frames",frames.ToArray(),"truncated",truncated);
        } finally { if (resume) q.Call("cont"); }
    }
    J StepOut() {
        J regs=registers();
        uint next,sp,link;
        bool frame=Caller(Reg(regs,"r11"),Reg(regs,"r13"),out next,out sp,out link);
        if (!frame) {
            link=Reg(regs,"r14");
            if (!ValidLink(link)) throw new InvalidOperationException("No usable return address in the frame or link register.");
        }
        if ((link&~1u)==Reg(regs,"pc")) throw new InvalidOperationException("The return address is the current PC.");
        J result=Continue((link&~1u).ToString("x8"));
        result["source"]=frame?"APCS":"r14";
        return result;
    }
}
}
