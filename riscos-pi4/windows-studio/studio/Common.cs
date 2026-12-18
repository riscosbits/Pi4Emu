// Pi 4 for Windows. Built with the .NET Framework C# compiler.
using System;
using System.Collections;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Security.Cryptography;
using System.Security.Principal;
using System.Text;
using System.Web.Script.Serialization;
using J = System.Collections.Generic.Dictionary<string,object>;

namespace Pi4 {
internal static class Util {
    public static readonly string Home = AppDomain.CurrentDomain.BaseDirectory;
    public static readonly Encoding Utf8 = new UTF8Encoding(false, true);
    public const int MaxRequest = 2 * 1024 * 1024;
    public const int MaxReply = 24 * 1024 * 1024;
    public static string Here(params string[] path) {
        return Path.Combine(Home, Path.Combine(path));
    }
    public static string Hash(byte[] data) {
        using (SHA256 h = SHA256.Create())
            return BitConverter.ToString(h.ComputeHash(data)).Replace("-", "").ToLowerInvariant();
    }
    public static string PipeName {
        get {
            string source = WindowsIdentity.GetCurrent().User.Value + "|" +
                Home.ToUpperInvariant().TrimEnd('\\') + "|" + Process.GetCurrentProcess().SessionId;
            return "RISCOS-Pi4-" + Hash(Utf8.GetBytes(source)).Substring(0, 24);
        }
    }
    public static J Obj(params object[] pairs) {
        J result = new J();
        for (int i = 0; i < pairs.Length; i += 2)
            result.Add((string)pairs[i], pairs[i + 1]);
        return result;
    }
    public static JavaScriptSerializer Json() {
        return new JavaScriptSerializer { MaxJsonLength = MaxReply, RecursionLimit = 48 };
    }
    public static string Encode(object value) { return Json().Serialize(value); }
    public static J Parse(string s) {
        J result = Json().DeserializeObject(s) as J;
        if (result == null) throw new InvalidDataException("Expected a JSON object.");
        return result;
    }
    public static object Get(J data, string key) {
        object value;
        return data != null && data.TryGetValue(key, out value) ? value : null;
    }
    public static string Str(J data, string key, string fallback = null) {
        object value = Get(data, key);
        if (value == null && fallback != null) return fallback;
        if (!(value is string)) throw new ArgumentException("Expected text for " + key + ".");
        return (string)value;
    }
    public static int Num(J data, string key, int min, int max, int? fallback = null) {
        object value = Get(data, key);
        if (value == null && fallback.HasValue) return fallback.Value;
        if (!(value is int) || (int)value < min || (int)value > max)
            throw new ArgumentException(String.Format("Choose {0} between {1} and {2}.", key, min, max));
        return (int)value;
    }
    public static bool Flag(J data, string key, bool fallback) {
        object value = Get(data, key);
        if (value == null) return fallback;
        if (!(value is bool)) throw new ArgumentException("Expected true or false for " + key + ".");
        return (bool)value;
    }
    public static string ReadLine(TextReader input, int limit) {
        StringBuilder line = new StringBuilder(256);
        int ch;
        while ((ch = input.Read()) != -1 && ch != '\n') {
            if (line.Length >= limit) throw new InvalidDataException("Message too large.");
            line.Append((char)ch);
        }
        if (ch == -1 && line.Length == 0) return null;
        return line.ToString().TrimEnd('\r');
    }
    public static byte[] ReadSmall(string path, int max) {
        using (FileStream f = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read)) {
            if (f.Length > max) throw new InvalidDataException("File is too large. " + path);
            return new BinaryReader(f).ReadBytes((int)f.Length);
        }
    }
    public static void Atomic(string path, byte[] content, bool replace) {
        string dir = Path.GetDirectoryName(path);
        Directory.CreateDirectory(dir);
        string temp = Path.Combine(dir, "." + Guid.NewGuid().ToString("N") + ".tmp");
        try {
            using (FileStream f = new FileStream(temp, FileMode.CreateNew, FileAccess.Write, FileShare.None)) {
                f.Write(content, 0, content.Length);
                f.Flush(true);
            }
            if (replace && File.Exists(path)) File.Replace(temp, path, null);
            else File.Move(temp, path);
        } finally { if (File.Exists(temp)) File.Delete(temp); }
    }
    public static string Quote(string arg) {
        // Windows CRT command line escaping. No shell or environment expansion.
        if (arg.IndexOf('\0') >= 0) throw new ArgumentException("Invalid argument.");
        StringBuilder s = new StringBuilder("\"");
        int slashes = 0;
        foreach (char c in arg) {
            if (c == '\\') { slashes++; continue; }
            if (c == '"') s.Append('\\', slashes + 1);
            s.Append('\\', slashes);
            s.Append(c);
            slashes = 0;
        }
        return s.Append('\\', slashes * 2).Append('"').ToString();
    }
}
}
