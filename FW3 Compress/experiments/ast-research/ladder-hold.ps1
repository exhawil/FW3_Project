param([string]$OutputPath)
. "$PSScriptRoot/orbit-hold.ps1" $OutputPath
$extra=@(
    Select-OrbitSample "$env:WINDIR/Microsoft.NET/Framework64" '*.dll' $true
    Select-OrbitSample "$env:ProgramFiles/PowerShell/7" '*.dll' $true
    Select-OrbitSample "$env:LOCALAPPDATA/Android/Sdk/platforms" '*.xml' $true
    Select-OrbitSample "$env:LOCALAPPDATA/Android/Sdk/platforms" '*.jar' $true
    Select-OrbitSample "$env:ProgramFiles/dotnet/packs" '*.dll' $true
)
$all=@($files)+@($extra)
if(!$all.Count){throw 'No fresh inputs'}
$all|Export-Csv -NoTypeInformation -Encoding utf8 $OutputPath
