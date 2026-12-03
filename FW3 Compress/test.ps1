$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.IO.Compression
$test=Join-Path $PSScriptRoot 'test-data'
if(Test-Path $test){throw 'test-data already exists; move it before running tests.'}
New-Item -ItemType Directory -Force "$test\source\한글\empty", "$test\archives" | Out-Null
[IO.File]::WriteAllText("$test\source\한글\hello.txt",'hello world')
[IO.File]::WriteAllBytes("$test\source\zero.bin",[byte[]]@())
$fw3=Join-Path $PSScriptRoot 'fw3.exe'
& $fw3 compress "$test\source" --output "$test\roundtrip.zip" --threads 4
if($LASTEXITCODE){throw 'Compression failed'}
& $fw3 extract "$test\roundtrip.zip" --output "$test\roundtrip" --threads 4
if($LASTEXITCODE){throw 'Extraction failed'}
if([IO.File]::ReadAllText("$test\roundtrip\source\한글\hello.txt") -ne 'hello world'){throw 'Round trip failed'}
if(!(Test-Path "$test\roundtrip\source\한글\empty") -or (Get-Item "$test\roundtrip\source\zero.bin").Length -ne 0){throw 'Empty file or folder failed'}
$scenarios=@(
 @{Name='one';Entries=@('dir/a.txt');Expected='dir/a.txt'},
 @{Name='files';Entries=@('a.txt','b.txt');Expected='files/a.txt'},
 @{Name='two';Entries=@('a/f.txt','b/f.txt');Expected='two/a/f.txt'},
 @{Name='mixed';Entries=@('a/f.txt','root.txt');Expected='mixed/a/f.txt'}
)
foreach($s in $scenarios){
 $path=Join-Path "$test\archives" ($s.Name+'.zip');$f=[IO.File]::Open($path,[IO.FileMode]::CreateNew);$z=[IO.Compression.ZipArchive]::new($f,[IO.Compression.ZipArchiveMode]::Create)
 foreach($name in $s.Entries){$entry=$z.CreateEntry($name);$writer=[IO.StreamWriter]::new($entry.Open());$writer.Write('test');$writer.Dispose()};$z.Dispose();$f.Dispose()
 $out=Join-Path $test $s.Name;& $fw3 extract $path --output $out;if($LASTEXITCODE){throw "Failed $($s.Name)"};if(!(Test-Path (Join-Path $out $s.Expected))){throw "Wrong root rule: $($s.Name)"}
}
$path=Join-Path $test 'unsafe.zip';$f=[IO.File]::Open($path,[IO.FileMode]::CreateNew);$z=[IO.Compression.ZipArchive]::new($f,[IO.Compression.ZipArchiveMode]::Create);$entry=$z.CreateEntry('../escape.txt');$entry.Open().Dispose();$z.Dispose();$f.Dispose()
& $fw3 extract $path --output "$test\unsafe-output" 2>$null
if($LASTEXITCODE -eq 0 -or (Test-Path "$test\escape.txt")){throw 'Unsafe path was not rejected'}
$selected=Join-Path $test 'selected'
& $fw3 extract "$test\archives\two.zip" --output $selected --include a --threads 64
if($LASTEXITCODE -or !(Test-Path "$selected\two\a\f.txt") -or (Test-Path "$selected\two\b")){
 throw 'Selected folder extraction failed'
}
[IO.File]::WriteAllText("$selected\two\a\f.txt",'keep')
& $fw3 extract "$test\archives\two.zip" --output $selected --include a --on-conflict skip
if($LASTEXITCODE -or [IO.File]::ReadAllText("$selected\two\a\f.txt") -ne 'keep'){
 throw 'Skipping all selected files failed'
}
& $fw3 compress "$test\source\zero.bin" --output "$test\invalid.zip" --threads 2x 2>$null
if(!$LASTEXITCODE -or (Test-Path "$test\invalid.zip")){throw 'Malformed thread count accepted'}
# Exercise several numbered parts, including a selection opened from the second part.
$volumeInput=New-Item -ItemType Directory "$test\volumes"
$payload=[byte[]]::new(160KB)
[Random]::new(543).NextBytes($payload)
[IO.File]::WriteAllBytes("$volumeInput\payload.bin",$payload)
[IO.File]::WriteAllText("$volumeInput\omit.txt",'omit')
foreach($format in 'zip','7z'){
    $base="$test\volume-set.$format"
    & $fw3 compress $volumeInput --output $base --volume-size 65536
    if($LASTEXITCODE -or (Get-Item "$base.001").Length -ne 65536 -or !(Test-Path "$base.003")){throw "Split $format creation failed"}
    $dest="$test\unpacked-$format"
    & $fw3 extract "$base.002" --output $dest --include volumes/payload.bin
    if($LASTEXITCODE -or (Test-Path "$dest\volumes\omit.txt") -or
        (Get-FileHash "$dest\volumes\payload.bin").Hash -ne (Get-FileHash "$volumeInput\payload.bin").Hash){throw "Split $format selection failed"}
    Move-Item -LiteralPath "$base.003" -Destination "$base.held"
    & $fw3 list "$base.001" 2>$null
    if(!$LASTEXITCODE){throw "Incomplete $format accepted"}
}
# The extension should not decide whether a ZIP member is stored or deflated.
foreach($sample in @(@('noise.txt',0),@('repeat.jpg',8),@('mixed.bin',8))){
    $name,$method=$sample
    $bytes=[byte[]]::new(2MB)
    if($name -ne 'repeat.jpg'){
        [Random]::new(3408).NextBytes($bytes)
        if($name -eq 'mixed.bin'){[Array]::Clear($bytes,1MB,1MB)}
    }
    $source=Join-Path $test $name
    [IO.File]::WriteAllBytes($source,$bytes)
    & $fw3 compress $source --output "$source.zip"
    if($LASTEXITCODE){throw "Adaptive compression failed for $name"}
    $reader=[IO.BinaryReader]::new([IO.File]::OpenRead("$source.zip"))
    try {
        if($reader.ReadUInt32() -ne 0x04034b50){throw 'ZIP header missing'}
        $reader.BaseStream.Position=8
        if($reader.ReadUInt16() -ne $method){throw "Wrong ZIP method for $name"}
    } finally {$reader.Dispose()}
    & $fw3 extract "$source.zip" --output "$test\adaptive"
    if($LASTEXITCODE -or (Get-FileHash $source).Hash -ne (Get-FileHash "$test\adaptive\$name\$name").Hash){throw "Adaptive round trip failed for $name"}
}
# Two exact matches and a different file with the same size and sample bytes.
$copies=New-Item -ItemType Directory "$test\copies"
$content=[byte[]]::new(2MB+3)
[Array]::Copy($payload,$content,$payload.Length)
foreach($name in 'a.bin','b.bin'){[IO.File]::WriteAllBytes("$copies\$name",$content)}
$content[700KB]=43
[IO.File]::WriteAllBytes("$copies\c.bin",$content)
& $fw3 compress $copies --output "$test\copies.zip"
if($LASTEXITCODE){throw 'Duplicate group failed'}
& $fw3 extract "$test\copies.zip" --output "$test\checked"
foreach($name in 'a.bin','b.bin','c.bin'){
    if((Get-FileHash "$copies\$name").Hash -ne (Get-FileHash "$test\checked\copies\$name").Hash){throw 'Incorrect duplicate payload'}
}
# A changed file with identical length and mtime still needs fresh compressed bytes.
$before=(Get-FileHash "$test/copies.zip").Hash
$oldTime=(Get-Item "$copies/c.bin").LastWriteTimeUtc
$content[701KB]=77
[IO.File]::WriteAllBytes("$copies/c.bin",$content)
[IO.File]::SetLastWriteTimeUtc("$copies/c.bin",$oldTime)
Remove-Item -LiteralPath "$copies/b.bin"
[IO.File]::WriteAllText("$copies/new.txt",'new')
$log=& $fw3 compress $copies --output "$test/copies.zip" --incremental
if($LASTEXITCODE -or $log -notcontains 'Reused ZIP entries: 1' -or (Get-FileHash "$test/copies_1.zip").Hash -ne $before){throw 'Incremental backup or reuse failed'}
& $fw3 extract "$test/copies.zip" --output "$test/updated"
if($LASTEXITCODE -or (Test-Path "$test/updated/copies/b.bin")){throw 'Incremental snapshot mismatch'}
foreach($f in Get-ChildItem $copies -File){
    if((Get-FileHash $f.FullName).Hash -ne (Get-FileHash "$test/updated/copies/$($f.Name)").Hash){throw 'Incorrect incremental update'}
}
# A non-aligned final group also round trips with a standard ZIP reader.
$large="$test/indexed.bin"
$stream=[IO.File]::Create($large)
try {$stream.SetLength(33MB+17);$stream.Position=8MB;$stream.WriteByte(73)}finally{$stream.Dispose()}
& $fw3 compress $large --output "$test/indexed.zip"
if($LASTEXITCODE){throw 'Indexed compression failed'}
& $fw3 extract "$test/indexed.zip" --threads 4 --output "$test/groups"
if($LASTEXITCODE -or (Get-FileHash $large).Hash -ne (Get-FileHash "$test/groups/indexed/indexed.bin").Hash){throw 'Restart group mismatch'}
& $fw3 compress $large --incremental --output "$test/indexed.zip"
if($LASTEXITCODE){throw 'Indexed reuse failed'}
& $fw3 extract "$test/indexed.zip" --threads 4 --output "$test/group-copy"
if($LASTEXITCODE -or (Get-FileHash $large).Hash -ne (Get-FileHash "$test/group-copy/indexed/indexed.bin").Hash){throw 'Copied restart group mismatch'}
# The ordinary 7z writer supports both Copy and LZMA2 with no external CLI.
foreach($level in 0,9) {
    $archive="$test/regular-level-$level.7z"
    & $fw3 compress "$test/source" --output $archive --level $level
    if($LASTEXITCODE -or !(Test-Path -LiteralPath $archive)){throw "Single 7z level $level failed"}
    $out="$test/regular-level-$level"
    & $fw3 extract $archive --output $out
    if($LASTEXITCODE -or !(Test-Path "$out/source/한글/empty" -PathType Container) -or
        (Get-FileHash "$out/source/한글/hello.txt").Hash -ne (Get-FileHash "$test/source/한글/hello.txt").Hash){
        throw "Single 7z level $level restore failed"
    }
}
# Different sample buckets require multiple 7z updates before byte splitting.
$mixedSet=New-Item -ItemType Directory "$test/solid sets"
$empty=New-Item -ItemType Directory "$mixedSet/빈 폴더"
[IO.File]::WriteAllText("$mixedSet/한글.txt",('plain text '*2048))
[IO.File]::WriteAllBytes("$mixedSet/random.bin",$payload)
& $fw3 compress $mixedSet --volume-size 32768 --output "$test/solid.7z"
if($LASTEXITCODE){throw 'Grouped 7z creation failed'}
& $fw3 extract "$test/solid.7z.001" --output "$test/solid-restored"
if($LASTEXITCODE -or !(Test-Path "$test/solid-restored/solid sets/빈 폴더" -PathType Container)){throw 'Grouped 7z lost directory'}
foreach($f in Get-ChildItem $mixedSet -File) {
    if((Get-FileHash $f.FullName).Hash -ne (Get-FileHash "$test/solid-restored/solid sets/$($f.Name)").Hash){throw 'Grouped 7z content mismatch'}
}
# Test repeat extraction with the archive decoder and the native ZIP reader.
foreach($kind in 'zip','7z'){
    $src=New-Item -ItemType Directory "$test/change-$kind"
    foreach($name in 'same','different','missing'){[IO.File]::WriteAllText("$src/$name.txt",$name)}
    $zip="$test/change-$kind.$kind";$volume=@()
    if($kind -eq '7z'){$volume=@('--volume-size','2048')}
    & $fw3 compress $src --output $zip @volume
    if($LASTEXITCODE){throw 'Prepare changed set'}
    if($kind -eq '7z'){$zip+='.001'}
    $out="$test/change-out-$kind";& $fw3 extract $zip --output $out
    if($LASTEXITCODE){throw 'Initial extraction'}
    $folder=Join-Path $out $src.Name
    $sentinel=[DateTime]::UtcNow.AddDays(-4)
    [IO.File]::SetLastWriteTimeUtc("$folder/same.txt",$sentinel)
    [IO.File]::WriteAllText("$folder/different.txt",'DIFFERENT')
    Remove-Item -LiteralPath "$folder/missing.txt"
    & $fw3 extract $zip --output $out --changed-only --on-conflict overwrite
    if($LASTEXITCODE -or [IO.File]::GetLastWriteTimeUtc("$folder/same.txt") -ne $sentinel){throw 'Identical destination rewritten'}
    foreach($f in Get-ChildItem $src -File){if((Get-FileHash "$folder/$($f.Name)").Hash -ne (Get-FileHash $f.FullName).Hash){throw 'Changed extraction mismatch'}}
}
# Restore either a missing tail or a same-length corrupt middle part; two losses must fail.
foreach($type in 'zip','7z'){
    $set="$test/rescue.$type"
    & $fw3 compress $mixedSet --volume-size 32768 --output $set --recovery
    if($LASTEXITCODE){throw 'Create recovery set'}
    $parts=@(Get-ChildItem "$set.*" | Where-Object {$_.Extension -match '^\.\d+$'} | Sort-Object Name)
    $last=$parts[-1].FullName;$lastHash=(Get-FileHash $last).Hash
    Remove-Item -LiteralPath $last
    & $fw3 repair "$set.fw3rec"
    if($LASTEXITCODE -or (Get-FileHash $last).Hash -ne $lastHash){throw 'Missing volume recovery'}
    $mid=$parts[1].FullName;$midHash=(Get-FileHash $mid).Hash
    $data=[IO.File]::ReadAllBytes($mid);$data[1]=$data[1] -bxor 1;[IO.File]::WriteAllBytes($mid,$data)
    & $fw3 repair "$set.fw3rec" --on-conflict overwrite
    if($LASTEXITCODE -or (Get-FileHash $mid).Hash -ne $midHash){throw 'Corrupt volume recovery'}
    Remove-Item -LiteralPath $last,$mid
    & $fw3 repair "$set.fw3rec" 2>$null
    if(!$LASTEXITCODE -or (Test-Path $last) -or (Test-Path $mid)){throw 'Double loss mishandled'}
}
# A repeated incremental build may use the journal. Match decisions must remain
# correct when the source size/time stay constant or the base is replaced.
$j=New-Item -ItemType Directory "$test/journal-input"
[IO.File]::WriteAllText("$j/one.txt",'AAAA')
[IO.File]::WriteAllText("$j/two.txt",'BBBB')
$jzip="$test/journal.zip"
& $fw3 compress $j --output $jzip --incremental
if($LASTEXITCODE){throw 'Journal baseline failed'}
$stamp=[IO.File]::GetLastWriteTimeUtc("$j/one.txt")
[IO.File]::WriteAllText("$j/one.txt",'CCCC')
[IO.File]::SetLastWriteTimeUtc("$j/one.txt",$stamp)
$msg=& $fw3 compress $j --output $jzip --incremental
if($LASTEXITCODE -or $msg -notcontains 'Reused ZIP entries: 1'){throw 'Journal reused changed contents'}
Copy-Item -LiteralPath "$test/journal_1.zip" -Destination $jzip -Force
$msg=& $fw3 compress $j --output $jzip --incremental
if($LASTEXITCODE -or $msg -notcontains 'Reused ZIP entries: 1'){throw 'Replaced base was trusted'}
& $fw3 extract $jzip --output "$test/journal-out"
if($LASTEXITCODE -or [IO.File]::ReadAllText("$test/journal-out/journal-input/one.txt") -ne 'CCCC'){throw 'Journal content mismatch'}
# A generated wrapper can have exactly the same name as a source file left
# next to its ZIP. Both native ZIP and the split reader must use conflict policy.
foreach($kind in 'zip','7z') {
    $case=(New-Item -ItemType Directory "$test/wrapper-$kind").FullName
    $song=Join-Path $case "Singer  - One & Two's   4k (Live).opus"
    $base="$song.$kind"
    [IO.File]::WriteAllText($song,'original recording')
    $hash=(Get-FileHash -LiteralPath $song).Hash
    $extra=@();if($kind -eq '7z'){$extra=@('--volume-size','128')}
    & $fw3 compress $song --output $base @extra
    if($LASTEXITCODE){throw 'Wrapper fixture creation failed'}
    if($kind -eq '7z'){$base+='.001'}
    [IO.File]::WriteAllText($song,'keep my current data')
    & $fw3 extract $base --on-conflict skip
    if($LASTEXITCODE -or [IO.File]::ReadAllText($song) -ne 'keep my current data'){throw 'Wrapper conflict skip failed'}
    & $fw3 extract $base --on-conflict overwrite
    if($LASTEXITCODE -or (Get-FileHash -LiteralPath $song).Hash -ne $hash){throw 'Wrapper conflict overwrite failed'}
}
# Drag selections keep archive-relative paths only in private staging.
$manifest="$test/drag-selection.txt"
[IO.File]::WriteAllText($manifest,"source/한글`n",[Text.UTF8Encoding]::new($false))
& $fw3 extract "$test/roundtrip.zip" --output "$test/staged" --drag-selection $manifest
if($LASTEXITCODE -or !(Test-Path "$test/staged/source/한글/empty" -PathType Container) -or
    (Test-Path "$test/staged/source/zero.bin") -or (Get-FileHash "$test/staged/source/한글/hello.txt").Hash -ne
    (Get-FileHash "$test/source/한글/hello.txt").Hash){throw 'Incorrect staged selection'}
Write-Host 'All tests passed.'    
