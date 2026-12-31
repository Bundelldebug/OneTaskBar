# What a browser does with a finished download: Windows' attachment service marks the file and has the antivirus look at it.
#   ./native/tools/Test-Download.ps1 -Folder <packages> -Source https://github.com/Bundelldebug/OneTaskBar/releases
# Prints one line a file; exits 1 when one is refused or gone afterwards. Works on copies, changes no security setting.
param([Parameter(Mandatory)][string]$Folder, [string]$Source = 'https://github.com/Bundelldebug/OneTaskBar/releases')
$ErrorActionPreference = 'Stop'
Add-Type -TypeDefinition @"
using System; using System.Runtime.InteropServices;
[ComImport, Guid("73DB1241-1E85-4581-8E4F-A81E1D0F8C57"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface IAttachmentExecute {
    [PreserveSig] int SetClientTitle([MarshalAs(UnmanagedType.LPWStr)] string t);
    [PreserveSig] int SetClientGuid(ref Guid g);
    [PreserveSig] int SetLocalPath([MarshalAs(UnmanagedType.LPWStr)] string p);
    [PreserveSig] int SetFileName([MarshalAs(UnmanagedType.LPWStr)] string n);
    [PreserveSig] int SetSource([MarshalAs(UnmanagedType.LPWStr)] string s);
    [PreserveSig] int SetReferrer([MarshalAs(UnmanagedType.LPWStr)] string r);
    [PreserveSig] int CheckPolicy();
    [PreserveSig] int Prompt(IntPtr w, int p, out int a);
    [PreserveSig] int Save();
}
public static class Attachment {
    public static int Save(string path, string source) {
        var service = (IAttachmentExecute)Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("4125DD96-E03A-4103-8F70-E0597D803B9C")));
        try { var id = new Guid("5D1B0C36-2C0E-4C0B-9B55-0E2B8A5E6F10"); service.SetClientGuid(ref id); service.SetLocalPath(path); service.SetSource(source); return service.Save(); }
        finally { Marshal.FinalReleaseComObject(service); }
    }
}
"@
$copies = Join-Path ([IO.Path]::GetTempPath()) ('OneTaskBar-download-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory $copies | Out-Null
$bad = 0
try {
    $files = @(Get-ChildItem -LiteralPath $Folder -File | Where-Object Extension -in '.exe', '.zip')
    if (-not $files) { throw 'No packages here.' }
    foreach ($file in $files) {
        $copy = Join-Path $copies $file.Name
        Copy-Item -LiteralPath $file.FullName -Destination $copy
        $result = [Attachment]::Save($copy, $Source)
        Start-Sleep -Seconds 3
        $same = (Test-Path -LiteralPath $copy) -and (Get-FileHash -LiteralPath $copy).Hash -eq (Get-FileHash -LiteralPath $file.FullName).Hash
        if ($result -lt 0 -or -not $same) { $bad++ }
        '{0} result 0x{1:X8}, still there and unchanged {2}' -f $file.Name, $result, $same
    }
} finally { Remove-Item -LiteralPath $copies -Recurse -Force -ErrorAction SilentlyContinue }
exit [int]($bad -gt 0)
