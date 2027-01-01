param([string]$InputFile,[string]$Results)
$ErrorActionPreference='Stop'
function Run-Codec([string]$Tool,[string]$Action,[string]$Source,[string]$Target){
    $info=New-Object Diagnostics.ProcessStartInfo
    $info.FileName=$Tool
    $info.Arguments="$Action $Source $Target"
    $info.UseShellExecute=$false
    $info.CreateNoWindow=$true
    $info.RedirectStandardOutput=$true
    $clock=[Diagnostics.Stopwatch]::StartNew()
    $proc=[Diagnostics.Process]::Start($info)
    $output=$proc.StandardOutput.ReadToEnd()
    $proc.WaitForExit()
    $clock.Stop()
    if($proc.ExitCode -ne 0){throw "$Tool $Action $output"}
    $proc.Dispose()
    return $clock.Elapsed.TotalMilliseconds
}
function Compare-Bytes([string]$a,[string]$b){
    & "$env:SystemRoot\System32\fc.exe" /b $a $b >$null
    if($LASTEXITCODE){throw 'bytes'}
}
$tools=@("$PSScriptRoot\ref\lead81.exe","$PSScriptRoot\lead81.exe")
$source=[IO.File]::OpenRead((Resolve-Path -LiteralPath $InputFile).Path)
try{
    foreach($size in 65536,524288){
        $v=New-Object byte[] $size
        $source.Position=0
        if($source.Read($v,0,$size) -ne $size){throw 'short sample'}
        [IO.File]::WriteAllBytes("$PSScriptRoot\short.bin",$v)
        $rows=foreach($i in -2..23){
            foreach($k in 0,1){
                $arm=($i -band 1) -bxor $k
                $ms1=Run-Codec $tools[$arm] pack short.bin "$arm.ag3"
                $ms2=Run-Codec $tools[$arm] unpack "$arm.ag3" "$arm.bin"
                [pscustomobject]@{trial=$i;arm=$arm;bytes=(Get-Item "$arm.ag3").Length;pack_ms=$ms1;unpack_ms=$ms2}
            }
            Compare-Bytes 0.ag3 1.ag3
            Compare-Bytes short.bin 0.bin
            Compare-Bytes short.bin 1.bin
            Remove-Item -LiteralPath '0.ag3','1.ag3','0.bin','1.bin'
        }
        $rows|Export-Csv -NoTypeInformation -Encoding ascii "$Results/short-$size.csv"
        Remove-Item -LiteralPath 'short.bin'
    }
}finally{$source.Dispose()}
