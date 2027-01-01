param([string]$OutputPath)
# Use the existing hash exclusions and add separate input families.
. "$PSScriptRoot/orbit-hold.ps1" $OutputPath
$extra=@(
    Select-OrbitSample "$env:WINDIR/Fonts" '*.ttf' $false
    Select-OrbitSample "$env:WINDIR/Web" '*.jpg' $true
    Select-OrbitSample "$env:ProgramFiles/nodejs" '*.js' $true
    Select-OrbitSample "${env:ProgramFiles(x86)}/Windows Kits/10/Lib" '*.lib' $true
    Select-OrbitSample "$env:WINDIR/System32" '*.exe' $false
)
@($files)+@($extra) |Export-Csv -NoTypeInformation -Encoding utf8 $OutputPath
