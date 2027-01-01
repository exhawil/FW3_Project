param([string]$OutputPath)
# Fresh holdout. Build only after fixing the wire and producing the DLL.
. "$PSScriptRoot/orbit-hold.ps1" $OutputPath
$extra=@(
    Select-OrbitSample "$env:WINDIR/Fonts" '*.ttf' $false
    Select-OrbitSample "$env:ProgramFiles/Git" '*.exe' $true
    Select-OrbitSample "$env:ProgramFiles/dotnet/sdk" '*.js' $true
    Select-OrbitSample "$env:WINDIR/System32/drivers" '*.sys' $false
    Select-OrbitSample "$env:LOCALAPPDATA/Android/Sdk/ndk/28.2.13676358/toolchains/llvm/prebuilt/windows-x86_64" '*.a' $true
)
$all=@($files)+@($extra)
if(!$all.Count){throw 'No fresh inputs'}
$all|Export-Csv -NoTypeInformation -Encoding utf8 $OutputPath
