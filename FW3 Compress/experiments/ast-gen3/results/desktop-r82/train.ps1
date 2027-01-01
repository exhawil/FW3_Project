param([string]$Out)
$ErrorActionPreference='Stop'
$seen=@{}
foreach($entry in Import-Csv "$PSScriptRoot/exclude.csv"){$seen[$entry.sha256]=$true}
$vc=Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207'
'group,bytes,sha256'|Set-Content "$Out/train.csv" -Encoding ascii
function Invoke-Profile([string]$group,[string]$dir,[string]$ext){
    $name=(Join-Path $PSScriptRoot "$group.dat")
    $dst=[IO.File]::Open($name,'CreateNew','Write')
    try{
        try{
            $files=Get-ChildItem -LiteralPath $dir -File -Filter $ext -Recurse | Where-Object {
                $_.Length -ge 4096 -and $_.Length -le 48MB -and !($_.Attributes -band [IO.FileAttributes]::ReparsePoint)
            }|Sort-Object FullName
            foreach($item in $files){
                if($dst.Length+$item.Length -gt 160MB){continue}
                $hash=(Get-FileHash -LiteralPath $item.FullName).Hash
                if($seen.ContainsKey($hash)){continue}
                $seen[$hash]=$true
                $file=[IO.File]::OpenRead($item.FullName)
                try{$file.CopyTo($dst)}finally{$file.Dispose()}
                "$group,$($item.Length),$hash"|Add-Content -LiteralPath "$Out/train.csv" -Encoding ascii
                if($dst.Length -ge 144MB){break}
            }
            if($dst.Length -lt 2MB){throw "Short panel $group"}
        }finally{$dst.Dispose()}
        $env:LLVM_PROFILE_FILE="$Out\$group.profraw"
        & .\paired82.exe "$env:ProgramFiles\FW3 Compress\FW3Ast.dll" control.dll route.dll $name 1 0 |Set-Content "$Out/$group.csv" -Encoding ascii
        if($LASTEXITCODE){throw 'profile failure'}
        if(!(Test-Path -LiteralPath $env:LLVM_PROFILE_FILE)){throw 'no profile'}
    }finally{Remove-Item -LiteralPath $name}
}
Invoke-Profile binaries "$vc\bin\Hostx64\x64" '*.dll'
Invoke-Profile headers "$vc\include" '*'
