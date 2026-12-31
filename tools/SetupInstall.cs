// The installation itself, done by the setup program in its own process: the files are written from the embedded archive
// straight to their place, without unpacking scripts to a temporary folder or starting a hidden PowerShell.
// native/packaging/Uninstall.ps1 takes away what is made here. C# 5, for the compiler that comes with Windows.
using System;
using System.Collections;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Management;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Security.Principal;
using System.Text;
using System.Threading;
using System.Web.Script.Serialization;
using Microsoft.Win32;

internal sealed class Choices
{
    public bool Startup, Shortcut, Launch, Notifications, KeepStartup, RemoveClassic;
}

internal static class SetupInstall
{
    const string Task = "OneTaskBar.Native", ClassicTask = "OneTaskBar.Startup";
    const string Program = "OneTaskBarNative.exe", ClassicProgram = "OneTaskBar.exe", Description = "payload.json";
    const string RunKey = "Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    const string UninstallKey = "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\OneTaskBarNative";
    const int LeastFiles = 10;
    static readonly TimeSpan CloseWait = TimeSpan.FromSeconds(15), StartWait = TimeSpan.FromSeconds(45), Settled = TimeSpan.FromSeconds(10);

    static string Base { get { return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "OneTaskBar"); } }
    static string App { get { return Path.Combine(Base, "App"); } }
    static bool Same(string a, string b) { return string.Equals(a, b, StringComparison.OrdinalIgnoreCase); }
    static string PowerShell { get { return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows), "System32\\WindowsPowerShell\\v1.0\\powershell.exe"); } }

    // ---- the embedded files ----

    sealed class Payload
    {
        public readonly Dictionary<string, byte[]> Files = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        public readonly Dictionary<string, string> Hashes = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        public string Version, Architecture;
        public int MinimumBuild;
    }

    static string Hash(byte[] data)
    {
        using (var sha = SHA256.Create()) return BitConverter.ToString(sha.ComputeHash(data)).Replace("-", "");
    }

    static Payload Read()
    {
        var payload = new Payload();
        using (var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream("OneTaskBar.Payload.zip"))
        using (var zip = new ZipArchive(stream, ZipArchiveMode.Read))
            foreach (var entry in zip.Entries)
            {
                if (entry.FullName.EndsWith("/")) continue;
                using (var source = entry.Open())
                using (var memory = new MemoryStream()) { source.CopyTo(memory); payload.Files[entry.FullName] = memory.ToArray(); }
            }
        var facts = (Dictionary<string, object>)new JavaScriptSerializer().DeserializeObject(Encoding.UTF8.GetString(payload.Files[Description]).TrimStart('\uFEFF'));
        foreach (Dictionary<string, object> file in (IEnumerable)facts["files"]) payload.Hashes[(string)file["path"]] = (string)file["sha256"];
        payload.Version = (string)facts["version"];
        payload.Architecture = (string)facts["architecture"];
        payload.MinimumBuild = Convert.ToInt32(facts["minimumBuild"]);
        if ((string)facts["flavor"] != "native-cpp" || payload.Hashes.Count < LeastFiles || payload.Files.Count != payload.Hashes.Count + 1) throw new InvalidDataException("Invalid native payload.");
        foreach (var file in payload.Hashes)
            if (!payload.Files.ContainsKey(file.Key) || !Same(Hash(payload.Files[file.Key]), file.Value)) throw new InvalidDataException("Payload verification failed: " + file.Key);
        return payload;
    }

    static void Write(Payload payload, string target)
    {
        string root = Path.GetFullPath(target).TrimEnd('\\') + "\\";
        foreach (var file in payload.Files)
        {
            string path = Path.GetFullPath(Path.Combine(root, file.Key.Replace('/', '\\')));
            if (!path.StartsWith(root, StringComparison.OrdinalIgnoreCase)) throw new InvalidDataException("Invalid payload path.");
            Directory.CreateDirectory(Path.GetDirectoryName(path));
            File.WriteAllBytes(path, file.Value);
            if (Hash(File.ReadAllBytes(path)) != Hash(file.Value)) throw new IOException("Installed file mismatch: " + file.Key);
        }
    }

    // What an earlier version had listed as its own and this one no longer has.
    static List<string> Outdated(string target, Payload payload)
    {
        var old = new List<string>();
        string list = Path.Combine(target, Description), root = Path.GetFullPath(target).TrimEnd('\\') + "\\";
        if (!File.Exists(list)) return old;
        try
        {
            var facts = (Dictionary<string, object>)new JavaScriptSerializer().DeserializeObject(File.ReadAllText(list));
            foreach (Dictionary<string, object> file in (IEnumerable)facts["files"])
            {
                string name = (string)file["path"], path = Path.GetFullPath(Path.Combine(root, name.Replace('/', '\\')));
                if (!payload.Files.ContainsKey(name) && path.StartsWith(root, StringComparison.OrdinalIgnoreCase)) old.Add(path);
            }
        }
        catch (Exception error) { if (!(error is ArgumentException || error is KeyNotFoundException || error is InvalidCastException || error is IOException)) throw; }
        return old;
    }

    // Only the files, to a folder of the caller's.
    public static void Stage(string destination)
    {
        string target = Path.GetFullPath(destination);
        if ((target + "\\").StartsWith(Base + "\\", StringComparison.OrdinalIgnoreCase)) throw new InvalidOperationException("Staging must not write to the installed app or data.");
        Write(Read(), target);
    }

    // ---- running programs ----

    sealed class Running { public int Id; public string CommandLine; public DateTime Started; }

    static List<Running> Find(string path)
    {
        var found = new List<Running>();
        using (var search = new ManagementObjectSearcher("SELECT ProcessId, ExecutablePath, CommandLine, CreationDate FROM Win32_Process WHERE Name='" + Path.GetFileName(path) + "'"))
        using (var all = search.Get())
            foreach (ManagementObject process in all)
                using (process)
                    if (Same(process["ExecutablePath"] as string, path))
                        found.Add(new Running { Id = Convert.ToInt32(process["ProcessId"]), CommandLine = process["CommandLine"] as string ?? "", Started = ManagementDateTimeConverter.ToDateTime((string)process["CreationDate"]) });
        return found;
    }

    static Process Start(string file, string arguments)
    {
        return Process.Start(new ProcessStartInfo(file, arguments) { UseShellExecute = true, WorkingDirectory = Path.GetDirectoryName(file) });
    }

    static bool Stop(string path)
    {
        if (!File.Exists(path)) return false;
        var running = Find(path);
        if (running.Count == 0) return false;
        using (Start(path, "--stop")) { }
        foreach (var one in running)
            try { using (var process = Process.GetProcessById(one.Id)) if (!process.WaitForExit((int)CloseWait.TotalMilliseconds)) throw new InvalidOperationException("Close One TaskBar before installing: " + path); }
            catch (ArgumentException) { }  // gone already
        return true;
    }

    // True once the app itself (not its guard) has been running for a while; a version that cannot start never gets there.
    static bool Stays(string path)
    {
        for (var until = DateTime.Now + StartWait; DateTime.Now < until; Thread.Sleep(1000))
            foreach (var one in Find(path))
                if (one.CommandLine.IndexOf("--guard", StringComparison.Ordinal) < 0 && DateTime.Now - one.Started > Settled) return true;
        return false;
    }

    // ---- sign-in startup ----

    static object Call(object on, string name, params object[] with) { return on.GetType().InvokeMember(name, BindingFlags.InvokeMethod, null, on, with); }
    static object Get(object of, string name) { return of.GetType().InvokeMember(name, BindingFlags.GetProperty, null, of, null); }

    static object Tasks()
    {
        object service = Activator.CreateInstance(Type.GetTypeFromProgID("Schedule.Service"));
        Call(service, "Connect");
        return Call(service, "GetFolder", "\\");
    }

    static object FindTask(object folder, string name)
    {
        try { return Call(folder, "GetTask", name); }
        catch (TargetInvocationException error) { if (error.InnerException is FileNotFoundException) return null; throw; }
    }

    static string ProgramOf(object task)
    {
        var xml = new System.Xml.XmlDocument();
        xml.LoadXml((string)Get(task, "Xml"));
        var command = xml.SelectSingleNode("//*[local-name()='Exec']/*[local-name()='Command']");
        return command == null ? "" : command.InnerText.Trim('"');
    }

    static string RunValue()
    {
        using (var key = Registry.CurrentUser.OpenSubKey(RunKey)) return key == null ? null : key.GetValue("OneTaskBar") as string;
    }

    // What the user had: this version's task, or an installed C# version's task or Run value. On for a new installation.
    static bool KeptStartup(object folder, string executable)
    {
        if (FindTask(folder, Task) != null) return true;
        object classic = FindTask(folder, ClassicTask);
        if (classic != null ? (bool)Get(classic, "Enabled") : RunValue() != null) return true;
        return !File.Exists(Path.Combine(Base, "Data\\installation.json")) && !File.Exists(executable);
    }

    static string Xml(string text) { return System.Security.SecurityElement.Escape(text); }

    // As the app's own startup setting makes it (src/shell/LogonTask.cpp).
    static string Definition(string executable, string user)
    {
        return "<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">" +
            "<RegistrationInfo><Source>OneTaskBar.Native.v1|" + user + "</Source><Description>One TaskBar native sign-in startup</Description></RegistrationInfo>" +
            "<Triggers><LogonTrigger><Enabled>true</Enabled><UserId>" + user + "</UserId></LogonTrigger></Triggers>" +
            "<Principals><Principal id=\"CurrentUser\"><UserId>" + user + "</UserId><LogonType>InteractiveToken</LogonType><RunLevel>LeastPrivilege</RunLevel></Principal></Principals>" +
            "<Settings><MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy><DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries><StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>" +
            "<AllowHardTerminate>false</AllowHardTerminate><StartWhenAvailable>true</StartWhenAvailable><Enabled>true</Enabled><ExecutionTimeLimit>PT0S</ExecutionTimeLimit><Priority>5</Priority></Settings>" +
            "<Actions Context=\"CurrentUser\"><Exec><Command>" + Xml(executable) + "</Command><Arguments>--replace</Arguments><WorkingDirectory>" + Xml(Path.GetDirectoryName(executable)) + "</WorkingDirectory></Exec></Actions></Task>";
    }

    static void SetStartup(object folder, string executable, bool on)
    {
        const int createOrUpdate = 6, interactive = 3;  // TASK_CREATE_OR_UPDATE, TASK_LOGON_INTERACTIVE_TOKEN
        object existing = FindTask(folder, Task);
        if (existing != null && !Same(ProgramOf(existing), executable)) throw new InvalidOperationException("A different program owns the " + Task + " startup task.");
        if (on) Call(folder, "RegisterTask", Task, Definition(executable, WindowsIdentity.GetCurrent().User.Value), createOrUpdate, null, null, interactive, null);
        else if (existing != null) Call(folder, "DeleteTask", Task, 0);
    }

    // The C# version must not start beside this one at sign-in.
    static void QuietClassic(object folder, string classic)
    {
        object task = FindTask(folder, ClassicTask);
        if (task != null && Same(ProgramOf(task), classic)) task.GetType().InvokeMember("Enabled", BindingFlags.SetProperty, null, task, new object[] { false });
        string run = RunValue();
        if (run != null && run.IndexOf(classic, StringComparison.OrdinalIgnoreCase) >= 0)
            using (var key = Registry.CurrentUser.OpenSubKey(RunKey, true)) key.DeleteValue("OneTaskBar", false);
    }

    // ---- shortcuts and Windows' app list ----

    static void Set(object on, string name, object value) { on.GetType().InvokeMember(name, BindingFlags.SetProperty, null, on, new[] { value }); }

    static void MakeShortcuts(string executable, string classic)
    {
        object shell = Activator.CreateInstance(Type.GetTypeFromProgID("WScript.Shell"));
        foreach (var place in new[] { Environment.SpecialFolder.DesktopDirectory, Environment.SpecialFolder.Programs })
        {
            string folder = Environment.GetFolderPath(place);
            if (folder.Length == 0 || !Directory.Exists(folder)) continue;
            // Earlier builds named the shortcut "One TaskBar Native".
            string before = Path.Combine(folder, "One TaskBar Native.lnk"), path = Path.Combine(folder, "One TaskBar.lnk");
            if (File.Exists(before) && Same((string)Get(Call(shell, "CreateShortcut", before), "TargetPath"), executable)) File.Delete(before);
            object link = Call(shell, "CreateShortcut", path);
            // A shortcut of the same name is replaced only when it starts One TaskBar.
            string now = (string)Get(link, "TargetPath");
            if (File.Exists(path) && !Same(now, executable) && !Same(now, classic)) continue;
            Set(link, "TargetPath", executable);
            Set(link, "Arguments", "--replace");
            Set(link, "WorkingDirectory", Path.GetDirectoryName(executable));
            Set(link, "IconLocation", executable + ",0");
            Call(link, "Save");
        }
        Marshal.FinalReleaseComObject(shell);
    }

    static string ScriptLine(string script) { return "-NoProfile -ExecutionPolicy Bypass -File \"" + script + "\""; }

    static void ListInWindows(string target, string executable, string version)
    {
        string command = "\"" + PowerShell + "\" " + ScriptLine(Path.Combine(target, "Uninstall.ps1"));
        using (var key = Registry.CurrentUser.CreateSubKey(UninstallKey))
        {
            key.SetValue("DisplayName", "One TaskBar");
            key.SetValue("DisplayVersion", version);
            key.SetValue("Publisher", "OneTaskBar contributors");
            key.SetValue("InstallLocation", target);
            key.SetValue("DisplayIcon", executable);
            key.SetValue("UninstallString", command);
            key.SetValue("QuietUninstallString", command + " -Quiet");
        }
    }

    // The two choices that are off unless asked for still use the scripts beside the app, as its own settings pages do.
    static int Script(string line, bool elevated)
    {
        var info = new ProcessStartInfo(PowerShell, line) { UseShellExecute = elevated, WindowStyle = ProcessWindowStyle.Hidden };
        if (elevated) info.Verb = "runas";
        else
        {
            info.CreateNoWindow = true;
            // A PowerShell 7 parent hands down module paths that Windows PowerShell cannot load from.
            info.EnvironmentVariables.Remove("PSModulePath");
        }
        using (var process = Process.Start(info)) { process.WaitForExit(); return process.ExitCode; }
    }

    static void ConnectNotifications(Payload payload, string target)
    {
        var manifest = new System.Xml.XmlDocument();
        manifest.Load(Path.Combine(target, "Package.appxmanifest"));
        var family = (System.Xml.XmlElement)manifest.SelectSingleNode("//*[local-name()='TargetDeviceFamily']");
        if (Environment.OSVersion.Version < new Version(family.GetAttribute("MinVersion")))
            throw new InvalidOperationException("The app is installed. Connecting Windows notifications needs Windows 11, so that was left out.");
        if (Script(ScriptLine(Path.Combine(target, "Register-Identity.ps1")) + " -OwnerSid \"" + WindowsIdentity.GetCurrent().User.Value + "\"", true) != 0)
            throw new InvalidOperationException("The app is installed, but Windows notification registration was not completed. See README.md.");
    }

    // ---- all of it ----

    static void CheckWindows(Payload payload)
    {
        // Windows' own architecture: an emulated x64 program is told AMD64 on ARM64.
        using (var key = Registry.LocalMachine.OpenSubKey("SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Environment"))
            if (payload.Architecture == "arm64" && !Same(key.GetValue("PROCESSOR_ARCHITECTURE") as string, "ARM64"))
                throw new InvalidOperationException("This setup is for Windows on Arm (ARM64) PCs. Use OneTaskBar-Setup.exe on this PC.");
        if (Environment.OSVersion.Version.Build < payload.MinimumBuild || !Environment.Is64BitOperatingSystem)
            throw new InvalidOperationException("64-bit Windows build " + payload.MinimumBuild + " or later is required.");
    }

    public static void Run(Choices wanted)
    {
        var payload = Read();
        CheckWindows(payload);
        string target = Path.Combine(App, "Native"), executable = Path.Combine(target, Program), classic = Path.Combine(App, ClassicProgram);
        object folder = Tasks();
        bool startup = wanted.KeepStartup ? wanted.Startup && KeptStartup(folder, executable) : wanted.Startup;

        string backup = Path.Combine(Base, "Backups\\native-" + DateTime.Now.ToString("yyyyMMdd-HHmmss-fff")), earlier = Path.Combine(backup, Program), data = Path.Combine(Base, "Data");
        Directory.CreateDirectory(backup);
        if (Directory.Exists(data))
            foreach (string file in Directory.GetFiles(data, "*.json")) File.Copy(file, Path.Combine(backup, Path.GetFileName(file)));
        Stop(classic);
        bool wasRunning = Stop(executable);
        if (File.Exists(executable)) File.Copy(executable, earlier);
        var outdated = Outdated(target, payload);
        try { Write(payload, target); }
        catch
        {
            if (File.Exists(earlier))
            {
                File.Copy(earlier, executable, true);
                if (wasRunning) using (Start(executable, "--replace")) { }
            }
            throw;
        }

        foreach (string file in outdated) File.Delete(file);

        // An update that is told to leave startup alone does; otherwise the choice is carried out.
        if (startup || !wanted.Startup) SetStartup(folder, executable, startup);
        QuietClassic(folder, classic);
        // A failed removal does not undo the installation; it is reported at the end.
        bool classicLeft = false;
        if (wanted.RemoveClassic) { Script(ScriptLine(Path.Combine(target, "Remove-Classic.ps1")), false); classicLeft = File.Exists(classic); }
        if (wanted.Shortcut) MakeShortcuts(executable, classic);
        ListInWindows(target, executable, payload.Version);
        if (wanted.Notifications) ConnectNotifications(payload, target);
        if (wanted.Launch)
        {
            using (Start(executable, "--replace")) { }
            // An update of a running app that does not come up is taken back.
            if (wasRunning && File.Exists(earlier) && !Stays(executable))
            {
                try { Stop(executable); } catch (InvalidOperationException) { }
                File.Copy(earlier, executable, true);
                using (Start(executable, "--replace")) { }
                throw new InvalidOperationException("The new version did not start, so the earlier one is back. Your settings are unchanged.");
            }
        }
        if (classicLeft) throw new InvalidOperationException("The app is installed, but the earlier C# version was not removed. You can remove it later from the About page of the settings.");
    }
}
