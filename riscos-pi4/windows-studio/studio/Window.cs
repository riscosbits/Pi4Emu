using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;
using J=System.Collections.Generic.Dictionary<string,object>;

namespace Pi4 {
internal sealed class Window : PanelForm {
    readonly Panel[] pages=new Panel[4];
    readonly Button[] nav=new Button[4];
    readonly List<Control> idleOnly=new List<Control>();
    readonly List<Control> debugButtons=new List<Control>();
    readonly Color selected=Color.FromArgb(41,70,89);
    const string LogName="Pi4-last.log";
    ComboBox rom,boot,memory,mode,refresh,order,dnsMode;
    readonly Profile hostProfile=Profile.HostProfile();
    string sdBase,hostBase;
    bool changingBoot;
    TextBox dnsAddress;
    Label dnsNote,dnsDetected;
    CheckBox sound,network,control,relative,redraw,fileRam;
    Label state,summary,driveInfo,bridgeInfo,capacity,baseLabel;
    string baseImage;
    string shownProfile;
    readonly Dictionary<string,Settings> choices=new Dictionary<string,Settings>();
    TextBox console,command;
    Button launch,save,connect,install,run;
    bool busy,running,executing;
    string startupWarning;
    string[] lastCommands=new string[32];
    int nextCommand,recall;
    Bridge bridge;
    Qmp guest;
    UsbDrives usb;
    CheckBox sticks;
    Label usbInfo;
    const string UsbHelp="Removable FAT32 sticks connect read/write. Changes affect the real stick. Choose Dismount in RISC OS and wait for Windows to finish ejecting.";
    NotifyIcon usbNotice;
    void UsbNotice(string message) {
        if(IsDisposed || Disposing) return;
        if(InvokeRequired) {
            try {BeginInvoke((Action<string>)UsbNotice,message);}
            catch(InvalidOperationException) {}
            return;
        }
        if(usb==null) return;
        if(usbNotice==null) usbNotice=new NotifyIcon{Icon=Icon,Text="Pi4Emu USB",Visible=true};
        usbNotice.ShowBalloonTip(5000,"Pi4Emu USB",message,ToolTipIcon.Info);
    }
    void UsbWarning(string message) {
        if(IsDisposed || Disposing) return;
        if(InvokeRequired) {
            try {BeginInvoke((Action<string>)UsbWarning,message);}
            catch(InvalidOperationException) {}
            return;
        }
        WindowState=FormWindowState.Normal;Warn(message);
    }
    protected override void WndProc(ref Message message) {
        base.WndProc(ref message);
        if (message.Msg==0x219 && usb!=null) usb.Wake(); // WM_DEVICECHANGE
    }
    void UsbStatus(string text) {
        if (IsDisposed || Disposing) return;
        if (InvokeRequired) {
            try { BeginInvoke((Action<string>)UsbStatus,text); }
            catch (InvalidOperationException) {}
            return;
        }
        if (usb==null) return;
        usbInfo.Text=text;
    }
    readonly System.Windows.Forms.Timer poll=new System.Windows.Forms.Timer{Interval=2400};
    bool checking;
    Label live;
    Profile Selected {
        get {
            Profile p=(Profile)rom.SelectedItem;
            return p!=null && p.Id=="531" && boot.SelectedIndex==1 ? hostProfile : p;
        }
    }
    public Window(bool quick,string requested=null):base(788,578,"Pi 4  ·  RISC OS") {
        Panel rail=Area(this,Navy,0,0,182,578);
        LabelAt(rail,"Pi 4",22,24,136,58,27,true).ForeColor=Color.White;
        LabelAt(rail,"RISC OS",24,80,139,24,11,true).ForeColor=Color.FromArgb(103,226,205);
        string[] tabs={"Machine","ROMs and storage","Control Bridge","Advanced"};
        for (int i=0;i<tabs.Length;i++) {
            int n=i;
            Panel page=pages[i]=Area(this,Color.White,182,0,606,500);
            LabelAt(page,tabs[i],28,15,548,48,19,true);
            Button b=nav[i]=ActionAt(rail,tabs[i],8,142+i*50,166,delegate {Navigate(n);});
            b.Height=43;
            b.BackColor=Navy;b.ForeColor=Color.White;
            b.FlatAppearance.BorderSize=0;b.FlatAppearance.MouseOverBackColor=selected;
            b.TextAlign=ContentAlignment.MiddleLeft;b.Padding=new Padding(8,0,0,0);
            b.AccessibleName=tabs[i];
        }
        Area(rail,selected,20,361,142,1);
        live=LabelAt(rail,"",22,373,155,84,9.5F,true);
        live.ForeColor=Color.FromArgb(133,244,220);
        live.AutoEllipsis=true;
        Button guide=ActionAt(rail,"Open user guide",19,470,145,delegate {
            string html=Util.Here("Pi4-Studio.html");
            OpenLocal(File.Exists(html)?html:Util.Here("Pi4-Studio.md"));
        });
        guide.BackColor=Navy;guide.ForeColor=Color.White;
        guide.FlatAppearance.BorderColor=selected;
        guide.FlatAppearance.MouseOverBackColor=selected;
        poll.Tick+=delegate {RefreshSession();};
        Activated+=delegate {RefreshSession();};
        Disposed+=delegate {poll.Dispose();};
        LabelAt(rail,"WINDOWS  ·  x64",22,522,150,30,9,true).ForeColor=Color.FromArgb(173,194,205);
        Panel footer=Area(this,Pale,182,500,606,78);
        state=LabelAt(footer,"Ready",28,6,297,66,9.5F,true);
        save=ActionAt(footer,"Save",332,20,94,delegate { SaveSettings(); });
        launch=ActionAt(footer,"Start Pi 4",437,20,140,delegate { StartPi(); },true);
        MachinePage();
        StoragePage();
        ControlPage();
        AdvancedPage();
        Settings s;
        try { s=Settings.Load(); }
        catch(Exception ex) { s=new Settings();startupWarning="Could not read settings. Defaults are shown.\n"+ex.Message; }
        sdBase=s.BaseImage;
        SelectBase(sdBase);
        choices[s.Profile]=s;
        bool host=requested=="hostfs";
        if (requested==null) {
            try { host=Settings.LastWasHost(); }
            catch (Exception e) { startupWarning="Check the boot drive before starting. "+e.Message; }
        }
        if (host && !File.Exists(hostProfile.Card)) {
            startupWarning="The HostFS boot card is missing. Check the boot drive before starting.";
            host=false;
            requested="531";
        }
        if (host) boot.SelectedIndex=1;
        LoadRom(host?"531":requested??s.Profile);
        Navigate(0);
        UpdateState();
        FormClosing+=delegate(object sender,FormClosingEventArgs e){
            if ((busy||running) && e.CloseReason==CloseReason.UserClosing) {
                e.Cancel=true;
                if (running) {WindowState=FormWindowState.Minimized;SetState("Shut down RISC OS, then close its window.");}
                else SetState("Please wait for the current operation.");
            }
        };
        Shown+=delegate {
            if (startupWarning!=null) Warn(startupWarning);
            else if (quick) StartPi();
            else if (Profile.Portable && !File.Exists(Profile.BasePath(ReadForm())))
                SetState("Choose Start Pi 4 to download or locate the SD image.");
        };
        ResumeLayout(true);
    }
    void Navigate(int index) {
        for (int i=0;i<pages.Length;i++) {
            pages[i].Visible=i==index;
            nav[i].BackColor=i==index?selected:Navy;
            nav[i].ForeColor=i==index?Color.FromArgb(133,244,220):Color.White;
        }
        if (index==3) Capacity();
    }
    void MachinePage() {
        Panel p=pages[0];
        Note(p,"Choose a ROM and boot drive. Save or Start Pi 4 remembers your selection.",28,60,550,30);
        LabelAt(p,"RISC OS ROM",28,106,340,24,10,true);
        LabelAt(p,"Boot from",391,106,185,24,10,true);
        rom=Choices(p,28,135,345);
        rom.DropDownWidth=548;
        boot=Choices(p,391,135,185,"SDFS","HostFS");
        boot.AccessibleName="Boot from";
        boot.SelectedIndexChanged+=delegate { if (!changingBoot) Describe(); };
        rom.SelectedIndexChanged+=delegate {
            Profile pRom=(Profile)rom.SelectedItem;
            changingBoot=true;
            boot.Enabled=pRom!=null && pRom.Id=="531" && File.Exists(hostProfile.Card);
            if (!boot.Enabled) boot.SelectedIndex=0;
            changingBoot=false;
            Describe();
        };
        LabelAt(p,"Memory",28,181,260,25,10,true);
        LabelAt(p,"Guest refresh rate",310,181,260,25,10,true);
        memory=Choices(p,28,210,265);
        refresh=Choices(p,310,210,266,"60 Hz","30 Hz");
        LabelAt(p,"Native monitor size",28,256,260,24,10,true);
        LabelAt(p,"Colour order",310,256,260,24,10,true);
        mode=Choices(p,28,285,265,"RISC OS default");
        for (int i=1;i<Settings.Sizes.Length;i++) mode.Items.Add(Settings.Sizes[i].Replace("x"," × "));
        order=Choices(p,310,285,266,"Automatic","Normal","Swap red and blue");
        LabelAt(p,"DNS server",28,332,265,25,10,true);
        LabelAt(p,"IPv4 address",310,332,266,25,10,true);
        dnsMode=Choices(p,28,362,265,"Automatic (Windows)","Manual IPv4","Use SD card");
        dnsAddress=Place(p,new TextBox{MaxLength=15},310,362,266,29);
        dnsDetected=LabelAt(p,"",310,362,266,27,10,true);
        dnsDetected.BackColor=Pale;
        dnsDetected.Padding=new Padding(5,0,0,0);
        dnsAddress.AccessibleName="DNS server IPv4 address";
        dnsMode.AccessibleName="DNS server mode";
        dnsNote=Note(p,"",28,394,548,43);
        sound=Option(p,"Sound",28,446,120);
        network=Option(p,"HostNet sockets",154,446,179);
        dnsMode.SelectedIndexChanged+=delegate { RefreshDns(); };
        network.CheckedChanged+=delegate { RefreshDns(); };
        control=Option(p,"Enable Control Bridge",340,446,240);
        control.CheckedChanged+=delegate { UpdateState(); };
        idleOnly.Add(p);
    }
    void RefreshDns() {
        bool manual=dnsMode.SelectedIndex==1;
        dnsMode.Enabled=network.Checked;
        dnsAddress.Enabled=network.Checked && manual;
        dnsAddress.Visible=manual;
        dnsDetected.Visible=!manual;
        dnsDetected.Text=network.Checked ? "From RISC OS" : "HostNet off";
        if (!network.Checked) dnsNote.Text="Enable HostNet sockets to use the Windows network.";
        else if (manual) dnsNote.Text="Enter the IPv4 DNS server for your network. This overrides the supplied SD’s default DNS destination only.";
        else if (dnsMode.SelectedIndex==2) dnsNote.Text="Use the resolver configured in RISC OS without forwarding it to a different address.";
        else {
            string ip=HostDns.Automatic();
            dnsDetected.Text=ip??"Using SD setting";
            dnsNote.Text=ip==null
                ? "Windows has no available IPv4 DNS server on the default route. Using the SD setting. You can choose Manual IPv4."
                : "Checked each time you start. If you set a different resolver inside RISC OS, that address takes priority.";
        }
    }
    void StoragePage() {
        Panel p=pages[1];
        Note(p,"Select a ROM on the Machine page to change the active profile.",28,60,550,30);
        summary=LabelAt(p,"",28,102,544,47,11,true);
        driveInfo=Note(p,"",28,155,546,91);driveInfo.AutoEllipsis=true;
        Button open=ActionAt(p,"Open HostFS",28,259,125,delegate {
            try { Selected.EnsureShare(); OpenLocal(Selected.Share); }
            catch (Exception ex) { Warn(ex.Message); }
        });
        open.AccessibleDescription="Open the active shared drive in File Explorer";
        idleOnly.Add(ActionAt(p,"Back up SD",161,259,124,delegate { Backup(); }));
        idleOnly.Add(ActionAt(p,"Restore SD…",293,259,122,delegate { Restore(); }));
        ActionAt(p,"Show backups",423,259,153,delegate {
            string d=Selected.BackupDir;Directory.CreateDirectory(d);OpenLocal(d);
        });
        Area(p,Pale,28,320,548,2);
        LabelAt(p,"Try another ROM",28,340,539,30,12,true);
        Note(p,"Import a trusted RISCOS.IMG or ZIP. Switch versions using the ROM list. Each import gets a separate SD and HostFS folder.",28,374,540,53);
        idleOnly.Add(ActionAt(p,"Import ROM…",28,437,158,delegate { Import(); },true));
        ActionAt(p,"Open ROM folder",200,437,176,delegate {OpenLocal(Path.GetDirectoryName(Selected.Image));});
        idleOnly.Add(ActionAt(p,"Save shortcut…",390,437,185,delegate {SaveShortcut();}));
    }
    void CopyMcp(bool lab) {
        try {
            string server=lab?"riscos_pi4_lab":"riscos_pi4";
            string args=lab?"[\"lab\", \"mcp\"]":"[\"mcp\"]";
            string config="[mcp_servers."+server+"]\r\ncommand = "+Util.Encode(Util.Here("Pi4Control.exe"))+
                "\r\nargs = "+args+"\r\ntool_timeout_sec = 180\r\n";
            Clipboard.SetText(config);
            SetState((lab?"Private lab":"Desktop")+" MCP settings copied to the clipboard");
        } catch (Exception ex) { Warn(ex.Message); }
    }
    void ControlPage() {
        Panel p=pages[2];
        bridgeInfo=Note(p,"",28,65,547,55);
        connect=ActionAt(p,"Connect",28,129,132,delegate { Command("connect"); },true);
        install=ActionAt(p,"Load at startup…",173,129,169,delegate {Command("install");});
        ContextMenuStrip choices=new ContextMenuStrip();
        choices.Items.Add("This desktop",null,delegate {CopyMcp(false);});
        choices.Items.Add("Private lab  ·  Offline, temporary SD",null,delegate {CopyMcp(true);});
        Button mcp=null;
        mcp=ActionAt(p,"Copy MCP settings…",355,129,211,delegate {choices.Show(mcp,0,mcp.Height);});
        p.Disposed+=delegate {choices.Dispose();};
        console=Place(p,new TextBox{Multiline=true,ReadOnly=true,ScrollBars=ScrollBars.Vertical,WordWrap=true,
            BackColor=Navy,ForeColor=Color.FromArgb(222,241,239),BorderStyle=BorderStyle.FixedSingle,
            Font=new Font("Consolas",10F),AccessibleName="Guest command output"},28,177,548,135);
        console.Text="Pi 4  /  RISC OS command line\r\n";
        command=Place(p,new TextBox{Font=new Font("Consolas",11F),MaxLength=1023,AccessibleName="RISC OS command"},28,328,447,28);
        command.KeyDown+=delegate(object sender,KeyEventArgs e){
            if (e.KeyCode==Keys.Return) { e.SuppressKeyPress=true;Command("run"); }
            if (e.KeyCode==Keys.Up || e.KeyCode==Keys.Down) {
                e.SuppressKeyPress=true;
                recall=Math.Max(Math.Max(0,nextCommand-lastCommands.Length),Math.Min(nextCommand,recall+(e.KeyCode==Keys.Up?-1:1)));
                command.Text=recall==nextCommand?"":lastCommands[recall%lastCommands.Length];
                command.SelectionStart=command.Text.Length;
            }
        };
        run=ActionAt(p,"Run",487,322,89,delegate {Command("run");},true);
        debugButtons.Add(ActionAt(p,"Pause",28,373,86,delegate {Command("pause");}));
        debugButtons.Add(ActionAt(p,"Step",122,373,77,delegate {Command("step");}));
        debugButtons.Add(ActionAt(p,"Registers",207,373,111,delegate {Command("registers");}));
        debugButtons.Add(ActionAt(p,"Resume",326,373,107,delegate {Command("resume");}));
        debugButtons.Add(ActionAt(p,"Late result",441,373,135,delegate {Command("result");}));
        Note(p,"For trusted programs only. Local applications running as you can capture the guest screen, send input, use HostFS and issue commands while enabled.",28,425,548,63);
    }
    void AdvancedPage() {
        Panel p=pages[3];
        relative=Option(p,"Use PC-relative CPU translation",28,61,538);
        Note(p,"Enable for compatibility if an application behaves unexpectedly.",48,89,526,24);
        redraw=Option(p,"Copy the entire framebuffer on each update",28,113,542);
        Note(p,"Enable if areas stay blank or stale when moving windows.",48,141,526,24);
        fileRam=Option(p,"Back RAM with a temporary file",28,165,542);
        Note(p,"For low Windows memory. May slow down the emulator and use up to the selected RAM size on your temporary drive.",48,193,526,44);
        idleOnly.Add(relative);idleOnly.Add(redraw);idleOnly.Add(fileRam);
        LabelAt(p,"Base SD image",28,241,174,34,11,true);
        idleOnly.Add(ActionAt(p,"Locate card.img…",211,240,179,delegate {LocateBase();}));
        idleOnly.Add(ActionAt(p,Profile.Portable?"Use default":"Use original",400,240,143,delegate {SelectBase("");}));
        baseLabel=Note(p,"",28,279,548,24);
        baseLabel.AutoEllipsis=true;
        sticks=Option(p,"Do not autoconnect USB drives",28,314,548);
        idleOnly.Add(sticks);
        usbInfo=Note(p,UsbHelp,28,350,548,40);
        usbInfo.AutoEllipsis=true;
        Area(p,Pale,28,394,548,2);
        capacity=Note(p,"",28,400,548,40);
        ActionAt(p,"Startup log",28,444,135,delegate {OpenLocal(Util.Here("State",LogName));});
        ActionAt(p,"Display log",175,444,131,delegate {OpenLocal(Util.Here("Pi4-Studio","dx11-debug.txt"));});
        ActionAt(p,"Settings folder",318,444,158,delegate {OpenLocal(Util.Here("State"));});
    }
    void Capacity() {
        capacity.Text=String.Format("Windows can commit {0:F1} GB. Allow space for the emulator and guest RAM.",Machine.Available());
    }
    void LoadRom(string id) {
        List<string> skipped=new List<string>();
        List<Profile> all=Profile.All(skipped.Add);
        rom.Items.Clear();
        rom.Items.AddRange(all.ToArray());
        int index=all.FindIndex(p=>p.Id==id);
        if (index<0) startupWarning="The requested ROM profile is unavailable. Select another ROM before starting.";
        if (skipped.Count>0) {
            string message="Unable to read these ROM profiles. Their files are unchanged.\n"+
                String.Join("\n",skipped.GetRange(0,Math.Min(4,skipped.Count)).ToArray());
            if (Visible) Warn(message);
            else startupWarning=(startupWarning==null?"":startupWarning+"\n\n")+message;
        }
        rom.SelectedIndex=Math.Max(0,index);
    }
    void Describe() {
        Profile p=Selected;
        if (p==null) return;
        if (shownProfile!=null) {
            Settings previous=ReadForm();
            previous.Profile=shownProfile=="hostfs"?"531":shownProfile;
            choices[shownProfile]=previous;
            if (shownProfile=="hostfs") hostBase=baseImage; else sdBase=baseImage;
        }
        Settings s;
        if (!choices.TryGetValue(p.Key,out s)) {
            try {
                if (p.HostBoot) {
                    s=Settings.Load(null,true);
                    hostBase=s.BaseImage;
                    if (s.Profile!=p.Id) s=Settings.Load(p.Id,true);
                } else s=Settings.Load(p.Id);
            }
            catch(Exception ex) {
                s=new Settings{Profile=p.Id};
                string message="Unable to read this ROM’s settings. Defaults are shown.\n"+ex.Message;
                if (Visible) Warn(message); else startupWarning=message;
            }
        }
        shownProfile=p.Key;
        SelectBase(p.HostBoot?hostBase:sdBase);
        memory.Items.Clear();memory.Items.Add("2 GB");memory.Items.Add("4 GB");
        if (p.Specialist) memory.Items.Add("8 GB  ·  experimental");
        SetMemory(s.Memory);
        mode.SelectedIndex=Array.IndexOf(Settings.Sizes,s.Mode);
        refresh.SelectedIndex=s.Refresh==60?0:1;
        order.SelectedIndex=Array.IndexOf(new[]{"Auto","Normal","Swap"},s.Colours);
        dnsAddress.Text=s.DnsAddress??"";
        dnsMode.SelectedIndex=Array.IndexOf(new[]{"Auto","Manual","SD"},s.DnsMode);
        sound.Checked=s.Sound;network.Checked=s.Network;control.Checked=s.Bridge;
        RefreshDns();
        redraw.Checked=s.FullCopy;relative.Checked=s.RelativePC;
        fileRam.Checked=s.FileRam;sticks.Checked=s.NoUsbAutoConnect;
        usbInfo.Text=UsbHelp;
        summary.Text=p.Title;
        string card=p.Card.StartsWith(Util.Home,StringComparison.OrdinalIgnoreCase)?p.Card.Substring(Util.Home.Length):p.Card;
        string share=p.Share.StartsWith(Util.Home,StringComparison.OrdinalIgnoreCase)?p.Share.Substring(Util.Home.Length):p.Share;
        driveInfo.Text="SD     "+card+"\r\nHostFS     "+share+"\r\nROM SHA-256     "+p.Digest.Substring(0,24)+"…";
    }
    void SetMemory(int gb) { memory.SelectedIndex=gb==2?0:gb==8 && memory.Items.Count==3?2:1; }
    Settings ReadForm() {
        return new Settings { Profile=Selected.Id,Memory=new[]{2,4,8}[memory.SelectedIndex],
            Refresh=refresh.SelectedIndex==0?60:30,Mode=Settings.Sizes[mode.SelectedIndex],
            Colours=new[]{"Auto","Normal","Swap"}[order.SelectedIndex],Sound=sound.Checked,
            DnsMode=new[]{"Auto","Manual","SD"}[dnsMode.SelectedIndex],DnsAddress=dnsAddress.Text.Trim(),
            Network=network.Checked,Bridge=control.Checked,RelativePC=relative.Checked,FullCopy=redraw.Checked,FileRam=fileRam.Checked,NoUsbAutoConnect=sticks.Checked,
            BaseImage=baseImage };
    }
    void SetState(string text) {
        if (IsDisposed || Disposing) return;
        if (InvokeRequired) { BeginInvoke((Action<string>)SetState,text); return; }
        state.Text=text;
    }
    // No continuous monitoring while the emulator or another app has
    // focus. Never queue work behind an in-flight update.
    async void RefreshSession() {
        Qmp q=guest;
        if (q==null || !running || checking || executing || ActiveForm!=this ||
            WindowState==FormWindowState.Minimized) return;
        bool enabled=bridge!=null;
        checking=true;
        try {
            string text=await Task.Run(delegate {
                bool active=(bool)((J)q.Call("query-status"))["running"];
                string mode=new Input(q).CurrentMode();
                string channel=enabled?Bridge.ReadState(q):"off";
                string[] parts=mode.Split('x');
                if (parts.Length>=2) mode=parts[0]+" × "+parts[1];
                return (active?"Running":"Paused")+"\r\n"+mode+"\r\nBridge "+channel;
            });
            if (q==guest && running) live.Text=text;
        } catch(Exception) {
            if (q==guest && running) live.Text="Status unavailable";
        } finally {checking=false;}
    }
    void UpdateState() {
        bool idle=!running && !busy;
        foreach(Control c in idleOnly) c.Enabled=idle;
        save.Enabled=idle;launch.Enabled=idle;

        launch.Text=running?"Running":busy?"Please wait":"Start Pi 4";
        if (bridgeInfo==null) return;
        command.Enabled=run.Enabled=install.Enabled=connect.Enabled=bridge!=null && running && !executing;
        foreach (Control c in debugButtons) c.Enabled=command.Enabled;
        bridgeInfo.Text=bridge!=null?
            "At the idle RISC OS desktop, click Connect once. Enter a non-interactive command such as Pi4Memory, Time or HostNetInfo below.":
            control.Checked?"Start the Pi to connect. Connect loads PiControl if needed. The bridge accepts local clients while this session runs.":
            "Enable Control Bridge on the Machine page before starting. You can then run RISC OS commands here or use Pi4Control.exe.";
    }
    void SaveSettings() {
        try { ReadForm().Save(Selected.HostBoot);SetState("Settings saved"); }
        catch (Exception e) { Warn(e.Message); }
    }
    void SaveShortcut() {
        Profile p=Selected;
        string label=p.Title;
        foreach(char c in Path.GetInvalidFileNameChars()) label=label.Replace(c,'-');
        using (SaveFileDialog d=new SaveFileDialog { Title="Save settings and create a Pi 4 shortcut",
                Filter="Windows shortcut|*.lnk",DefaultExt="lnk",AddExtension=true,DereferenceLinks=false,
                RestoreDirectory=true,InitialDirectory=Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory),
                FileName="Pi 4 - "+label.Trim().TrimEnd('.')+".lnk" }) {
            if (d.ShowDialog(this)!=DialogResult.OK) return;
            try {
                if (File.Exists(d.FileName)) throw new IOException("Choose a new name. Existing shortcuts are preserved.");
                ReadForm().Save(p.HostBoot);
                Shortcut.Create(d.FileName,p);
                SetState("Profile and shortcut saved");
            } catch(Exception e) { Warn(e.Message); }
        }
    }
    async void Backup() {
        Profile p=Selected;
        busy=true;UpdateState();SetState("Backing up the SD card…");
        try {
            string dest=await Task.Run(()=>p.Backup());
            SetState("SD backup saved");
            MessageBox.Show(this,"Saved the writable SD overlay.\n\n"+dest+"\n\nKeep the original card.img and back up HostFS separately.",Text);
        } catch (Exception e) { SetState("Backup failed");Warn(e.Message); }
        finally {busy=false;UpdateState();}
    }
    void SelectBase(string path) {
        baseImage=path??"";
        baseLabel.Text=baseImage==""?Profile.DefaultCard:baseImage;
    }
    async void LocateBase() {
        using (OpenFileDialog d=new OpenFileDialog{Filter="Pi 4 base card|*.img",RestoreDirectory=true,Title="Locate an exact copy of the original card.img"}) {
            if (d.ShowDialog(this)!=DialogResult.OK) return;
            string file=d.FileName;
            busy=true;UpdateState();SetState("Checking the 2 GB image…");
            try {
                await Task.Run(()=>Profile.CheckBase(file));
                SelectBase(file); SetState("Base verified. Save to keep the new path.");
            } catch (Exception e) {SetState("Base image unchanged");Warn(e.Message);}
            finally {busy=false;UpdateState();}
        }
    }
    async void Restore() {
        Profile p=Selected;
        string dir=p.BackupDir;
        if (!Directory.Exists(dir) || Directory.GetFiles(dir,p.Id+"-*.qcow2").Length==0) {
            Warn("There are no SD backups for this profile yet.");return;
        }
        using (OpenFileDialog d=new OpenFileDialog{Filter="This profile’s SD backups|"+p.Id+"-*.qcow2",
            RestoreDirectory=true,Title="Restore an SD backup",InitialDirectory=dir}) {
            if (d.ShowDialog(this)!=DialogResult.OK) return;
            string file=d.FileName;
            if (!Confirm("Replace the selected profile’s SD with "+Path.GetFileName(file)+
                "? A safety backup of its current SD will be kept. HostFS will stay unchanged.")) return;
            busy=true;UpdateState();SetState("Checking and restoring the backup…");
            try {
                string dest=await Task.Run(()=>p.Restore(file));
                SetState("SD restored");
                MessageBox.Show(this,"Restored the SD. Your previous SD is backed up in\n"+dest,Text);
            } catch (Exception e) {SetState("Restore failed");Warn(e.Message);}
            finally {busy=false;UpdateState();}
        }
    }
    async void Import() {
        using (ImportDialog d=new ImportDialog(Selected)) {
            if (d.ShowDialog(this)!=DialogResult.OK) return;
            string file=d.RomFile,title=d.RomTitle,cmos=d.CustomCmos,card=d.SourceCard;
            bool special=d.Specialist;
            busy=true;UpdateState();
            try {
                Profile newProfile=await Task.Run(()=>Rom.Import(file,title,special,cmos,card,SetState));
                LoadRom(newProfile.Id);
                order.SelectedIndex=0;
                Navigate(0);SetState("ROM added. Save or start to use it.");
            } catch (Exception e) {SetState("Import failed");Warn(e.Message);}
            finally {busy=false;UpdateState();}
        }
    }
    void Append(string text) {
        if (console.TextLength>24000) console.Clear();
        if (text.Length>24000) text=text.Substring(0,24000)+"\n[Use Pi4Control for the full output]";
        console.AppendText(text.Replace("\r\n","\n").Replace("\n","\r\n").TrimEnd()+"\r\n");
    }
    async void Command(string action) {
        Bridge b=bridge;
        if (b==null || executing) return;
        if (action=="install" && !Confirm("Copy PiControl to !Boot.Choices.Boot.PreDesk.ZPi4Ctl in the active boot folder? It will connect on each boot with Control Bridge enabled.")) return;
        string text=command.Text;
        if (action=="run" && String.IsNullOrWhiteSpace(text)) return;
        executing=true;UpdateState();
        try {
            if (action=="connect") {
                Append("Connecting… Leave the guest keyboard free for a few seconds.");
                Append(await Task.Run(()=>b.Connect()));
                J memoryInfo=await Task.Run(()=>(J)b.Call("riscos_run",Util.Obj("command","Pi4Memory")));
                Append((string)memoryInfo["output"]);
            } else if (action=="install") Append(await Task.Run(()=>b.Install()));
            else if (action=="run" || action=="result") {
                if (action=="run") {
                    lastCommands[nextCommand++%lastCommands.Length]=text;recall=nextCommand;
                    Append("*"+text);command.Clear();
                }
                J reply=await Task.Run(()=>(J)(action=="run"?b.Call("riscos_run",Util.Obj("command",text)):b.Call("pi4_result",new J())));
                Append((string)reply["output"]);
                if ((int)reply["return_code"]!=0) Append("Return code "+reply["return_code"]);
                foreach(string n in (string[])reply["notices"]) Append(n);
            } else {
                J r=await Task.Run(()=>(J)b.Call("riscos_debug_"+action,new J()));
                bool paused=(bool)r["paused"];
                string message=paused?"Paused at &"+Util.Str(r,"pc","?"):"Running";
                Append(message);
                SetState(message);
                if (action=="registers") {
                    for(int i=0;i<16;i+=4) {
                        string row="";
                        for(int j=i;j<i+4;j++) row+="R"+j.ToString("00")+" "+Util.Str(r,"r"+j,"????????")+"   ";
                        Append(row);
                    }
                    Append("CPSR "+Util.Str(r,"cpsr","?")+"   "+Util.Str(r,"mode","")+"   "+Util.Str(r,"flags",""));
                }
            }
        } catch (Exception e) { Append(e.Message); }
        finally { executing=false;UpdateState();if (running) command.Focus(); }
    }
    async void StartPi() {
        if (busy || running) return;
        Settings s=ReadForm();
        Settings saved=ReadForm();
        if (Selected.HostBoot &&
            (!File.Exists(Path.Combine(Selected.Share,"!Boot","!Run,feb")) ||
             !File.Exists(Path.Combine(Selected.Share,"!Boot","Resources","Pi4Boot","Pi4Start,feb"))) &&
            !Confirm("HostFS boot files appear to be missing. Continue with the SD fallback?")) return;
        if (Profile.Portable && !File.Exists(Profile.BasePath(s))) {
            DialogResult choice=MessageBox.Show(this,
                "Download the RISC OS Pi 5.30 SD image from www.riscosopen.org?\n\n"+
                "Yes   Download 155 MiB and prepare card.img here. Allow 3 GB free.\n"+
                "No    Locate an existing 2 GB card.img or RISCOSPi.5.30.zip.\n"+
                "Cancel    Return to settings.", "Prepare the SD card", MessageBoxButtons.YesNoCancel,
                MessageBoxIcon.Question);
            if (choice==DialogResult.Cancel) return;
            string archive=null;
            if (choice==DialogResult.No) {
                using (OpenFileDialog d=new OpenFileDialog { RestoreDirectory=true,
                    Filter="Pi 4 SD image or RISC OS Pi archive|*.img;*.zip" }) {
                    if (d.ShowDialog(this)!=DialogResult.OK) return;
                    archive=d.FileName;
                }
            }
            busy=true;UpdateState();
            try {
                string path=await Task.Run(()=>CardSetup.Prepare(archive,SetState));
                SelectBase(path);
                s.BaseImage=saved.BaseImage=path;
            } catch (Exception ex) {
                SetState("SD setup stopped. Choose Start Pi 4 to retry.");
                Warn(ex.Message+"\n\nFor offline setup, select No and choose the original RISCOSPi.5.30.zip or matching card.img.");
                return;
            } finally {busy=false;UpdateState();}
        }
        Profile p=Selected;
        double available=Machine.Available();
        if (!s.FileRam && available<s.Memory+0.5 && available>=1.0) {
            using (MemoryDialog dialog=new MemoryDialog(s.Memory,available)) {
                DialogResult answer=dialog.ShowDialog(this);
                if (answer==DialogResult.Yes) s.Memory=dialog.Smaller;
                else if (answer==DialogResult.No) s.FileRam=true;
                else return;
            }
        }
        busy=true;UpdateState();
        SetState(Profile.Portable || !String.IsNullOrEmpty(s.BaseImage)?"Checking the base card and starting RISC OS…":"Starting RISC OS…");
        try {
            List<string> args=await Task.Run(()=>Machine.Arguments(p,s,false));
            if(!s.NoUsbAutoConnect) new Share(p.Share).PrepareUsbTask(p.HostBoot);
            saved.Save(p.HostBoot);
            Qmp machine=await Task.Run(()=>new Qmp(Machine.Exe,args,s.FullCopy,Util.Here("State",LogName)));
            using (machine) {
                running=true; busy=false;
                string warning=null;
                if (s.Bridge) {
                    Array.Clear(lastCommands,0,lastCommands.Length);
                    nextCommand=recall=0;
                    command.Clear();
                    console.Text=p.Title+"\r\n";
                    try { bridge=new Bridge(machine,p,s,SetState); }
                    catch (Exception ex) { warning=ex.Message; }
                }
                UpdateState();
                SetState("Running  ·  "+s.Memory+" GB"+(s.FileRam?" temporary":"")+"  ·  "+s.Refresh+" Hz");
                guest=machine;
                if (!s.NoUsbAutoConnect) {
                    usb=new UsbDrives(machine,Profile.BasePath(s),UsbStatus,UsbWarning,UsbNotice);
                    usb.Start();
                }
                live.Text="Starting…";
                poll.Start();
                RefreshSession();
                if (warning!=null) Warn("The Pi started without the bridge.\n"+warning);
                else if (s.Bridge) { Navigate(2); Append("Session started. Wait for the RISC OS desktop."); }
                else WindowState=FormWindowState.Minimized;
                Task usbStopped=null;
                try { await Task.Run(()=>machine.Wait()); }
                finally {
                    poll.Stop();guest=null;live.Text="";
                    if (usb!=null) {
                        UsbDrives oldUsb=usb;
                        usb=null;
                        if(usbNotice!=null) {usbNotice.Dispose();usbNotice=null;}
                        usbStopped=oldUsb.Stop();
                        usbInfo.Text=UsbHelp;
                    }
                    if (bridge!=null) bridge.Dispose(); bridge=null;
                }
                if (usbStopped!=null) await usbStopped;
                if (machine.ExitCode!=0) throw new IOException("Emulator exited with code "+machine.ExitCode+".\n"+machine.LastErrors);
                SetState("Session ended");
            }
        } catch (Exception e) { WindowState=FormWindowState.Normal; SetState("Check the startup settings");Warn(e.Message); }
        finally { running=false;busy=false;UpdateState();WindowState=FormWindowState.Normal;Capacity(); }
    }
    [STAThread]
    public static void Main(string[] args) {
        Application.EnableVisualStyles();
        Application.SetCompatibleTextRenderingDefault(false);
        using (Mutex one=new Mutex(false,@"Local\"+Util.PipeName+"-settings")) {
            bool obtained=false;
            try {
                try { obtained=one.WaitOne(0); } catch(AbandonedMutexException) { obtained=true; }
                if (!obtained) { MessageBox.Show("The Pi 4 launcher is already open. Check the taskbar.","Pi 4");return; }
                bool quick=args.Length>0 && args[0].Equals("/start",StringComparison.OrdinalIgnoreCase);
                if (args.Length>2 || (args.Length>0 && !quick) || (args.Length==2 && !Shortcut.Valid(args[1])))
                    throw new ArgumentException("Use Pi4.exe or Pi4.exe /start followed by an optional profile ID.");
                Application.Run(new Window(quick,args.Length==2?args[1]:null));
            } catch (Exception e) { MessageBox.Show(e.Message,"Pi 4",MessageBoxButtons.OK,MessageBoxIcon.Error); }
            finally { if (obtained) one.ReleaseMutex(); }
        }
    }
}
}
