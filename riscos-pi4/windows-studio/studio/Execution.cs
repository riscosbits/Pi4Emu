using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Threading;
using J=System.Collections.Generic.Dictionary<string,object>;

namespace Pi4 {
// Only the host bridge can alter these slots. Serialised by Bridge.Call.
// The final slot is never used by the user's persistent breakpoints.
internal sealed partial class Execution {
    readonly Qmp q;
    readonly Func<J> registers;
    readonly ArmDebug reader;
    readonly string path;
    readonly string[] slots = new string[64];
    readonly bool[] enabled = new bool[64];
    string target;
    public Execution(Qmp q,Func<J> registers,ArmDebug reader,string path) {
        this.q=q; this.registers=registers; this.reader=reader; this.path=path;
    }
    J State() {return (J)q.Call("query-status");}
    bool Running() {return (bool)State()["running"];}
    void Set(string value) {
        q.Call("qom-set","path",path,"property","pi-debug","value",value);
    }
    static string Address(string raw) {
        ulong a=ArmDebug.Address(raw);
        if (a>UInt32.MaxValue || (a&1)!=0)
            throw new ArgumentException("Use an even 32-bit ARM or Thumb instruction address.");
        return a.ToString("x8");
    }
    void WriteSlot(int slot,string value) {
        Set(slot.ToString(CultureInfo.InvariantCulture)+":"+(value??"off"));
    }
    void CancelTarget() {
        if (target!=null) {
            WriteSlot(64,null);
            target=null;
        }
    }
    J Breakpoints(J args) {
        string action=Util.Str(args,"action","list");
        if (action!="list") {
            if (Running()) throw new InvalidOperationException("Pause the Pi before changing breakpoints.");
            if (action=="clear") {
                for (int i=0;i<64;i++) {
                    if (enabled[i]) WriteSlot(i,null);
                    slots[i]=null;
                    enabled[i]=false;
                }
            } else {
                if (action!="add" && action!="enable" && action!="disable" && action!="del")
                    throw new ArgumentException("Use list, add, del, clear, enable or disable.");
                foreach (string key in args.Keys)
                    if (key!="address" && key!="action") throw new ArgumentException("Only simple PC breakpoints are supported.");
                string pc=Address(symbols.Resolve(Util.Str(args,"address")));
                int i=Array.IndexOf(slots,pc);
                if (i<0) {
                    if (action!="add") throw new ArgumentException("There is no breakpoint here.");
                    i=Array.IndexOf(slots,null);
                    if (i<0) throw new InvalidOperationException("All 64 breakpoint slots are in use.");
                }
                bool arm=action=="add" || action=="enable";
                if (arm!=enabled[i]) WriteSlot(i,arm?pc:null);
                slots[i]=action=="del"?null:pc;
                enabled[i]=arm;
            }
        }
        List<J> list=new List<J>();
        for (int i=0;i<64;i++)
            if (slots[i]!=null) list.Add(Util.Obj("address",slots[i],"enabled",enabled[i]));
        return Util.Obj("breakpoints",list.ToArray(),"run_to",target);
    }
    void Step(int count) {
        CancelTarget();
        Set("step");
        Stopwatch t=Stopwatch.StartNew();
        try {
            for (int i=0;i<count;i++) {
                q.Call("cont");
                for (;;) {
                    J state=State();
                    if (!(bool)state["running"]) {
                        if ((string)state["status"]!="debug")
                            throw new IOException("The Pi stopped with status "+state["status"]+". Inspect the registers before continuing.");
                        break;
                    }
                    if (t.ElapsedMilliseconds>5000)
                        throw new TimeoutException("The core did not complete the step. Check for a wait instruction or a halted core.");
                    Thread.Sleep(2);
                }
            }
        } finally {
            if (Running()) q.Call("stop");
            Set("normal");
        }
    }
    string Pc() { return Address(Util.Str(registers(),"pc")); }
    bool AtBreakpoint() {
        if (Array.IndexOf(enabled,true)<0) return false;
        int i=Array.IndexOf(slots,Pc());
        return i>=0 && enabled[i];
    }
    J Continue(string until) {
        CancelTarget();
        // Single step ignores the current breakpoint. Otherwise resuming
        // would immediately stop at the very same virtual address.
        if (AtBreakpoint() || (until!=null && Pc()==until)) Step(1);
        if (until!=null) {
            WriteSlot(64,until);
            target=until;
        }
        try { q.Call("cont"); }
        catch { if (!Running()) CancelTarget(); throw; }
        return Status();
    }
    J Status() {
        J s=State();
        bool paused=!(bool)s["running"];
        J result=Util.Obj("paused",paused,"status",s["status"],"run_to",target);
        if (paused) {
            string pc=Pc();
            result["pc"]=pc;
            if (symbols.Count!=0) result["pc_symbol"]=symbols.Lookup(Convert.ToUInt32(pc,16))["symbol"];
            int i=Array.IndexOf(slots,pc);
            result["breakpoint"]=i>=0 && enabled[i];
            if (target!=null && pc==target) {
                CancelTarget();
                result["reached"]=pc;
                result["run_to"]=null;
            }
        }
        return result;
    }
    J StepOver() {
        J state=registers();
        uint pc=Convert.ToUInt32(Util.Str(state,"pc"),16);
        uint cpsr=Convert.ToUInt32(Util.Str(state,"cpsr"),16);
        if ((cpsr&0x20)!=0) throw new ArgumentException("Use step in Thumb code. Step over currently supports ARM code.");
        string data=(string)reader.Inspect(false,Util.Obj("address",pc.ToString("x8"),"length",4))["data"];
        uint insn=0;
        for(int i=3;i>=0;i--) insn=(insn<<8)|Convert.ToByte(data.Substring(2*i,2),16);
        if ((insn&0x0f000000)==0x0b000000 || (insn&0xfe000000)==0xfa000000 ||
            (insn&0x0ffffff0)==0x012fff30)
            return Continue(unchecked(pc+4).ToString("x8"));
        Step(1);
        return Status();
    }
    public J Control(string name,J args) {
        switch(name) {
        case "riscos_debug_status": return Status();
        case "riscos_debug_backtrace": return Backtrace(args);
        case "riscos_debug_pause":
            if (Running()) q.Call("stop");
            CancelTarget();
            return Status();
        case "riscos_debug_breakpoint": return Breakpoints(args);
        case "riscos_debug_resume": return Running()?Status():Continue(null);
        }
        if (Running()) throw new InvalidOperationException("Pause the Pi before stepping or running to an address.");
        switch(name) {
        case "riscos_debug_step": Step(Util.Num(args,"count",1,64,1));return Status();
        case "riscos_debug_run_to": return Continue(Address(symbols.Resolve(Util.Str(args,"address"))));
        case "riscos_debug_step_out": return StepOut();
        case "riscos_debug_step_over": return StepOver();
        default: throw new ArgumentException("Unknown Pi debug tool.");
        }
    }
}
}
