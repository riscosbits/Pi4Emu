using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Pipes;
using System.Security.AccessControl;
using System.Security.Principal;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using J = System.Collections.Generic.Dictionary<string,object>;

namespace Pi4 {
internal sealed class Bridge : IDisposable {
    const string Door="/machine/soc/peripherals/vmchannel";
    readonly Qmp q;
    readonly Input input;
    readonly ArmDebug arm;
    readonly Execution execution;
    readonly Share files;
    readonly Settings options;
    readonly string title;
    readonly bool hostBoot;
    readonly object clientLock=new object(), operation=new object();
    NamedPipeServerStream current;
    volatile bool stopped;
    readonly Action<string> notify;
    public Bridge(Qmp emulator,Profile profile,Settings settings,Action<string> log,bool listen=true) {
        if (!settings.Bridge) throw new InvalidOperationException("Control Bridge is disabled.");
        q=emulator; options=settings; title=profile.Title; hostBoot=profile.HostBoot;
        input=new Input(q);
        arm=new ArmDebug(q,settings.Memory);
        execution=new Execution(q,Registers,arm,Door);
        files=new Share(profile.Share);
        notify=log;
        // A private stdio session never opens the interactive desktop's pipe.
        if (!listen) return;
        current=Listen();
        Thread thread=new Thread(Serve);
        thread.IsBackground=true;
        thread.Start();
    }
    static NamedPipeServerStream Listen() {
        PipeSecurity rights=new PipeSecurity();
        SecurityIdentifier user=WindowsIdentity.GetCurrent().User;
        rights.SetAccessRuleProtection(true,false);
        rights.SetOwner(user);
        foreach(WellKnownSidType denied in new[]{WellKnownSidType.NetworkSid,WellKnownSidType.AnonymousSid})
            rights.AddAccessRule(new PipeAccessRule(new SecurityIdentifier(denied,null),
                PipeAccessRights.FullControl,AccessControlType.Deny));
        rights.AddAccessRule(new PipeAccessRule(user,PipeAccessRights.FullControl,AccessControlType.Allow));
        return new NamedPipeServerStream(Util.PipeName,PipeDirection.InOut,1,PipeTransmissionMode.Byte,
            PipeOptions.Asynchronous,65536,65536,rights);
    }
    void Serve() {
        while (!stopped) {
            try {
                NamedPipeServerStream pipe=current;
                using (pipe) {
                    pipe.WaitForConnection();
                    string line;
                    using (Timer deadline=new Timer(delegate(object unused){pipe.Dispose();},null,10000,Timeout.Infinite)) {
                        StreamReader r=new StreamReader(pipe,Util.Utf8,false,8192,true);
                        line=Util.ReadLine(r,Util.MaxRequest);
                    }
                    string reply;
                    try {
                        J request=Util.Parse(line);
                        string name=Util.Str(request,"name");
                        J args=Util.Get(request,"arguments") as J ?? new J();
                        object result=Call(name,args);
                        reply=Util.Encode(Util.Obj("result",result));
                    } catch (Exception e) { reply=Util.Encode(Util.Obj("error",e.Message)); }
                    using (Timer deadline=new Timer(delegate(object unused){pipe.Dispose();},null,15000,Timeout.Infinite))
                    using (StreamWriter w=new StreamWriter(pipe,Util.Utf8,32768,true)) { w.WriteLine(reply); }
                }
            } catch (Exception e) {
                if (!stopped && !(e is IOException)) notify("Control Bridge client disconnected. " + e.Message);
            }
            lock (clientLock) {
                if (stopped) return;
                try { current=Listen(); } catch (Exception e) { notify("Control Bridge closed. "+e.Message); return; }
            }
        }
    }
    public void Dispose() {
        lock (clientLock) { stopped=true; if (current!=null) current.Dispose(); }
    }
    public bool Ready { get { return Channel()=="ready"; } }
    string Channel() { return (string)q.Call("qom-get","path",Door,"property","pi-result"); }
    void Submit(string command) {
        q.Call("qom-set","path",Door,"property","pi-command","value",command);
    }
    bool Running() { return (bool)((J)q.Call("query-status"))["running"]; }
    static string State(string s) { return s.StartsWith("done:",StringComparison.Ordinal)?"finished":s; }
    public static string ReadState(Qmp machine) {
        return State((string)machine.Call("qom-get","path",Door,"property","pi-result"));
    }
    public string Connect() {
        lock (operation) {
            if (!Running()) throw new InvalidOperationException("Resume RISC OS before connecting.");
            if (Channel()!="offline") return "PiControl is already loaded.";
            string guest;
            string path=files.PrepareModule(out guest);
            using (FileStream guard=new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.Read)) {
                input.Tap("f12");
                Thread.Sleep(850);
                input.Type("rmload "+guest.ToLowerInvariant(),true);
                for (int i=0;i<45;i++) {
                    Thread.Sleep(100);
                    if (Channel()=="ready") {
                        Thread.Sleep(300);
                        input.Tap("ret");
                        Thread.Sleep(400);
                        notify("Control Bridge connected. PiControl is ready.");
                        return "PiControl loaded for this session.";
                    }
                }
            }
            throw new InvalidOperationException("PiControl did not answer. Return to the desktop and double-click "+guest+".");
        }
    }
    public string Install() {
        lock (operation) {
            string destination=(hostBoot?"<Boot$Dir>":"SDFS::0.$.!Boot")+".Choices.Boot.PreDesk.ZPi4Ctl";
            const string marker="PiControl-already-present";
            string guest;
            using (FileStream guard=new FileStream(files.PrepareModule(out guest),FileMode.Open,FileAccess.Read,FileShare.Read)) {
                J copy=Run("IfThere "+destination+" Then Echo "+marker+
                    " Else Copy "+guest+" "+destination+" ~C~D~F~Q~P~R~V",20);
                if ((int)copy["return_code"]!=0) throw new IOException((string)copy["output"]);
                if (((string)copy["output"]).Contains(marker))
                    return "ZPi4Ctl already exists in PreDesk. The existing file was left unchanged.";
                J verify=Run("Info "+destination,10);
                if ((int)verify["return_code"]!=0 || !((string)verify["output"]).Contains("ZPi4Ctl"))
                    throw new IOException("Unable to verify ZPi4Ctl in the boot folder.");
            }
            return "PiControl saved in PreDesk. It will connect automatically when the bridge is enabled.";
        }
    }
    J Run(string command,int seconds) {
        if (!Regex.IsMatch(command,@"\A[ -~]{1,1023}\z") || String.IsNullOrWhiteSpace(command))
            throw new ArgumentException("Enter one printable ASCII command of up to 1,023 characters.");
        if (!Running()) throw new InvalidOperationException("The guest is paused.");
        string state=Channel();
        if (state=="offline") throw new InvalidOperationException("At the RISC OS desktop, choose Connect in Pi 4 or run Pi4Control connect.");
        if (State(state)=="finished") throw new InvalidOperationException("Collect the previous timed-out result with pi4_result before running another command.");
        Submit(command);
        Stopwatch clock=Stopwatch.StartNew();
        while (!stopped) {
            Thread.Sleep(45);
            state=Channel();
            if (State(state)=="finished") return Collect(state);
            if (state=="offline" || state=="ready") throw new IOException("PiControl restarted before the command completed.");
            if (clock.Elapsed.TotalSeconds>=seconds) {
                if (state=="queued") {
                    try { Submit(""); } catch (InvalidOperationException) {}
                }
                throw new TimeoutException("No reply in time. Check pi4_status and use pi4_result to collect any late result before retrying.");
            }
        }
        throw new IOException("The emulator closed.");
    }
    J Collect(string state) {
        if (State(state)!="finished") throw new InvalidOperationException("No result available. Bridge state is "+State(state)+".");
        string[] parts=state.Split(':');
        string text=Encoding.GetEncoding(28591).GetString(Convert.FromBase64String(parts[3]));
        string[] notes=parts[2]=="1"?new[]{"Output truncated at 256 KiB."}:new string[0];
        Submit("");
        return Util.Obj("return_code",Int32.Parse(parts[1]),"output",text.Replace("\n\r","\n").Replace("\r\n","\n").Replace('\r','\n'),"notices",notes);
    }
    J Registers() {
        string dump=(string)q.Call("human-monitor-command","command-line","info registers","cpu-index",0);
        J regs=Util.Obj("paused",!Running());
        foreach (Match m in Regex.Matches(dump,@"\bR(\d{2})=([a-fA-F0-9]{8})\b")) {
            int n=Int32.Parse(m.Groups[1].Value);
            regs["r"+n]=m.Groups[2].Value;
            if (n==15) regs["pc"]=m.Groups[2].Value;
        }
        Match psr=Regex.Match(dump,@"PSR=([a-fA-F0-9]+)\s+(\S+)\s+(\S+)");
        if (psr.Success) {regs["cpsr"]=psr.Groups[1].Value;regs["flags"]=psr.Groups[2].Value;regs["mode"]=psr.Groups[3].Value;}
        if (!regs.ContainsKey("pc")) regs["registers"]=dump.Trim();
        return regs;
    }
    public object Call(string name,J args) {
        lock (operation) {
            switch (name) {
            case "pi4_status":
                return Util.Obj("pid",q.Pid,"rom",title,"ram_gb",options.Memory,"display",input.CurrentMode(),
                    "session",current==null?"lab":"desktop",
                    "refresh_hz",options.Refresh,"running",Running(),"control",State(Channel()),"hostnet_sockets",options.Network);
            case "pi4_connect": return Connect();
            case "pi4_result": return Collect(Channel());
            case "riscos_run":
                return Run(Util.Str(args,"command"),Util.Num(args,"timeout_s",1,120,30));
            case "riscos_list": return files.List(Util.Str(args,"path","."));
            case "riscos_read_file": return files.Read(Util.Str(args,"path"),Util.Flag(args,"base64",false));
            case "riscos_write_file": return files.Write(args);
            case "riscos_screenshot": return input.Screenshot();
            case "riscos_debug_registers": return Registers();
            case "riscos_debug_symbols": return execution.SymbolCommand(args,files);
            case "riscos_debug_read_memory": case "riscos_debug_disassemble":
                return execution.Inspect(name=="riscos_debug_disassemble",args);
            case "riscos_debug_backtrace": case "riscos_debug_step_out":
            case "riscos_debug_status": case "riscos_debug_pause": case "riscos_debug_resume":
            case "riscos_debug_step": case "riscos_debug_run_to":
            case "riscos_debug_step_over": case "riscos_debug_breakpoint":
                J state=execution.Control(name,args);
                state["control"]=State(Channel());
                return state;
            }
            if (!Running()) throw new InvalidOperationException("Resume RISC OS before sending input.");
            switch (name) {
            case "riscos_send_key": input.Key(Util.Num(args,"keysym",0,65535)); break;
            case "riscos_send_text": input.Type(Util.Str(args,"text"),Util.Flag(args,"press_return",true)); break;
            case "riscos_click": case "riscos_drag": case "riscos_mouse_move": case "riscos_scroll":
                input.Mouse(name,args); break;
            default: throw new ArgumentException("Unknown Pi 4 tool.");
            }
            return "OK";
        }
    }
}
}
