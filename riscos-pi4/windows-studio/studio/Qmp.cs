using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;
using System.Text;
using System.Threading;
using J = System.Collections.Generic.Dictionary<string,object>;

namespace Pi4 {
// Each emulator is a child with a private QMP stdio transport. No TCP
// socket, monitor console, arbitrary HMP or QMP calls reach a client.
internal sealed class Qmp : IDisposable {
    // A stdio lab has no visible window. If its owner dies without
    // closing the guest, the last job handle closes with the process.
    [StructLayout(LayoutKind.Sequential)]
    struct ExtendedLimits {
        public long processTime,jobTime;
        public uint flags;
        public UIntPtr minWorking,maxWorking;
        public uint processCount;
        public UIntPtr affinity;
        public uint priority,scheduling;
        public ulong reads,writes,other,readBytes,writeBytes,otherBytes;
        public UIntPtr processMemory,jobMemory,peakProcess,peakJob;
    }
    [DllImport("kernel32.dll",EntryPoint="CreateJobObjectW",SetLastError=true)]
    static extern SafeFileHandle CreateJobObject(IntPtr attributes,IntPtr name);
    [DllImport("kernel32.dll",SetLastError=true)]
    static extern bool SetInformationJobObject(SafeFileHandle job,int info,ref ExtendedLimits limits,int length);
    [DllImport("kernel32.dll",SetLastError=true)]
    static extern bool AssignProcessToJobObject(SafeFileHandle job,IntPtr child);
    SafeFileHandle lifetime;
    void AttachLifetime() {
        lifetime=CreateJobObject(IntPtr.Zero,IntPtr.Zero);
        ExtendedLimits limits=new ExtendedLimits {flags=0x2000}; // JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
        if (lifetime.IsInvalid || !SetInformationJobObject(lifetime,9,ref limits,Marshal.SizeOf(limits))
            || !AssignProcessToJobObject(lifetime,process.Handle))
            throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
    }
    readonly Process process;
    readonly object serial = new object(), gate = new object();
    readonly StringBuilder errors = new StringBuilder();
    readonly string log;
    int id;
    J answer;
    bool closed;
    public int Pid { get { return process.Id; } }
    public bool Running { get { return !process.HasExited; } }
    public int ExitCode { get { return process.ExitCode; } }
    public string LastErrors { get { lock (errors) return errors.ToString().Trim(); } }
    public void Wait() { process.WaitForExit(); }
    public Qmp(string exe, List<string> args, bool full, string logPath, bool owned=false) {
        log = logPath;
        if (!File.Exists(exe)) throw new FileNotFoundException("Missing Pi 4 Windows emulator. " + exe);
        args.AddRange(new string[]{"-qmp","stdio"});
        ProcessStartInfo info = new ProcessStartInfo(exe,
            String.Join(" ", args.ConvertAll(Util.Quote).ToArray())) {
            WorkingDirectory = Path.GetDirectoryName(exe),
            UseShellExecute = false, CreateNoWindow = true,
            RedirectStandardInput = true, RedirectStandardOutput = true,
            RedirectStandardError = true, StandardOutputEncoding = new UTF8Encoding(false),
            StandardErrorEncoding = new UTF8Encoding(false)
        };
        info.EnvironmentVariables["DX11_NO_DAMAGE"] = full ? "1" : "0";
        bool fileRam=args.Exists(a=>a.StartsWith("memory-backend-ram,id=pi4ram,",StringComparison.Ordinal));
        info.EnvironmentVariables["RISCOS_PI4_TEMP_RAM"]=fileRam?"1":"0";
        info.EnvironmentVariables["RISCOS_PI4_WATCH"]=!fileRam && !full && args.Contains("dx11")?"1":"0";
        process = new Process { StartInfo = info };
        if (log != null) File.WriteAllText(log, DateTime.Now.ToString("s") + "  Pi 4 startup\r\n");
        process.Start();
        try {
            process.ErrorDataReceived += delegate(object sender, DataReceivedEventArgs e) {
                if (e.Data == null) return;
                lock (errors) {
                    errors.AppendLine(e.Data);
                    if (errors.Length > 4096) errors.Remove(0, errors.Length - 4096);
                    if (log != null) {
                        try {
                            if (new FileInfo(log).Length < 2097152)
                                File.AppendAllText(log, e.Data + Environment.NewLine);
                        } catch (IOException) {} catch (UnauthorizedAccessException) {}
                    }
                }
            };
            process.BeginErrorReadLine();
            Thread reader = new Thread(Read);
            reader.IsBackground = true;
            reader.Start();
            if (owned) AttachLifetime();
            lock (gate) {
                J welcome = WaitReply(30000);
                if (!welcome.ContainsKey("QMP")) throw new IOException("Unexpected emulator greeting.");
            }
            Call("qmp_capabilities");
        } catch { Dispose(); throw; }
    }
    void Read() {
        try {
            using (StreamReader r = process.StandardOutput) {
                string line;
                while ((line = Util.ReadLine(r, Util.MaxReply)) != null) {
                    if (!line.StartsWith("{", StringComparison.Ordinal)) continue;
                    J item;
                    try { item = Util.Parse(line); } catch (ArgumentException) { continue; }
                    lock (gate) {
                        if (item.ContainsKey("event")) continue;
                        if ((id == 0 && item.ContainsKey("QMP")) ||
                            (id != 0 && Object.Equals(Util.Get(item, "id"), id))) {
                            answer = item;
                            Monitor.PulseAll(gate);
                        }
                    }
                }
            }
        } catch (Exception e) {
            lock (errors) errors.AppendLine(e.Message);
        } finally {
            lock (gate) { closed = true; Monitor.PulseAll(gate); }
        }
    }
    J WaitReply(int ms) {
        Stopwatch timer = Stopwatch.StartNew();
        while (answer == null && !closed) {
            int left = ms - (int)timer.ElapsedMilliseconds;
            if (left <= 0 || !Monitor.Wait(gate, left))
                throw new TimeoutException("The Pi emulator did not respond in time.");
        }
        if (answer == null) {
            process.WaitForExit(500);
            throw new IOException("The Pi emulator closed. " + LastErrors);
        }
        return answer;
    }
    public object Call(string command, params object[] pairs) {
        lock (serial) lock (gate) {
            if (closed) throw new IOException("The Pi emulator is no longer running.");
            answer = null;
            string request = Util.Encode(Util.Obj("execute",command,"id",++id,"arguments",Util.Obj(pairs)));
            byte[] data = Util.Utf8.GetBytes(request + "\n");
            Stream stream = process.StandardInput.BaseStream;
            stream.Write(data,0,data.Length);
            stream.Flush();
            J result = WaitReply(15000);
            if (result.ContainsKey("error"))
                throw new InvalidOperationException(Util.Str((J)result["error"], "desc", "QMP error"));
            return result["return"];
        }
    }
    public void Dispose() {
        try {
            if (Running) {
                try { Call("quit"); } catch (Exception) {}
                if (!process.WaitForExit(6000) && Running) {
                    // Only a child we started for a probe, private test or failed launch.
                    process.Kill();
                    process.WaitForExit(3000);
                }
            }
        } finally {
            if (lifetime!=null) lifetime.Dispose();
            process.Dispose();
        }
    }
}
}
