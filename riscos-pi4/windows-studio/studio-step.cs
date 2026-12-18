// Diskless integration check. No control pipe and no guest SD or files.
using System;
using System.Collections.Generic;
using System.IO;
using System.Text.RegularExpressions;
using System.Threading;
using Pi4;
using J=System.Collections.Generic.Dictionary<string,object>;
class StepCheck {
    public static void Main(string[] args) {
        string rom=Path.Combine(Path.GetTempPath(),"arm-step-"+Guid.NewGuid().ToString("N")+".bin");
        try {
            using(BinaryWriter w=new BinaryWriter(File.Open(rom,FileMode.CreateNew,FileAccess.Write))) {
                // mov r0,0 ; bl add1 ; add r0,2 ; b 80004 ; add1: add r0,1 ; bx lr
                foreach (uint x in new uint[]{0xe3a00000,0xeb000001,0xe2800002,0xeafffffc,0xe2800001,0xe12fff1e})
                    w.Write(x);
            }
            var a=Machine.BaseArgs(2,false);
            a.AddRange(new[]{"-display","none","-audiodev","none,id=snd0","-global","vmchannel.control=on",
                "-bios",rom,"-device","loader,addr=0x80000,cpu-num=0","-S",
                "-device","loader,addr=0x90000,data=0xeafffffde320f003,data-len=8"});
            for(int i=1;i<=3;i++) a.AddRange(new[]{"-device","loader,addr=0x90000,cpu-num="+i});
            using(Qmp q=new Qmp(Path.GetFullPath(args[0]),a,false,null)) {
                Func<J> regs=delegate {
                    string dump=(string)q.Call("human-monitor-command","command-line","info registers","cpu-index",0);
                    J values=Util.Obj("pc",Regex.Match(dump,@"R15=(\w+)").Groups[1].Value,
                        "cpsr",Regex.Match(dump,@"PSR=(\w+)").Groups[1].Value);
                    foreach(Match m in Regex.Matches(dump,@"R(\d\d)=(\w+)"))
                        values["r"+Int32.Parse(m.Groups[1].Value)]=m.Groups[2].Value;
                    return values;
                };
                Execution d=new Execution(q,regs,new ArmDebug(q,2),"/machine/soc/peripherals/vmchannel");
                Action<string,int,int,object[]> hit=(name,pc,r0,parameters)=>{
                    J state=d.Control("riscos_debug_"+name,Util.Obj(parameters));
                    for(int n=0;n<500 && !Util.Flag(state,"paused",false);n++) {
                        Thread.Sleep(5);
                        state=d.Control("riscos_debug_status",new J());
                    }
                    J info=regs();
                    Console.WriteLine(name+"  "+info["pc"]+"  "+info["r0"]);
                    if (!(bool)state["paused"] || Convert.ToInt32((string)info["pc"],16)!=pc ||
                        (r0>=0 && Convert.ToInt32((string)info["r0"],16)!=r0)) throw new Exception(name);
                };
                var empty=new object[0];
                hit("status",0x80000,-1,empty);
                hit("step",0x80004,0,empty);
                hit("step_over",0x80008,1,empty);
                hit("step",0x80004,3,new object[]{"count",2});
                hit("run_to",0x80010,3,new object[]{"address","&80010"});
                J stack=d.Control("riscos_debug_backtrace",new J());
                if (!(bool)stack["truncated"] || ((J[])stack["frames"]).Length!=1) throw new Exception("Unexpected APCS frame.");
                hit("step_out",0x80008,4,empty);
                d.Control("riscos_debug_breakpoint",Util.Obj("action","add","address","80008"));
                hit("resume",0x80008,7,empty);
                d.Control("riscos_debug_breakpoint",Util.Obj("action","disable","address","80008"));
                hit("run_to",0x80004,9,new object[]{"address","0x80004"});
                d.Control("riscos_debug_breakpoint",Util.Obj("action","clear"));
            }
        } finally {if(File.Exists(rom)) File.Delete(rom);}
    }
}
