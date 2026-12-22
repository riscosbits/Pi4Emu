// SPDX-License-Identifier: GPL-2.0-or-later
using System;
using System.IO;
using System.IO.Compression;
using System.Net;
using System.Security.Cryptography;

namespace Pi4 {
internal static class CardSetup {
    const string Url="https://www.riscosopen.org/zipfiles/platform/raspberry-pi/RISCOSPi.5.30.zip?1715888400";
    const string ArchiveHash="18445efcd0c5d3d39126651563c3b8c7c818a9a63cde3a45be8a188cc9f05866";
    const int MiB=1024*1024, ArchiveSize=162595146;

    static void Download(Stream output,Action<string> status) {
        status("Connecting to RISC OS Open…");
        // Direct csc builds can inherit the old .NET 4.0 TLS defaults.
        // Use TLS 1.2 with normal Windows certificate validation.
        ServicePointManager.SecurityProtocol=SecurityProtocolType.Tls12;
        HttpWebRequest request=(HttpWebRequest)WebRequest.Create(Url);
        request.Timeout=30000;
        request.ReadWriteTimeout=30000;
        request.UserAgent="Pi4Emu/0.1.3";
        using (WebResponse response=request.GetResponse())
        using (Stream input=response.GetResponseStream()) {
            int total=0, percent=-1, count;
            byte[] block=new byte[65536];
            while ((count=input.Read(block,0,block.Length))>0) {
                total+=count;
                if (total>ArchiveSize) throw new InvalidDataException("Unexpected SD download size.");
                output.Write(block,0,count);
                int progress=(int)(100L*total/ArchiveSize);
                if (progress!=percent) {
                    percent=progress;
                    status("Downloading RISC OS Pi 5.30… "+percent+"%");
                }
            }
        }
    }

    // Only copy the pinned image. Do not unpack arbitrary paths from the ZIP.
    static void Expand(Stream zip,FileStream dest,Action<string> status) {
        status("Checking the RISC OS Open download…");
        zip.Position=0;
        using (SHA256 hash=SHA256.Create())
            if (zip.Length!=ArchiveSize ||
                BitConverter.ToString(hash.ComputeHash(zip)).Replace("-","").ToLowerInvariant()!=ArchiveHash)
                throw new InvalidDataException("Expected the original RISC OS Pi 5.30 ZIP.");
        zip.Position=0;
        using (ZipArchive archive=new ZipArchive(zip,ZipArchiveMode.Read,true)) {
            ZipArchiveEntry entry=archive.GetEntry("ro530-1875M.img");
            if (entry==null || entry.Length!=1875L*MiB) throw new InvalidDataException("Unexpected SD layout.");
            status("Preparing the 2 GB base card…");
            using (Stream card=entry.Open()) card.CopyTo(dest,MiB);
            if (dest.Length!=entry.Length) throw new InvalidDataException("Incomplete SD image.");
            dest.SetLength(2147483648L);
        }
    }

    public static string Prepare(string source,Action<string> status) {
        if (source!=null && String.Equals(Path.GetExtension(source),".img",StringComparison.OrdinalIgnoreCase)) {
            status("Checking the existing card…");
            BaseCard.Verify(source);
            return source;
        }
        string target=Util.Here("card.img");
        if (!File.Exists(target)) {
            string temp=target+"."+Guid.NewGuid().ToString("N")+".tmp";
            try {
                using (FileStream output=new FileStream(temp,FileMode.CreateNew,FileAccess.Write,FileShare.None))
                using (FileStream zip=source!=null ? File.OpenRead(source) :
                    new FileStream(temp+".zip",FileMode.CreateNew,FileAccess.ReadWrite,FileShare.None,65536,FileOptions.DeleteOnClose)) {
                    if (source==null) Download(zip,status);
                    Expand(zip,output,status);
                }
                status("Verifying card.img…");
                BaseCard.Verify(temp);
                File.Move(temp,target);
            } finally { if (File.Exists(temp)) File.Delete(temp); }
        } else BaseCard.Verify(target);
        return ""; // Keep the default path relative for portable installations.
    }
}
}
