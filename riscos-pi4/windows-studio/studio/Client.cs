using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.IO.Pipes;
using System.Security.Principal;
using System.Text;
using System.Threading;
using J = System.Collections.Generic.Dictionary<string,object>;

namespace Pi4 {
internal static class Client {
    static Lab lab;
    static object Invoke(string name, J args) {
        if (lab!=null) return lab.Invoke(name,args);
        string line=Util.Encode(Util.Obj("name",name,"arguments",args));
        if (line.Length>Util.MaxRequest) throw new ArgumentException("The request is too large.");
        using (NamedPipeClientStream pipe=new NamedPipeClientStream(".",Util.PipeName,PipeDirection.InOut,
            PipeOptions.Asynchronous,TokenImpersonationLevel.Identification)) {
            try { pipe.Connect(2500); } catch (TimeoutException) {
                throw new IOException("No available Control Bridge here. Start Pi4.exe with Control Bridge enabled, or wait for the current operation.");
            }
            using (Timer deadline=new Timer(delegate(object unused){pipe.Dispose();},null,180000,Timeout.Infinite)) {
                StreamWriter w=new StreamWriter(pipe,Util.Utf8,8192,true);
                w.WriteLine(line);
                w.Flush();
                string response=Util.ReadLine(new StreamReader(pipe,Util.Utf8,false,32768,true),Util.MaxReply);
                if (response==null) throw new IOException("The bridge closed without a reply.");
                J parsed=Util.Parse(response);
                if (parsed.ContainsKey("error")) throw new IOException(Util.Str(parsed,"error"));
                return parsed["result"];
            }
        }
    }
    static J Tool(string name,string description,params string[] fields) {
        J properties=new J();
        List<string> required=new List<string>();
        foreach(string f in fields) {
            string[] part=f.Split(':');
            string key=part[0].TrimEnd('?');
            J spec=Util.Obj("type",part[1]);
            if (key=="button") spec["enum"]=new string[]{"select","menu","adjust"};
            if (key=="timeout_s") { spec["minimum"]=1; spec["maximum"]=120; }
            properties[key]=spec;
            if (part[0]==key) required.Add(key);
        }
        return Util.Obj("name",name,"description",description,"inputSchema",
            Util.Obj("type","object","properties",properties,"required",required,"additionalProperties",false));
    }
    static J[] Tools() {
        List<J> list=new List<J> {
            Tool("pi4_status","Inspect the attached Pi 4, its ROM, configured memory, active screen, refresh setting and PiControl state."),
            Tool("pi4_connect","Load PiControl once via F12. Use only with the RISC OS desktop ready and idle. Leaves HostFS and guest input available."),
            Tool("pi4_result","Collect a completed command after a timeout."),
            Tool("riscos_run","Run one non-interactive RISC OS CLI command when PiControl is ready. Returns output, return_code and notices. Default timeout 30 seconds. No host shell.",
                "command:string","timeout_s?:integer"),
            Tool("riscos_list","List a HostFS directory. Paths use / and are relative to HostFS. Default is the root.","path?:string"),
            Tool("riscos_read_file","Read up to 1 MiB from HostFS. A unique ,xxx suffix is optional. Latin-1 text by default. Set base64 for binary data.","path:string","base64?:boolean"),
            Tool("riscos_write_file","Create or replace up to 1 MiB relative to HostFS. Latin-1 text by default. Set base64 to supply binary content encoded as Base64. Filetype defaults to fff. Use an empty string to omit it.",
                "path:string","content:string","filetype?:string","base64?:boolean"),
            Tool("riscos_screenshot","Capture a PNG of this Pi's RISC OS framebuffer, in guest pixels."),
            Tool("riscos_send_text","Type up to 512 UK keyboard characters. Return is pressed by default.","text:string","press_return?:boolean"),
            Tool("riscos_send_key","Tap an X11 keysym such as Return 65293, Escape 65307 or F12 65481.","keysym:integer"),
            Tool("riscos_click","Click at guest pixels from top left. Default is one Select click.","x:integer","y:integer","button?:string","count?:integer"),
            Tool("riscos_mouse_move","Move to a guest pixel measured from the top left.","x:integer","y:integer"),
            Tool("riscos_drag","Drag between two guest pixels. Default button is Select.","x1:integer","y1:integer","x2:integer","y2:integer","button?:string"),
            Tool("riscos_scroll","Scroll at a guest pixel. Positive steps move up, negative steps down, up to 64.","x:integer","y:integer","steps:integer"),
            Tool("riscos_debug_status","Check whether the Pi is paused. Includes core 0 PC when paused and an outstanding run-to target."),
            Tool("riscos_debug_step","Step 1 to 64 instructions of the paused main ARM core and pause again.","count?:integer"),
            Tool("riscos_debug_step_over","Step one paused ARM instruction. On BL or BLX run to the following instruction. Poll debug status."),
            Tool("riscos_debug_step_out","From pause, run to a likely return address from the APCS frame or R14. Poll debug status."),
            Tool("riscos_debug_backtrace","Walk up to 64 APCS frame pointers. Check truncated. Assembler and optimised code may omit frames.","depth?:integer"),
            Tool("riscos_debug_symbols","Load a text map relative to HostFS, clear, lookup a hex address or find a name. Use @name for breakpoints and memory.","action:string","path?:string","name?:string","address?:string"),
            Tool("riscos_debug_run_to","Run from pause to a one-shot virtual hex PC on core 0. Poll debug status. Pause cancels the target.","address:string"),
            Tool("riscos_debug_breakpoint","Manage up to 64 plain virtual PC breakpoints. Use list, add, del, enable, disable or clear. Pause before changes. Addresses are hex.","action:string","address?:string"),
            Tool("riscos_debug_registers","Read the main emulated ARM core's registers and flags."),
            Tool("riscos_debug_read_memory","Inspect 1 to 4096 bytes of Pi RAM at a hexadecimal address, virtual by default. Briefly pauses a running guest. Device registers are excluded.",
                "address:string","length?:integer","physical?:boolean"),
            Tool("riscos_debug_disassemble","Disassemble up to 256 guest instructions at an ARM address in hex, in the main core's current instruction set. Briefly pauses a running guest.",
                "address:string","count?:integer","physical?:boolean"),
            Tool("riscos_debug_pause","Pause the entire Pi until riscos_debug_resume."),
            Tool("riscos_debug_resume","Resume a paused Pi.")
        };
        if (lab!=null) {
            foreach (J tool in list)
                if ((string)tool["name"]=="pi4_connect")
                    tool["description"]="Start a private RISC OS 5.31 guest on a clean SD copy and wait for PiControl. May take 100 seconds. Repeated calls show status.";
            list.Add(Tool("pi4_lab_stop","Stop only this private Pi and discard its temporary SD. HostFS output is retained. Use pi4_connect to start fresh."));
        }
        return list.ToArray();
    }
    static J Reply(object id,object value) { return Util.Obj("jsonrpc","2.0","id",id,"result",value); }
    static J Error(object id,int code,string message) {
        return Util.Obj("jsonrpc","2.0","id",id,"error",Util.Obj("code",code,"message",message));
    }
    static J Content(string s,bool error) {
        return Util.Obj("content",new[]{Util.Obj("type","text","text",s)},"isError",error);
    }
    static J Request(J req) {
        object id=Util.Get(req,"id");
        if (Util.Str(req,"jsonrpc","")!="2.0" || !(Util.Get(req,"method") is string))
            return Error(id,-32600,"Invalid JSON-RPC request.");
        string method=Util.Str(req,"method");
        if (!req.ContainsKey("id")) return null;
        J p=Util.Get(req,"params") as J ?? new J();
        switch(method) {
        case "initialize":
            string protocol=Util.Str(p,"protocolVersion","");
            if (protocol!="2024-11-05" && protocol!="2025-03-26") protocol="2025-06-18";
            return Reply(id,Util.Obj("protocolVersion",protocol,
                "capabilities",Util.Obj("tools",Util.Obj("listChanged",false)),
                "serverInfo",Util.Obj("name",lab==null?"riscos-pi4":"riscos-pi4-lab","version","1.0")));
        case "ping": return Reply(id,new J());
        case "tools/list": return Reply(id,Util.Obj("tools",Tools()));
        case "tools/call":
            string name=Util.Str(p,"name","");
            if (!Array.Exists(Tools(),t=>(string)t["name"]==name)) return Error(id,-32602,"Unknown Pi 4 tool.");
            try {
                object result=Invoke(name,Util.Get(p,"arguments") as J ?? new J());
                if (name=="riscos_screenshot")
                    return Reply(id,Util.Obj("content",new[]{Util.Obj("type","image","mimeType","image/png","data",result)}));
                return Reply(id,Content(result as string ?? Util.Encode(result),false));
            } catch (Exception e) { return Reply(id,Content(e.Message,true)); }
        default: return Error(id,-32601,"Method not found.");
        }
    }
    static void Mcp() {
        using (StreamReader input=new StreamReader(Console.OpenStandardInput(),Util.Utf8,false,8192))
        using (StreamWriter output=new StreamWriter(Console.OpenStandardOutput(),Util.Utf8,32768)) {
            string line;
            while ((line=Util.ReadLine(input,Util.MaxRequest))!=null) {
                J response;
                try { response=Request(Util.Parse(line)); }
                catch (Exception e) { response=Error(null,-32700,e.Message); }
                if (response==null) continue;
                output.WriteLine(Util.Encode(response));
                output.Flush();
            }
        }
    }
    static int Int(string s) {
        return s.StartsWith("0x",StringComparison.OrdinalIgnoreCase)?Convert.ToInt32(s.Substring(2),16):Int32.Parse(s,CultureInfo.InvariantCulture);
    }
    static string Arg(string[] a,int i) {
        if (a.Length<=i) throw new ArgumentException("Missing argument. Run Pi4Control help.");
        return a[i];
    }
    static void Help() {
        Console.WriteLine(@"Pi 4 Control Bridge
  Pi4Control status | connect | result | regs | pause | resume
  Pi4Control run ""Echo Hello""
  Pi4Control list [folder] | read path | write path [fff] < text.txt
  Pi4Control put local_file HostFS_path [type] | get HostFS_path new_local_file
  Pi4Control screenshot new.png
  Pi4Control key 0xFF0D | text ""Hello"" | type ""Hello without Return""
  Pi4Control move x y | click x y [select|menu|adjust] [count]
  Pi4Control drag x1 y1 x2 y2 [select|menu|adjust] | scroll x y steps
  Pi4Control memory hex_address [bytes] | disasm hex_address [count]
  Pi4Control debug | step [count] | over | out | until hex_address
  Pi4Control stack [depth] | symbols load HostFS_path | symbols clear
  Pi4Control symbols find name | symbols lookup hex_address
  Pi4Control break list | clear | add | del | enable | disable [hex_address]
  Pi4Control call tool_name [JSON_arguments] | tools | mcp
  Pi4Control lab [2|4] run ""Time"" ""Pi4Memory""
  Pi4Control lab [2|4] mcp
Lab uses a fresh 5.31 SD copy, its own HostFS and no host sockets.
Use pi4_connect in lab MCP to boot it. pi4_lab_stop discards that SD.
Connect only at an idle RISC OS desktop. HostFS paths use / separators.");
    }
    public static int Main(string[] a) {
        try {
            string op=a.Length==0?"help":a[0].ToLowerInvariant();
            if (op=="mcp") { Mcp(); return 0; }
            if (op=="lab") {
                int i=1,ram=2;
                if (a.Length>i && (a[i]=="2" || a[i]=="4")) ram=Int(a[i++]);
                string action=Arg(a,i++).ToLowerInvariant();
                using (lab=new Lab(ram)) {
                    if (action=="mcp" && i==a.Length) { Mcp(); return 0; }
                    Console.OutputEncoding=new UTF8Encoding(false);
                    if (action=="run") return lab.Run(a,i);
                    if (action=="tools") { Console.WriteLine(Util.Encode(Tools()));return 0; }
                    throw new ArgumentException("Use lab [2|4] run, lab tools or lab [2|4] mcp.");
                }
            }
            Console.OutputEncoding=new UTF8Encoding(false);
            string name="";
            J args=new J();
            switch(op) {
            case "help": case "--help": case "/?": Help(); return 0;
            case "tools": Console.WriteLine(Util.Encode(Tools())); return 0;
            case "status": case "connect": case "result": name="pi4_"+op; break;
            case "regs": name="riscos_debug_registers"; break;
            case "debug": name="riscos_debug_status"; break;
            case "step": name="riscos_debug_step"; if (a.Length>1) args["count"]=Int(a[1]); break;
            case "over": name="riscos_debug_step_over"; break;
            case "out": name="riscos_debug_step_out";break;
            case "stack": name="riscos_debug_backtrace";if(a.Length>1) args["depth"]=Int(a[1]);break;
            case "symbols":
                name="riscos_debug_symbols";
                string mapAction=Arg(a,1);
                args["action"]=mapAction;
                if (mapAction!="clear") args[mapAction=="load"?"path":mapAction=="find"?"name":"address"]=Arg(a,2);
                break;
            case "until": name="riscos_debug_run_to"; args["address"]=Arg(a,1); break;
            case "break": name="riscos_debug_breakpoint";args["action"]=Arg(a,1);
                if (a.Length>2) args["address"]=Arg(a,2);break;
            case "memory": case "disasm":
                name=op=="memory"?"riscos_debug_read_memory":"riscos_debug_disassemble";
                args["address"]=Arg(a,1);
                if (a.Length>2) args[op=="memory"?"length":"count"]=Int(a[2]);
                break;
            case "pause": case "resume": name="riscos_debug_"+op; break;
            case "run": name="riscos_run";args["command"]=String.Join(" ",a,1,a.Length-1);break;
            case "list": name="riscos_list";args["path"]=a.Length>1?a[1]:".";break;
            case "read": name="riscos_read_file";args["path"]=Arg(a,1);break;
            case "put":
                name="riscos_write_file";
                args=Util.Obj("path",Arg(a,2),"filetype",a.Length>3?a[3]:"","base64",true,
                    "content",Convert.ToBase64String(Util.ReadSmall(Arg(a,1),1024*1024)));
                break;
            case "get":
                string destination=Path.GetFullPath(Arg(a,2));
                string bytes=(string)Invoke("riscos_read_file",Util.Obj("path",Arg(a,1),"base64",true));
                Util.Atomic(destination,Convert.FromBase64String(bytes),false);
                Console.WriteLine(destination);return 0;
            case "write":
                name="riscos_write_file";args["path"]=Arg(a,1);args["filetype"]=a.Length>2?a[2]:"fff";
                using (StreamReader r=new StreamReader(Console.OpenStandardInput(),Util.Utf8,true)) {
                    char[] chars=new char[1048577];
                    int n=r.ReadBlock(chars,0,chars.Length);
                    if (n==chars.Length) throw new IOException("Input exceeds 1 MiB.");
                    args["content"]=new string(chars,0,n);
                } break;
            case "screenshot":
                string target=Path.GetFullPath(Arg(a,1));
                if (!target.EndsWith(".png",StringComparison.OrdinalIgnoreCase)) throw new ArgumentException("Use a .png filename.");
                Util.Atomic(target,Convert.FromBase64String((string)Invoke("riscos_screenshot",args)),false);
                Console.WriteLine(target);return 0;
            case "key": name="riscos_send_key";args["keysym"]=Int(Arg(a,1));break;
            case "text": case "type":
                name="riscos_send_text";args["text"]=Arg(a,1);args["press_return"]=op=="text";break;
            case "move": case "click": case "scroll":
                name=op=="move"?"riscos_mouse_move":"riscos_"+op;
                args["x"]=Int(Arg(a,1));args["y"]=Int(Arg(a,2));
                if (op=="scroll") args["steps"]=Int(Arg(a,3));
                if (op=="click" && a.Length>3) args["button"]=a[3];
                if (op=="click" && a.Length>4) args["count"]=Int(a[4]);
                break;
            case "drag":
                name="riscos_drag";args=Util.Obj("x1",Int(Arg(a,1)),"y1",Int(Arg(a,2)),"x2",Int(Arg(a,3)),"y2",Int(Arg(a,4)));
                if (a.Length>5) args["button"]=a[5];break;
            case "call": name=Arg(a,1);if (a.Length>2) args=Util.Parse(a[2]);break;
            default: Help();return 2;
            }
            object answer=Invoke(name,args);
            if (op=="run" || op=="result") {
                J outcome=(J)answer;
                Console.Write(outcome["output"]);
                foreach (object note in (System.Collections.IEnumerable)outcome["notices"]) Console.Error.WriteLine(note);
                return (int)outcome["return_code"];
            }
            if (op=="read") Console.Write(answer);
            else Console.WriteLine(answer as string ?? Util.Encode(answer));
            return 0;
        } catch (Exception e) { Console.Error.WriteLine(e.Message);return 2; }
    }
}
}
