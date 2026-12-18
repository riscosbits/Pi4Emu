// Scalable icon for the Win32 resource compiler. No fonts or external art.
using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.IO;
internal static class Mark {
    static byte[] Tile(int size) {
        using(Bitmap b=new Bitmap(size,size,PixelFormat.Format32bppArgb))
        using(Graphics g=Graphics.FromImage(b))
        using(MemoryStream stream=new MemoryStream())
        using(Brush navy=new SolidBrush(Color.FromArgb(21,42,61)))
        using(Brush teal=new SolidBrush(Color.FromArgb(91,225,198)))
        using(GraphicsPath path=new GraphicsPath()) {
            g.SmoothingMode=SmoothingMode.AntiAlias;
            g.ScaleTransform(size/64f,size/64f);
            path.AddArc(1,1,18,18,180,90);path.AddArc(45,1,18,18,270,90);
            path.AddArc(45,45,18,18,0,90);path.AddArc(1,45,18,18,90,90);
            path.CloseFigure();
            g.FillPath(navy,path);
            g.FillPolygon(Brushes.White,new[]{new Point(30,11),new Point(41,11),new Point(24,36),
                new Point(52,36),new Point(52,44),new Point(12,44),new Point(12,37)});
            g.FillRectangle(teal,35,25,9,29);
            b.Save(stream,ImageFormat.Png);
            return stream.ToArray();
        }
    }
    public static void Main(string[] args) {
        int[] sizes={16,20,24,32,40,48,64,128,256};
        byte[][] frames=Array.ConvertAll(sizes,Tile);
        using(BinaryWriter f=new BinaryWriter(File.Create(args[0]))) {
            f.Write((short)0);f.Write((short)1);f.Write((short)frames.Length);
            int offset=6+16*frames.Length;
            for(int i=0;i<frames.Length;i++) {
                f.Write((byte)sizes[i]);f.Write((byte)sizes[i]);f.Write((ushort)0);
                f.Write((ushort)1);f.Write((ushort)32);f.Write(frames[i].Length);f.Write(offset);
                offset+=frames[i].Length;
            }
            foreach(byte[] frame in frames) f.Write(frame);
        }
    }
}
