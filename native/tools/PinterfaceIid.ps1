param([Parameter(Mandatory=$true)][string]$Signature)
# The IID of a parameterized WinRT interface (IAsyncOperation<T>, TypedEventHandler<A,B>, ...), as the Windows
# Runtime defines it: a version 5 UUID from SHA-1 over the WinRT pinterface namespace and the type signature.
# MinGW has no C++/WinRT to compute these, so native/src/system/MediaSession.cpp lists values made with this script.
$namespace=[byte[]](0x11,0xf4,0x7a,0xd5,0x7b,0x73,0x42,0xc0,0xab,0xae,0x87,0x8b,0x1e,0x16,0xad,0xee)
$bytes=$namespace+[Text.Encoding]::UTF8.GetBytes($Signature)
$hash=[Security.Cryptography.SHA1]::Create().ComputeHash($bytes)
$hash[6]=($hash[6] -band 0x0F) -bor 0x50
$hash[8]=($hash[8] -band 0x3F) -bor 0x80
$hex=($hash[0..15] | ForEach-Object { $_.ToString('x2') }) -join ''
'{0}-{1}-{2}-{3}-{4}' -f $hex.Substring(0,8),$hex.Substring(8,4),$hex.Substring(12,4),$hex.Substring(16,4),$hex.Substring(20,12)
