using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Windows.Forms;

namespace Pi4 {
internal class PanelForm : Form {
    protected static readonly Color Ink=Color.FromArgb(25,41,57), Muted=Color.FromArgb(79,98,116),
        Teal=Color.FromArgb(0,106,98), Pale=Color.FromArgb(240,245,247), Navy=Color.FromArgb(21,42,61);
    public PanelForm(int w,int h,string title) {
        SuspendLayout();
        Text=title; Icon=Icon.ExtractAssociatedIcon(Application.ExecutablePath);
        Font=new Font("Segoe UI",10F);
        BackColor=Color.White;
        ForeColor=Ink;
        StartPosition=FormStartPosition.CenterScreen;
        AutoScaleDimensions=new SizeF(96F,96F);
        AutoScaleMode=AutoScaleMode.Dpi;
        ClientSize=new Size(w,h);
        FormBorderStyle=FormBorderStyle.FixedSingle;
        MaximizeBox=false;
    }
    protected override void OnLoad(EventArgs e) {
        base.OnLoad(e);
        // A 125% laptop display may have less work area than the form
        // needs. Keep all actions reachable at the selected Windows DPI.
        Rectangle limits=Screen.FromControl(this).WorkingArea;
        if (Width>limits.Width || Height>limits.Height) {
            Size original=ClientSize;
            AutoScroll=true;
            AutoScrollMinSize=original;
            Bounds=new Rectangle(limits.Left+Math.Max(0,(limits.Width-Width)/2),
                limits.Top+Math.Max(0,(limits.Height-Height)/2),
                Math.Min(Width,limits.Width),Math.Min(Height,limits.Height));
        }
    }
    protected T Place<T>(Control parent,T item,int x,int y,int w,int h) where T:Control {
        item.SetBounds(x,y,w,h);
        parent.Controls.Add(item);
        return item;
    }
    protected Panel Area(Control parent,Color colour,int x,int y,int w,int h) {
        return Place(parent,new Panel{BackColor=colour},x,y,w,h);
    }
    protected Label LabelAt(Control parent,string text,int x,int y,int w,int h,float size=10F,bool bold=false) {
        return Place(parent,new Label{Text=text,UseMnemonic=false,BackColor=Color.Transparent,
            Font=new Font("Segoe UI",size,bold?FontStyle.Bold:FontStyle.Regular),
            TextAlign=ContentAlignment.MiddleLeft},x,y,w,h);
    }
    protected Label Note(Control parent,string text,int x,int y,int w,int h) {
        Label l=LabelAt(parent,text,x,y,w,h,9.5F);
        l.ForeColor=Muted;
        return l;
    }
    protected Button ActionAt(Control parent,string name,int x,int y,int w,EventHandler onClick,bool primary=false) {
        Button b=new Button{Text=name,FlatStyle=FlatStyle.Flat,Cursor=Cursors.Hand,
            ForeColor=primary?Color.White:Ink,BackColor=primary?Teal:Color.White,
            Font=new Font("Segoe UI",9.5F,FontStyle.Bold),UseVisualStyleBackColor=false};
        b.FlatAppearance.BorderSize=primary?0:1;
        b.FlatAppearance.BorderColor=Color.FromArgb(196,207,213);
        b.FlatAppearance.MouseOverBackColor=primary?Color.FromArgb(0,86,78):Pale;
        b.Click+=onClick;
        return Place(parent,b,x,y,w,36);
    }
    protected ComboBox Choices(Control parent,int x,int y,int w,params object[] choices) {
        ComboBox c=Place(parent,new ComboBox{DropDownStyle=ComboBoxStyle.DropDownList,
            IntegralHeight=true,MaxDropDownItems=12},x,y,w,30);
        c.Items.AddRange(choices);
        if (choices.Length>0) c.SelectedIndex=0;
        return c;
    }
    protected CheckBox Option(Control parent,string text,int x,int y,int w) {
        return Place(parent,new CheckBox{Text=text,UseVisualStyleBackColor=true},x,y,w,28);
    }
    protected void Warn(string msg) {
        MessageBox.Show(this,msg,Text,MessageBoxButtons.OK,MessageBoxIcon.Warning);
    }
    protected bool Confirm(string msg) {
        return MessageBox.Show(this,msg,Text,MessageBoxButtons.YesNo,MessageBoxIcon.Question,
            MessageBoxDefaultButton.Button2)==DialogResult.Yes;
    }
    protected void OpenLocal(string path) {
        try {
            if (!File.Exists(path) && !Directory.Exists(path)) throw new IOException("Cannot find "+path);
            Process.Start(new ProcessStartInfo(path){UseShellExecute=true});
        } catch (Exception ex) { Warn(ex.Message); }
    }
}
internal sealed class MemoryDialog : PanelForm {
    public readonly int Smaller;
    public MemoryDialog(int gb,double available):base(564,332,"Pi 4 memory") {
        StartPosition=FormStartPosition.CenterParent;
        FormBorderStyle=FormBorderStyle.FixedDialog;
        MinimizeBox=false;
        Smaller=gb>4 && available>=4.5?4:2;
        LabelAt(this,"Choose memory for this session",22,15,522,40,16,true);
        Note(this,String.Format("Windows can commit {0:F1} GB. The {1} GB Pi needs at least {2:F1} GB including overhead. Your saved memory choice will stay the same.",
            available,gb,gb+0.5),24,62,514,77);
        Note(this,String.Format("Temporary RAM keeps the full {0} GB. It needs {1} GB of free space on the Windows TEMP drive and may run slower. Guest memory can reach disk. The file is deleted on exit.",
            gb,gb+2),24,139,514,88);
        Button smaller=ActionAt(this,"Use "+Smaller+" GB",24,259,123,delegate {DialogResult=DialogResult.Yes;},true);
        smaller.Enabled=gb>Smaller && available>=Smaller+0.5;
        Button temporary=ActionAt(this,"Use temporary RAM",157,259,226,delegate {DialogResult=DialogResult.No;});
        temporary.Enabled=available>=1.0;
        CancelButton=ActionAt(this,"Cancel",396,259,139,delegate {DialogResult=DialogResult.Cancel;});
        ResumeLayout(true);
    }
}
internal sealed class ImportDialog : PanelForm {
    readonly TextBox label,file,cmos;
    readonly CheckBox special;
    readonly ComboBox source;
    readonly string current;
    public string RomFile { get { return file.Text; } }
    public string RomTitle { get { return label.Text.Trim(); } }
    public bool Specialist { get { return special.Checked; } }
    public string CustomCmos { get { return cmos.Text; } }
    public string SourceCard { get {
        if (source.SelectedIndex==0) return current;
        string template=Util.Here("Persistent-kit","Pi4-Studio-clean.qcow2");
        return File.Exists(template)?template:Util.Here("Persistent-kit","Pi4-clean.qcow2");
    } }
    public ImportDialog(Profile profile):base(566,505,"Import a Pi ROM") {
        current=profile.Card;
        StartPosition=FormStartPosition.CenterParent;
        FormBorderStyle=FormBorderStyle.FixedDialog;
        MinimizeBox=false;
        LabelAt(this,"Add a ROM to the library",24,15,512,38,16,true);
        Note(this,"Use only a trusted Pi image or ZIP. A compressed ROM runs briefly in a separate emulator to find the correct network module.",24,56,512,49);
        LabelAt(this,"ROM file",24,115,112,27,10,true);
        file=Place(this,new TextBox{ReadOnly=true},137,116,301,27);
        ActionAt(this,"Browse…",446,111,94,delegate { Choose(false); });
        LabelAt(this,"Name",24,161,112,27,10,true);
        label=Place(this,new TextBox{MaxLength=64},137,162,403,27);
        LabelAt(this,"SD card",24,207,112,27,10,true);
        source=Choices(this,137,208,403,"Copy the selected profile’s SD","Start with a clean Pi 4 SD");
        Note(this,"The new profile gets its own writable SD copy and an empty HostFS folder. Your previous installation stays available.",24,246,514,52);
        special=Option(this,"This is a specialist ROM with 8 GB support",24,307,510);
        LabelAt(this,"CMOS file",24,349,112,28,10,true);
        cmos=Place(this,new TextBox{ReadOnly=true},137,350,231,26);
        ActionAt(this,"Browse…",376,345,92,delegate { Choose(true); });
        ActionAt(this,"Auto",474,345,66,delegate { cmos.Clear(); });
        Note(this,"Leave CMOS blank for automatic setup. Choose a matching cmos.bin only if the ROM supplier provides one.",24,387,512,45);
        Button cancel=ActionAt(this,"Cancel",316,450,101,delegate {DialogResult=DialogResult.Cancel;});
        CancelButton=cancel;
        AcceptButton=ActionAt(this,"Import",427,450,113,delegate {
            if (!File.Exists(RomFile) || String.IsNullOrEmpty(RomTitle)) {Warn("Select a Pi image or ZIP and enter a name.");return;}
            DialogResult=DialogResult.OK;
        },true);
        ResumeLayout(true);
    }
    void Choose(bool settings) {
        using (OpenFileDialog d=new OpenFileDialog()) {
            d.Title=settings?"Select the matching Pi CMOS file":"Select a trusted Pi RISC OS ROM";
            d.Filter=settings?"CMOS files|*.bin|All files|*.*":"Pi ROM or ZIP|*.img;*.zip;*.rom|All files|*.*";
            d.RestoreDirectory=true;
            if (d.ShowDialog(this)!=DialogResult.OK) return;
            if (settings) cmos.Text=d.FileName;
            else {
                file.Text=d.FileName;
                string title=Path.GetFileNameWithoutExtension(d.FileName);
                label.Text=title.Substring(0,Math.Min(64,title.Length));
            }
        }
    }
}
}
