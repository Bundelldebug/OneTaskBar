# The identity package builder (C# IdentityPackage.Build): the manifest and the three logos, packed with the Windows
# packaging API. Dot-source this file, then call [NativeIdentityPackage]::Build(manifest, assetsFolder, outputFolder).
if (-not ("NativeIdentityPackage" -as [type])) {
Add-Type -TypeDefinition @'
using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Runtime.InteropServices.ComTypes;
public static class NativeIdentityPackage
{
    [StructLayout(LayoutKind.Sequential)] struct Settings { [MarshalAs(UnmanagedType.Bool)] public bool ForceZip32; public IntPtr HashMethod; }
    [ComImport, Guid("BEB94909-E451-438B-B5A7-D79E767B75D8"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IFactory { void CreatePackageWriter(IStream output, ref Settings settings, out IWriter writer); }
    [ComImport, Guid("9099E33B-246F-41E4-881A-008EB613F858"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IWriter { void AddPayloadFile([MarshalAs(UnmanagedType.LPWStr)] string name, [MarshalAs(UnmanagedType.LPWStr)] string contentType, int compression, IStream input); void Close(IStream manifest); }
    [DllImport("shlwapi.dll", CharSet = CharSet.Unicode, PreserveSig = false)] static extern void SHCreateStreamOnFileEx(string path, uint mode, uint attributes, [MarshalAs(UnmanagedType.Bool)] bool create, IStream template, out IStream stream);
    [DllImport("urlmon.dll", CharSet = CharSet.Unicode, PreserveSig = false)] static extern void CreateUri(string value, uint flags, IntPtr reserved, out IntPtr uri);
    static IStream Read(string path) { IStream stream; SHCreateStreamOnFileEx(path, 0x40, 0, false, null, out stream); return stream; }
    public static string Build(string manifest, string assets, string directory)
    {
        string path = Path.Combine(directory, "OneTaskBar.Identity.msix");
        object instance = Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("5842A140-FF9F-4166-8F5C-62F5B7B0C781")));
        IStream output; SHCreateStreamOnFileEx(path, 0x1012, 0x80, true, null, out output);
        IntPtr hash; CreateUri("http://www.w3.org/2001/04/xmlenc#sha256", 0, IntPtr.Zero, out hash);
        var settings = new Settings { ForceZip32 = true, HashMethod = hash };
        IWriter writer; ((IFactory)instance).CreatePackageWriter(output, ref settings, out writer);
        foreach (string name in new[] { "StoreLogo.png", "Square150x150Logo.png", "Square44x44Logo.png" })
        {
            var input = Read(Path.Combine(assets, name));
            writer.AddPayloadFile("assets\\" + name, "image/png", 1, input);
            Marshal.ReleaseComObject(input);
        }
        var xml = Read(manifest); writer.Close(xml);
        Marshal.ReleaseComObject(xml); Marshal.ReleaseComObject(writer); Marshal.ReleaseComObject(output); Marshal.ReleaseComObject(instance); Marshal.Release(hash);
        return path;
    }
}
'@
}
