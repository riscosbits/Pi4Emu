using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Text;
using System.Threading;
using J = System.Collections.Generic.Dictionary<string,object>;

namespace Pi4 {
internal sealed class Input {
    readonly Qmp q;
    public Input(Qmp machine) { q=machine; }
    public string CurrentMode() {
        return (string)q.Call("qom-get","path","/machine/soc/peripherals/fb","property","active-mode");
    }
    public string Screenshot() {
        string path=Path.Combine(Path.GetTempPath(),Guid.NewGuid().ToString("N")+".png");
        try {
            q.Call("screendump","filename",path,"format","png");
            return Convert.ToBase64String(Util.ReadSmall(path,15*1024*1024));
        } finally { if (File.Exists(path)) File.Delete(path); }
    }
    static J Event(string kind, params object[] args) {
        return Util.Obj("type",kind,"data",Util.Obj(args));
    }
    void Send(params J[] events) { q.Call("input-send-event","events",events); }
    void Code(string code, bool down) {
        Send(Event("key","down",down,"key",Util.Obj("type","qcode","data",code)));
    }
    public void Tap(string code, bool shift=false) {
        if (shift) { Code("shift",true); Thread.Sleep(65); }
        try {
            Code(code,true);
            try { Thread.Sleep(80); } finally { Code(code,false); }
        } finally {
            if (shift) { Thread.Sleep(45); Code("shift",false); }
        }
        Thread.Sleep(80);
    }
    // UK physical key positions, matching the Pi SD's keyboard layout.
    static string Character(char c, out bool shift) {
        shift=false;
        if (c>='a' && c<='z' || c>='0' && c<='9') return c.ToString();
        if (c>='A' && c<='Z') { shift=true; return Char.ToLowerInvariant(c).ToString(); }
        if (c=='\n' || c=='\r') return "ret";
        if (c=='\t') return "tab";
        if (c==' ') return "spc";
        const string normal = "1234567890-=[];'#\\,./" + "\u0060";
        const string upper = "!\"£$%^&*()_+{}:@~|<>?¬";
        string[] keys={"1","2","3","4","5","6","7","8","9","0","minus","equal","bracket_left","bracket_right",
            "semicolon","apostrophe","backslash","less","comma","dot","slash","grave_accent"};
        int n=normal.IndexOf(c);
        if (n<0) { n=upper.IndexOf(c); shift=true; }
        if (n<0) throw new ArgumentException("Unsupported UK keyboard character U+"+((int)c).ToString("X4"));
        return keys[n];
    }
    public void Type(string text, bool enter) {
        text=text.Replace("\r\n","\n");
        if (text.Length>512) throw new ArgumentException("Use HostFS to transfer text longer than 512 characters.");
        bool shift;
        foreach(char c in text) Character(c,out shift);
        foreach(char c in text) {
            string code=Character(c,out shift);
            Tap(code,shift);
        }
        if (enter) Tap("ret");
    }
    public void Key(int symbol) {
        if (symbol >= 0xffbe && symbol <= 0xffc9) { Tap("f"+(symbol-0xffbd)); return; }
        if (symbol>=32 && symbol<256) { Type(((char)symbol).ToString(),false); return; }
        Dictionary<int,string> keys=new Dictionary<int,string>{
            {0xff08,"backspace"},{0xff09,"tab"},{0xff0d,"ret"},{0xff1b,"esc"},{0xffff,"delete"},
            {0xff50,"home"},{0xff51,"left"},{0xff52,"up"},{0xff53,"right"},{0xff54,"down"},
            {0xff55,"pgup"},{0xff56,"pgdn"},{0xff57,"end"},{0xff63,"insert"},{0xff8d,"kp_enter"},
            {0xff13,"pause"},{0xff67,"menu"},{0xffe5,"caps_lock"} };
        if (!keys.ContainsKey(symbol)) throw new ArgumentException("Unsupported X11 keysym.");
        Tap(keys[symbol]);
    }
    static string Button(string name) {
        switch(name) {
            case "select": return "left";
            case "menu": return "middle";
            case "adjust": return "right";
            default: throw new ArgumentException("Use select, menu or adjust.");
        }
    }
    void Point(int x,int y,int w,int h) {
        Send(Event("abs","axis","x","value",(int)Math.Round(x*32767.0/(w-1))),
             Event("abs","axis","y","value",(int)Math.Round(y*32767.0/(h-1))));
    }
    void ButtonDown(string button,bool down) {
        Send(Event("btn","button",button,"down",down));
    }
    public void Mouse(string op,J args) {
        string[] mode=CurrentMode().Split('x');
        int w=int.Parse(mode[0]),h=int.Parse(mode[1]);
        if (w<2 || h<2) throw new InvalidOperationException("No active display.");
        bool drag=op=="riscos_drag";
        int x=Util.Num(args,drag?"x1":"x",0,w-1),y=Util.Num(args,drag?"y1":"y",0,h-1);
        int x2=drag?Util.Num(args,"x2",0,w-1):x, y2=drag?Util.Num(args,"y2",0,h-1):y;
        string button=Button(Util.Str(args,"button","select"));
        int count=Util.Num(args,"count",1,10,1);
        if (op=="riscos_scroll") {
            int steps=Util.Num(args,"steps",-64,64);
            count=Math.Abs(steps); button=steps>0?"wheel-up":"wheel-down";
        }
        Point(x,y,w,h);
        Thread.Sleep(100);
        if (op=="riscos_mouse_move") return;
        for (int n=0;n<count;n++) {
            ButtonDown(button,true);
            try {
                if (drag) {
                    Thread.Sleep(130);
                    int ticks=Math.Min(64,Math.Max(10,Math.Max(Math.Abs(x2-x),Math.Abs(y2-y))/12));
                    for (int i=1;i<=ticks;i++) {
                        Point(x+(x2-x)*i/ticks,y+(y2-y)*i/ticks,w,h);
                        Thread.Sleep(17);
                    }
                }
                Thread.Sleep(op=="riscos_scroll"?20:75);
            } finally { ButtonDown(button,false); }
            Thread.Sleep(65);
        }
    }
}
}
