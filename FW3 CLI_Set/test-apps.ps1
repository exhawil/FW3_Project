#requires -Version 7.2
param([string]$Control = "$PSScriptRoot/build/release/Release/fw3-control.exe")
$ErrorActionPreference = 'Stop'
function Invoke-Probe([string]$Exe, [string[]]$Arguments, [string]$Text = '', [byte[]]$Binary = $null) {
    $p = [Diagnostics.Process]::new()
    $buffer = [IO.MemoryStream]::new()
    try {
        $s = $p.StartInfo
        $s.FileName = $Exe
        $s.UseShellExecute = $false
        $s.CreateNoWindow = $true
        $s.RedirectStandardInput = $s.RedirectStandardOutput = $s.RedirectStandardError = $true
        foreach ($arg in $Arguments) { $s.ArgumentList.Add($arg) }
        if (!$p.Start()) { throw "Cannot start $Exe" }
        $output = $p.StandardOutput.BaseStream.CopyToAsync($buffer)
        $errorText = $p.StandardError.ReadToEndAsync()
        if ($Text) { $Binary=[Text.Encoding]::UTF8.GetBytes($Text) }
        if ($Binary) {
            $write=$p.StandardInput.BaseStream.WriteAsync($Binary,0,$Binary.Length)
            if (!$write.Wait(15000)) { $p.Kill($true); throw "Input timeout $Exe" }
        }
        $p.StandardInput.Close()
        if (!$p.WaitForExit(15000)) { $p.Kill($true); throw "Timeout $Exe $Arguments" }
        $output.GetAwaiter().GetResult()
        [pscustomobject]@{ Code=$p.ExitCode; Data=[Convert]::ToBase64String($buffer.ToArray()); Err=$errorText.Result }
    } finally { $buffer.Dispose(); $p.Dispose() }
}
function Assert-Same($a,$b) {
    if ($a.Code -ne $b.Code -or $a.Data -cne $b.Data -or $a.Err -cne $b.Err) { throw "Mismatch $($a.Code) $($b.Code) $($a.Err) $($b.Err)" }
}
$apps = @((& $Control apps | ConvertFrom-Json))
if ($LASTEXITCODE -or $apps.Count -ne 16 -or ($apps.id | Sort-Object -Unique).Count -ne $apps.Count) { throw 'Invalid catalog' }
$paths = @{}
foreach ($app in $apps) {
    if (!$app.path) { Write-Warning "Missing $($app.id)"; continue }
    $paths[$app.id]=$app.path
    $via = Invoke-Probe $Control run,$app.id,--help
    if ($app.id -eq 'systeminfo' -and $via.Code -eq 5 -and !$via.Data -and $via.Err -match 'administrator') { 'systeminfo requires elevation'; continue }
    Assert-Same $via (Invoke-Probe $app.path --help)
    if ($via.Code -or !$via.Data) { throw "Help failed $($app.id)" }
    "$($app.id) OK"
}
foreach ($bad in @(@('run','..\fw3','--help'),@('run','imageview'))) {
    $r=Invoke-Probe $Control $bad
    if (!$r.Code -or $r.Data -or !$r.Err) { throw 'Invalid command accepted' }
}
$dir=New-Item -ItemType Directory -Path (Join-Path $PSScriptRoot "build/연동 $([guid]::NewGuid())")
try {
    $media="$PSScriptRoot/../FW3 MediaPlay/build/Release/fw3media.exe"
    if (Test-Path $media) {
        $wav=Join-Path $dir '짧은 무음.wav'
        # PCM, 16 kHz, mono, 100 ms of silence.
        $header=[Convert]::FromHexString('52494646A40C000057415645666D74201000000001000100803E0000007D00000200100064617461800C0000')
        [IO.File]::WriteAllBytes($wav,($header+[byte[]]::new(3200)))
        $batch=Invoke-Probe $media @('info-list',$wav,(Join-Path $dir 'missing.wav'),$wav)
        $lines=[Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($batch.Data)).Trim() -split '\r?\n'
        if ($batch.Code -ne 1 -or !$batch.Err -or $lines.Count -ne 3) { throw 'Wrong batch result' }
        $items=@($lines | ForEach-Object { ConvertFrom-Json $_ })
        if ($items[0].path -cne $wav -or $items[0].info.tracks[0].sampleRate -ne 16000 -or
            $null -ne $items[1].info -or !$items[1].error -or $lines[0] -cne $lines[2]) { throw 'Wrong batch order or metadata' }
    }
    $wsl="$PSScriptRoot/../FW3 WSL2/build/Release/fw3wsl.exe"
    if (Test-Path $wsl) {
        $settings=Invoke-Probe $wsl @('settings','--json')
        $values=[Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($settings.Data)) | ConvertFrom-Json
        foreach ($key in 'mode','vram','outputFolder') {
            $cmd=if ($key -eq 'outputFolder') { 'output-folder' } else { $key }
            $single=Invoke-Probe $wsl @($cmd)
            if ($settings.Code -or $single.Code -or $values.$key -cne [Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($single.Data)).TrimEnd()) {
                throw "WSL settings mismatch ($key)"
            }
        }
    }
    $text="$PSScriptRoot/../FW3 DocEdit/build/Release/fw3text.exe"
    if (Test-Path $text) {
        $edge=Join-Path $dir '경계.txt'
        # Split CRLF at byte 16384 and a Korean query at the next block boundary.
        $body=('x'*16383)+"`r`n"+('y'*16380)+"한글🐱한글`rAaAA`n한글"
        [IO.File]::WriteAllText($edge,$body,[Text.UTF8Encoding]::new($true))
        $cat=Invoke-Probe $text @('cat',$edge)
        if ($cat.Code -or $cat.Data -cne [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($body))) { throw 'UTF-8 stream changed' }
        $hit=Invoke-Probe $text @('find','--query','한글',$edge)
        $expected="2`t16381`n2`t16385`n4`t1`n"
        if ($hit.Code -or [Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($hit.Data)) -cne $expected) { throw 'Wrong UTF-16 offsets' }
        $hit=Invoke-Probe $text @('find','--query','aa',$edge)
        if ($hit.Code -or [Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($hit.Data)) -cne "3`t1`n3`t3`n") { throw 'Overlapping matches' }
        [IO.File]::WriteAllBytes($edge,([Text.Encoding]::UTF8.GetBytes($body)+[byte]255))
        $bad=Invoke-Probe $text @('cat','--encoding','utf8',$edge)
        if (!$bad.Code -or $bad.Data -or !$bad.Err) { throw 'Invalid UTF-8 produced partial output' }
    }
    $search="$PSScriptRoot/../FW3 Search/build/fw3search-cli.exe"
    if (Test-Path $search) {
        $rows="0000`t한글.JPG`r`n03`t한글.txt`n18446744073709551615`t한글.png"
        $r=Invoke-Probe $search @('catalog-filter','한글','jpg,png') $rows
        if ($r.Code -or [Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($r.Data)) -cne "0`n18446744073709551615`n") { throw 'Invalid catalog IDs' }
        $r=Invoke-Probe $search @('catalog-filter','','') "18446744073709551616`ta.txt"
        if (!$r.Code -or $r.Data -or !$r.Err) { throw 'Overflowing ID accepted' }
    }
    $guard="$PSScriptRoot/../FW3 Guard/build/release/Release/fw3guard.exe"
    if (Test-Path $guard) {
        $settings=& $guard settings --json | ConvertFrom-Json
        if ($LASTEXITCODE) { throw 'Guard settings unavailable' }
        foreach ($name in 'dpi','detection','compatibility','allowlist','youtube ads','youtube hide-shorts') {
            $command=$name.Split(' ')
            $single=& $guard @command status
            $value=switch ($name) {
                'youtube ads' { $settings.youtube.ads }
                'youtube hide-shorts' { $settings.youtube.hideShorts }
                default { $settings.$name }
            }
            if ($LASTEXITCODE -or $single -notin 'on','off' -or $value -isnot [bool] -or ($single -eq 'on') -ne $value) {
                throw "Guard settings disagree for $name"
            }
        }
    }
    if ($paths.design) {
        $design=Invoke-Probe $Control @('run','design','new')
        if ($design.Code -or !$design.Data) { throw 'No design document' }
        $json=[Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($design.Data))
        $read=Invoke-Probe $Control @('run','design','read','-') $json
        Assert-Same $read (Invoke-Probe $paths.design @('read','-') $json)
        if ($read.Code -or !$read.Data) { throw 'Cannot read design JSON from stdin' }
        $localDesign="$PSScriptRoot/../FW3 Design/build/Release/fw3design-cli.exe"
        if (Test-Path $localDesign) {
            $dest=Join-Path $dir '새 도면.json'
            $saved=Invoke-Probe $localDesign @('write','-',$dest) $json
            if ($saved.Code -or !$saved.Data) { throw 'Design write failed' }
            $printed=[Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($saved.Data))
            if ($printed.Replace("`r`n","`n") -cne [IO.File]::ReadAllText($dest)) { throw 'Design file and stdout differ' }
        }
    }
    if ($paths.docedit -and $paths.textview) {
        $file=Join-Path $dir '한글 & spaces.txt'
        $query='a"b\'
        $body="가나다 $query 🐱" + [Environment]::NewLine + ('테스트 '*50000)
        $write=Invoke-Probe $Control @('run','docedit','write',$file) $body
        if ($write.Code -or [IO.File]::ReadAllText($file) -cne $body) { throw "Write failed $($write.Err)" }
        $cat=Invoke-Probe $Control @('run','docedit','cat',$file)
        Assert-Same $cat (Invoke-Probe $paths.textview @('cat',$file))
        if ($cat.Code -or !$cat.Data) { throw 'Empty text' }
        $find=@('find','--query',$query,'--match-case','--',$file)
        $match=Invoke-Probe $Control (@('run','textview')+$find)
        if ($match.Code -or !$match.Data) { throw 'Quoted query failed' }
        $doc="$PSScriptRoot/../FW3 DocEdit/build/Release/fw3docedit.exe"
        if (Test-Path $doc) { Assert-Same $match (Invoke-Probe $doc $find) }
        Assert-Same (Invoke-Probe $Control @('run','textview','cat',"$file.missing")) (Invoke-Probe $paths.textview @('cat',"$file.missing"))
    }
    $edit="$PSScriptRoot/../FW3 ImageEdit/build/Release/fw3imgedit.exe"
    $view="$PSScriptRoot/../FW3 ImageView/build/Release/fw3image.exe"
    if ((Test-Path $edit) -and (Test-Path $view)) {
        $project=Join-Path $dir '레이어.fw3edit'
        $show=Join-Path $dir '재생.fw3show'
        $stroke='stroke:16:FF167B72:20,30;70,30'
        $created=Invoke-Probe $edit @('new','97','65','80804020',$project,'layer-add:연동',$stroke)
        if ($created.Code) { throw $created.Err }
        $created=Invoke-Probe $edit @('show-create','97','65','80804020',$show,'-','180') "$stroke`n"
        if ($created.Code) { throw $created.Err }
        foreach ($doc in $project,$show) {
            $export=Invoke-Probe $edit @('export',$doc,"$doc.png")
            if ($export.Code) { throw $export.Err }
            $result=Invoke-Probe $edit @('preview',$doc,'200','200')
            Assert-Same $result (Invoke-Probe $view @('preview',"$doc.png",'200','200'))
            $raw=[Convert]::FromBase64String($result.Data)
            if ($result.Code -or $raw.Length -ne (16+97*65*4) -or [BitConverter]::ToString($raw,16,4) -ne '10-20-40-80') {
                throw 'Project dimensions or premultiplied alpha changed'
            }
            $small=Invoke-Probe $edit @('preview',$doc,'48','32')
            $raw=[Convert]::FromBase64String($small.Data)
            if ($small.Code -or [BitConverter]::ToUInt32($raw,4) -ne 48 -or [BitConverter]::ToUInt32($raw,8) -ne 32) {
                throw 'Project thumbnail does not fit bounds'
            }
        }
    }
    if ($paths.imageedit -and $paths.imageview) {
        $png=Join-Path $dir '그림 1.png'
        $new=Invoke-Probe $Control @('run','imageedit','new','96','64','FF00FF',$png)
        if ($new.Code) { throw $new.Err }
        $preview=@('preview',$png,'48','32')
        $r=Invoke-Probe $Control (@('run','imageview')+$preview)
        Assert-Same $r (Invoke-Probe $paths.imageview $preview)
        if ($r.Code -or !$r.Data) { throw 'Empty preview' }
        if ($paths.compress) {
            $zip=Join-Path $dir '압축 목록.zip'
            Compress-Archive -LiteralPath $png -DestinationPath $zip
            $image="$PSScriptRoot/../FW3 ImageView/build/Release/fw3image.exe"
            $compress="$PSScriptRoot/../FW3 Compress/build/Release/fw3.exe"
            $old=$env:FW3_COMPRESS_CLI
            try {
                if ((Test-Path $image) -and (Test-Path $compress)) {
                    $env:FW3_COMPRESS_CLI=(Resolve-Path $compress).Path
                    $page=Invoke-Probe $image @('info',$zip,'--page','1')
                    $expected=Invoke-Probe $image $preview
                    if ($expected.Code -or !$expected.Data) { throw 'Local preview failed' }
                    Assert-Same $expected (Invoke-Probe $image @('preview',$zip,'48','32','--page','1'))
                    Assert-Same $expected (Invoke-Probe $image @('preview',$zip,'48','32','--entry','그림 1.png'))
                    $bytes=[IO.File]::ReadAllBytes($png)
                    $request=@('preview','--stdin','48','32','--bytes',"$($bytes.Length)")
                    Assert-Same $expected (Invoke-Probe $image $request -Binary $bytes)
                    $short=Invoke-Probe $image $request -Binary $bytes[0..3]
                    if ($short.Code -ne 1 -or $short.Data -or !$short.Err) { throw 'Incomplete preview accepted' }
                    $bad=Invoke-Probe $image @('preview','--stdin','48','32','--bytes','104857601')
                    if ($bad.Code -ne 2 -or $bad.Data -or !$bad.Err) { throw 'Oversized preview accepted' }
                } else { $page=Invoke-Probe $Control @('run','imageview','info',$zip,'--page','1') }
                if ($page.Code) { throw $page.Err }
                $info=[Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($page.Data)) | ConvertFrom-Json
                if ($info.width -ne 96 -or $info.height -ne 64 -or $info.name -cne '그림 1.png') { throw 'Wrong archive page' }
            } finally { $env:FW3_COMPRESS_CLI=$old }
        }
    }
} finally { Remove-Item -LiteralPath $dir.FullName -Recurse -Force }
'CLI integration passed'
