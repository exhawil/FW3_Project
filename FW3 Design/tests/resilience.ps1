param([string]$Cli = "$PSScriptRoot/../build/Release/fw3design-cli.exe")
$ErrorActionPreference='Stop'
$dir=New-Item -ItemType Directory -Path ([IO.Path]::Combine([IO.Path]::GetTempPath(),[guid]::NewGuid().ToString()))
try {
    $src=Join-Path $dir 'bad.fw3design'
    $dst=Join-Path $dir 'existing.fw3design'
    $good=(& $Cli new) -join [Environment]::NewLine
    if ($LASTEXITCODE) {throw 'new'}
    [IO.File]::WriteAllText($dst,$good)
    $hash=(Get-FileHash $dst).Hash
    $cases=@(
        $good.Substring(0,$good.Length-1)
        ($good+' false')
        $good.Replace('"version": 1','"version": 1, "vers\u0069on": 1')
        $good.Replace('"version": 1','"version": 01')
        $good.Replace('"version": 1','"version": 1e900')
        $good.Replace('"version": 1','"version": 1.')
        $good.Replace('"version": 1','"version": 1, "other": "\ud800"')
        $good.Replace('"version": 1','"version": 1, "other": "\uDCff"')
        $good.Replace('"version": 1',('"version": 1, "other": '+('['*40)+'0'+(']'*40)))
        $good.Replace('[]','[{"contours":[[[0,0],[1,1]]]}]')
        $good.Replace('[]','[{"contoursOf":2}]')
        $good.Replace('[]','[1,]')
        $good.Replace('[]',('['+('{},'*5000)+'{}]'))
    )
    $i=0
    foreach($case in ($cases+@('utf8'))) {
        ++$i
        if($case -eq 'utf8'){
            $bytes=[Text.Encoding]::UTF8.GetBytes($good)
            $bytes[$good.IndexOf('top left')]=255
            [IO.File]::WriteAllBytes($src,$bytes)
        }else{[IO.File]::WriteAllText($src,$case)}
        & $Cli write $src $dst 2>$null >$null
        if($LASTEXITCODE -le 0 -or (Get-FileHash $dst).Hash -ne $hash){throw "unsafe write $i, exit $LASTEXITCODE"}
    }
    if(Get-ChildItem $dir -Filter '*.tmp'){throw 'temporary file left behind'}
    [IO.File]::WriteAllText($src,$good.Replace('"version": 1','"vers\u0069on": 1, "other": "\ud83d\ude00"'),[Text.UTF8Encoding]::new($true))
    & $Cli read $src >$null
    if($LASTEXITCODE){throw 'valid BOM and Unicode escape'}
    "$i invalid inputs rejected, destination intact, Unicode accepted"
} finally {
    Remove-Item -LiteralPath $dir.FullName -Recurse -Force
}
