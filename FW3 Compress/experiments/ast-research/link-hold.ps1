param([string]$OutputPath)
# Hash exclusions span prior sample panels, including the most recent replay.
. "$PSScriptRoot/orbit-hold.ps1" $OutputPath
$extra=@(
    Select-OrbitSample "$env:LOCALAPPDATA/Android/Sdk/ndk/28.2.13676358/toolchains/llvm/prebuilt/windows-x86_64" '*.h' $true
    Select-OrbitSample "$env:ProgramFiles/dotnet/sdk" '*.json' $true
    Select-OrbitSample "$env:WINDIR/System32/drivers" '*.sys' $false
    Select-OrbitSample "$env:ProgramFiles/PowerShell/7" '*.xml' $true
    Select-OrbitSample "${env:ProgramFiles(x86)}/Windows Kits/10/Include" '*.idl' $true
)
$all=@($files)+@($extra)
if(!$all.Count){throw 'No fresh inputs'}
$all |Export-Csv -NoTypeInformation -Encoding utf8 $OutputPath
