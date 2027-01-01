param([string]$OutputPath)
# Freeze these additional development-tool families before timing.
. "$PSScriptRoot/wide-hold.ps1" $OutputPath
$current=Import-Csv -LiteralPath $OutputPath
$extra=@(
    Select-OrbitSample "$env:LOCALAPPDATA/Android/Sdk/platforms" '*.xml' $true
    Select-OrbitSample "$env:LOCALAPPDATA/Android/Sdk/platforms" '*.jar' $true
    Select-OrbitSample "${env:ProgramFiles(x86)}/Microsoft Visual Studio/2022/BuildTools/MSBuild" '*.xml' $true
    Select-OrbitSample "$env:ProgramFiles/PowerShell/7" '*.json' $true
)
@($current)+@($extra)|Export-Csv -NoTypeInformation -Encoding utf8 $OutputPath
