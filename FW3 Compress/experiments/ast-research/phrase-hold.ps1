param([string]$OutputPath)
. "$PSScriptRoot/orbit-hold.ps1" $OutputPath
$extra=@(
    Select-OrbitSample "$env:WINDIR/Fonts" '*.ttf' $false
    Select-OrbitSample "$env:WINDIR/Fonts" '*.ttc' $false
    Select-OrbitSample "$env:WINDIR/System32/drivers" '*.sys' $false
    Select-OrbitSample "$env:WINDIR/SysWOW64" '*.dll' $false
)
$all=@($files)+@($extra)
if(!$all.Count){throw 'No fresh inputs'}
$all|Export-Csv -NoTypeInformation -Encoding utf8 $OutputPath
