param([switch]$InterruptedWork)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.IO.Compression
$test=Join-Path $PSScriptRoot 'test-data'
if(Test-Path $test){throw 'test-data already exists; move it before running tests.'}
New-Item -ItemType Directory -Force "$test\source\한글\empty", "$test\archives" | Out-Null
[IO.File]::WriteAllText("$test\source\한글\hello.txt",'hello world')
[IO.File]::WriteAllBytes("$test\source\zero.bin",[byte[]]@())
$originalTime=[datetime]::new(2020,2,3,4,5,7,[DateTimeKind]::Utc).AddTicks(1234567)
[IO.File]::SetLastWriteTimeUtc("$test\source\한글\hello.txt",$originalTime)
[IO.Directory]::SetLastWriteTimeUtc("$test\source\한글\empty",$originalTime)
$fw3=Join-Path $PSScriptRoot 'fw3.exe'
& $fw3 compress "$test\source" --output "$test\roundtrip.zip" --threads 4
if($LASTEXITCODE){throw 'Compression failed'}
& $fw3 extract "$test\roundtrip.zip" --output "$test\roundtrip" --threads 4
if($LASTEXITCODE){throw 'Extraction failed'}
if([IO.File]::ReadAllText("$test\roundtrip\source\한글\hello.txt") -ne 'hello world'){throw 'Round trip failed'}
if(!(Test-Path "$test\roundtrip\source\한글\empty") -or (Get-Item "$test\roundtrip\source\zero.bin").Length -ne 0){throw 'Empty file or folder failed'}
if([IO.File]::GetLastWriteTimeUtc("$test\roundtrip\source\한글\hello.txt") -ne $originalTime -or
   [IO.Directory]::GetLastWriteTimeUtc("$test\roundtrip\source\한글\empty") -ne $originalTime){throw 'ZIP modification time lost'}
& $fw3 test "$test\roundtrip.zip"
if($LASTEXITCODE){throw 'Valid ZIP failed integrity check'}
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
& $fw3 test "$test/indexed.zip"
if($LASTEXITCODE){throw 'Valid indexed ZIP failed integrity check'}
& $fw3 extract "$test/indexed.zip" --threads 4 --output "$test/groups"
if($LASTEXITCODE -or (Get-FileHash $large).Hash -ne (Get-FileHash "$test/groups/indexed/indexed.bin").Hash){throw 'Restart group mismatch'}
$indexed="$test/indexed.zip"
$indexedHash=(Get-FileHash -LiteralPath $indexed).Hash
$indexedTime=[IO.File]::GetLastWriteTimeUtc($indexed)
$unchanged=& $fw3 compress $large --incremental --output $indexed
if($LASTEXITCODE -or !($unchanged -match '^Unchanged:') -or (Test-Path "$test/indexed_1.zip") -or
   [IO.File]::GetLastWriteTimeUtc($indexed) -ne $indexedTime -or (Get-FileHash -LiteralPath $indexed).Hash -ne $indexedHash){throw 'Unchanged indexed ZIP was rewritten'}
$extra="$test/indexed-new.txt"
[IO.File]::WriteAllText($extra,'new member forces an incremental rebuild')
$updated=& $fw3 compress $large $extra --incremental --output $indexed
if($LASTEXITCODE -or $updated -notcontains 'Reused ZIP entries: 1'){throw 'Indexed reuse failed'}
& $fw3 extract "$test/indexed.zip" --threads 4 --output "$test/group-copy"
if($LASTEXITCODE -or (Get-FileHash $large).Hash -ne (Get-FileHash "$test/group-copy/indexed/indexed.bin").Hash){throw 'Copied restart group mismatch'}
# The ordinary 7z writer supports both Copy and LZMA2 with no external CLI.
foreach($level in 0,9) {
    $archive="$test/regular-level-$level.7z"
    & $fw3 compress "$test/source" --output $archive --level $level
    if($LASTEXITCODE -or !(Test-Path -LiteralPath $archive)){throw "Single 7z level $level failed"}
    & $fw3 test $archive
    if($LASTEXITCODE){throw "Valid 7z level $level failed integrity check"}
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

# A regular extraction manifest can exceed the command-line limit and retains the wrapper folder.
$many="$test/many.zip"
$container=[IO.File]::Open($many,[IO.FileMode]::CreateNew)
$archive=[IO.Compression.ZipArchive]::new($container,[IO.Compression.ZipArchiveMode]::Create)
$paths=@(1..520 | ForEach-Object { '선택/{0:D4}-{1}.txt' -f $_,('long-name-'*8) })
try {
    foreach($path in $paths){$archive.CreateEntry($path).Open().Dispose()}
    $archive.CreateEntry('unselected.txt').Open().Dispose()
}finally{$archive.Dispose();$container.Dispose()}
$manifest="$test/many.txt"
[IO.File]::WriteAllLines($manifest,$paths,[Text.UTF8Encoding]::new($true))
& $fw3 extract $many --output "$test/many-out" --include-file $manifest
if($LASTEXITCODE -or (Test-Path "$test/many-out/many/unselected.txt") -or
    @(Get-ChildItem -LiteralPath "$test/many-out/many/선택" -File).Count -ne $paths.Count){throw 'Incorrect regular selection manifest extraction'}
[IO.File]::WriteAllText($manifest,"../escape.txt`n",[Text.UTF8Encoding]::new($false))
& $fw3 extract $many --output "$test/invalid-selection" --include-file $manifest 2>$null
if(!$LASTEXITCODE -or (Test-Path "$test/invalid-selection")){throw 'Unsafe selection manifest accepted'}

# A changed byte in a Store payload must fail verification without writing any files.
$badArchive="$test/corrupt-test.zip"
$bytes=[IO.File]::ReadAllBytes("$test/noise.txt.zip")
$payload=30+[BitConverter]::ToUInt16($bytes,26)+[BitConverter]::ToUInt16($bytes,28)
$bytes[$payload]=$bytes[$payload] -bxor 1
[IO.File]::WriteAllBytes($badArchive,$bytes)
& $fw3 test $badArchive 2>$null
if(!$LASTEXITCODE -or (Test-Path "$test/corrupt-test")){throw 'Corrupt ZIP passed integrity check'}

$member=(& $fw3 list $badArchive --json | ConvertFrom-Json).path
$existing=New-Item -ItemType Directory "$test/preserve-existing/corrupt-test"
$destination=Join-Path $existing.FullName $member
[IO.File]::WriteAllText($destination,'previous contents')
$previousHash=(Get-FileHash -LiteralPath $destination).Hash
& $fw3 extract $badArchive --output "$test/preserve-existing" --on-conflict overwrite 2>$null
if(!$LASTEXITCODE -or (Get-FileHash -LiteralPath $destination).Hash -ne $previousHash -or
   (Get-ChildItem -LiteralPath $existing.FullName -Filter '.fw3tmp-*' -Force)){
    throw 'Failed extraction replaced an existing file or left a temporary file'
}

# Temporary output must fit beside a Windows filename near the component limit.
$longName=('x'*247)+'.txt'
$longZip="$test/long-name.zip"
$file=[IO.File]::Open($longZip,'CreateNew')
$zip=[IO.Compression.ZipArchive]::new($file,'Create')
try {
    $writer=[IO.StreamWriter]::new($zip.CreateEntry("files/$longName").Open())
    try{$writer.Write('long filename')}finally{$writer.Dispose()}
}finally{$zip.Dispose();$file.Dispose()}
& $fw3 extract $longZip --output "$test/long-out"
if($LASTEXITCODE -or [IO.File]::ReadAllText("$test/long-out/files/$longName") -ne 'long filename'){
    throw 'Valid long ZIP filename could not be extracted'
}

# Every archive in an extraction batch must survive collisions with earlier members.
$batchZip="$test/first-in-batch.zip"
$file=[IO.File]::Open($batchZip,'CreateNew')
$zip=[IO.Compression.ZipArchive]::new($file,'Create')
try{$zip.CreateEntry('inputs/second.zip').Open().Dispose()}finally{$zip.Dispose();$file.Dispose()}
$batch=New-Item -ItemType Directory "$test/batch-out/inputs"
$second=Join-Path $batch.FullName 'second.zip'
Copy-Item -LiteralPath $longZip -Destination $second
$previousHash=(Get-FileHash -LiteralPath $second).Hash
& $fw3 extract $batchZip $second --output "$test/batch-out" --on-conflict overwrite 2>$null
if(!$LASTEXITCODE -or (Get-FileHash -LiteralPath $second).Hash -ne $previousHash){
    throw 'Extraction overwrote another source archive in the batch'
}
$batchSeven="$test/first-in-batch.7z"
& $fw3 compress $batch.FullName --output $batchSeven
if($LASTEXITCODE){throw 'Cannot create 7z batch fixture'}
& $fw3 extract $batchSeven $second --output "$test/batch-out" --on-conflict overwrite 2>$null
if(!$LASTEXITCODE -or (Get-FileHash -LiteralPath $second).Hash -ne $previousHash){
    throw 'Advanced extraction overwrote another source archive in the batch'
}

# Exclusion is opt-in on the CLI. Preview classifies the destination without writing.
$review=(New-Item -ItemType Directory "$test/review-source").FullName
$null=New-Item -ItemType Directory "$review/.git","$review/node_modules"
[IO.File]::WriteAllText("$review/.git/config",'git')
[IO.File]::WriteAllText("$review/node_modules/tool.txt",'tool')
[IO.File]::WriteAllText("$review/cache.TMP",'temporary')
[IO.File]::WriteAllText("$review/한글.txt",'new')
[IO.File]::WriteAllText("$review/same.txt",'same')
[IO.File]::WriteAllText("$review/add.txt",'added')
$plain="$test/review-all.zip"
& $fw3 compress $review --output $plain
if($LASTEXITCODE){throw 'Default compression failed'}
$allRows=& $fw3 list $plain --json | ConvertFrom-Json
if(!($allRows.path -like '*.git/config')){throw 'Default CLI unexpectedly excluded a path'}
$selectedArchive="$test/review.zip"
& $fw3 compress $review --output $selectedArchive --exclude-common
if($LASTEXITCODE){throw 'Common exclusions failed'}
$rows=& $fw3 list $selectedArchive --json | ConvertFrom-Json
if($LASTEXITCODE -or ($rows.path -match 'node_modules|/\.git|\.tmp$') -or
    !($rows | Where-Object {$_.path -eq 'review-source/한글.txt' -and $_.size -eq 3 -and $_.modifiedUtc})){
    throw 'Unexpected JSON listing or excluded member'
}
$target="$test/review-target"
$report=& $fw3 extract $selectedArchive --output $target --preview-changes
if($LASTEXITCODE -or (Test-Path $target) -or !($report -like 'add*add.txt')){throw 'Preview wrote to an absent output'}
$folder=(New-Item -ItemType Directory "$target/review-source" -Force).FullName
[IO.File]::WriteAllText("$folder/한글.txt",'old')
[IO.File]::WriteAllText("$folder/same.txt",'same')
$report=& $fw3 extract $selectedArchive --output $target --preview-changes
if($LASTEXITCODE -or !($report -like 'replace*한글.txt') -or !($report -like 'identical*same.txt') -or
   [IO.File]::ReadAllText("$folder/한글.txt") -ne 'old'){throw 'Preview classification failed'}

# ZIP edits preserve untouched data. A failed edit leaves the archive byte-identical.
$newInput="$test/same.txt"
[IO.File]::WriteAllText($newInput,'edited')
& $fw3 update $selectedArchive --within 'review-source' --add $newInput --remove 'review-source/add.txt'
if($LASTEXITCODE){throw 'ZIP update failed'}
$hash=(Get-FileHash -LiteralPath $selectedArchive).Hash
& $fw3 update $selectedArchive --remove 'missing' 2>$null
if(!$LASTEXITCODE -or (Get-FileHash -LiteralPath $selectedArchive).Hash -ne $hash){throw 'Failed ZIP edit changed the archive'}
$editedOutput="$test/edited-output"
& $fw3 extract $selectedArchive --output $editedOutput
if($LASTEXITCODE -or [IO.File]::ReadAllText("$editedOutput/review-source/same.txt") -ne 'edited' -or
   [IO.File]::ReadAllText("$editedOutput/review-source/한글.txt") -ne 'new' -or
   (Test-Path "$editedOutput/review-source/add.txt")){throw 'Incorrect ZIP update result'}

'FW3 CLI fixture password' | & $fw3 protect $selectedArchive --password-stdin
if($LASTEXITCODE){throw 'ZIP protection failed'}
'FW3 CLI fixture password' | & $fw3 test $selectedArchive --password-stdin
if($LASTEXITCODE){throw 'Protected ZIP failed integrity verification'}
'incorrect fixture password' | & $fw3 test $selectedArchive --password-stdin 2>$null
if(!$LASTEXITCODE){throw 'Protected ZIP accepted the wrong password'}

# Headless extraction exits without opening a password dialog. One explicit input line works for a batch.
$processInfo=[Diagnostics.ProcessStartInfo]::new($fw3)
$processInfo.UseShellExecute=$false
$processInfo.CreateNoWindow=$true
$processInfo.RedirectStandardError=$true
foreach($argument in 'extract',$selectedArchive,'--output',"$test/missing-password"){$processInfo.ArgumentList.Add($argument)}
$process=[Diagnostics.Process]::Start($processInfo)
try {
    if(!$process.WaitForExit(5000)){throw 'CLI waited for a GUI password dialog'}
    if($process.ExitCode -ne 1 -or $process.StandardError.ReadToEnd() -notlike '*--password-stdin*'){throw 'Missing CLI password was not reported'}
}finally{
    if(!$process.HasExited){$process.Kill();$process.WaitForExit()}
    $process.Dispose()
}
$otherFile="$test/standalone.txt"
$otherZip="$test/standalone.zip"
[IO.File]::WriteAllText($otherFile,'second archive')
& $fw3 compress $otherFile --output $otherZip
if($LASTEXITCODE){throw 'Could not write second password fixture'}
'FW3 CLI fixture password' | & $fw3 protect $otherZip --password-stdin
if($LASTEXITCODE){throw 'Could not protect second fixture'}
$batch="$test/with-password"
'FW3 CLI fixture password' | & $fw3 extract $selectedArchive $otherZip --output $batch --password-stdin
if($LASTEXITCODE -or [IO.File]::ReadAllText("$batch/review-source/한글.txt") -ne 'new' -or
    [IO.File]::ReadAllText("$batch/standalone/standalone.txt") -ne 'second archive'){throw 'Encrypted CLI batch extraction failed'}

# The fallback reader should handle a valid ZIP that uses BZip2 rather than Deflate.
$alternate="$test/bzip2.zip"
$fixture='UEsDBC4AAAAMANuag13rC5snjAAAAEB+BQAIAAAAdGV4dC50eHRCWmg5MUFZJlNZ4pJZQwIi4BmAQAAQADsj3BAwATgAoYAAUMAAClUGoDMnQQqNwhUZBCo7CFR8CFRgKJK3CFRwEKjAIVHAQqMhCo0EKjQIVHsIVGwQqP4QqOwhUbBCo7CFRuEKjkIVGQhUYCFRoIVHQQqPoQqMBCoyEKjkEKjQQqPBdyRThQkOKSWUMFBLAQI/AC4AAAAMANuag13rC5snjAAAAEB+BQAIACQAAAAAAAAAIAAAAAAAAAB0ZXh0LnR4dAoAIAAAAAAAAQAYAJd/vQQhg90BAAAAAAAAAAAAAAAAAAAAAFBLBQYAAAAAAQABAFoAAACyAAAAAAA='
[IO.File]::WriteAllBytes($alternate,[Convert]::FromBase64String($fixture))
& $fw3 extract $alternate --output "$test/bzip2-out"
if($LASTEXITCODE -or [IO.File]::ReadAllText("$test/bzip2-out/bzip2/text.txt") -ne ('repeat content for bzip2 compression'*10000)){
    throw 'BZip2 ZIP did not use the fallback reader'
}

$aliases="$test/case-alias.zip"
$handle=[IO.File]::Open($aliases,[IO.FileMode]::CreateNew)
$writer=[IO.Compression.ZipArchive]::new($handle,[IO.Compression.ZipArchiveMode]::Create)
try {foreach($name in 'dir/É.txt','dir/é.txt'){$writer.CreateEntry($name).Open().Dispose()}}
finally{$writer.Dispose();$handle.Dispose()}
& $fw3 extract $aliases --output "$test/duplicate-rejected" --on-conflict fail 2>$null
if(!$LASTEXITCODE -or (Test-Path "$test/duplicate-rejected")){throw 'Unicode case aliases allowed partial extraction'}

$trailing=(New-Item -ItemType Directory "$test/trailing-folder").FullName
[IO.File]::WriteAllText("$trailing/hello.txt",'folder')
& $fw3 compress "$trailing/"
if($LASTEXITCODE -or !(Test-Path "$trailing.zip")){throw 'Directory with trailing separator failed default compression'}
if($InterruptedWork){
    $crash=(New-Item -ItemType Directory "$test/interrupted").FullName
    $source=Join-Path $crash 'source.bin'
    $file=[IO.File]::Open($source,'CreateNew')
    try{$file.SetLength(768MB)}finally{$file.Dispose()}
    $target=Join-Path $crash 'archive.zip'
    $foreign=Join-Path $crash '.fw3tmp-unrelated'
    [IO.File]::WriteAllText($foreign,'independent file')
    $start=[Diagnostics.ProcessStartInfo]::new($fw3)
    $start.UseShellExecute=$false
    $start.CreateNoWindow=$true
    foreach($arg in @('compress',$source,'--output',$target,'--level','0','--threads','1')){
        $start.ArgumentList.Add($arg)
    }
    $process=[Diagnostics.Process]::Start($start)
    $filter='.fw3tmp-{0}-*' -f $process.Id
    try{
        $clock=[Diagnostics.Stopwatch]::StartNew()
        do{
            $partial=[IO.Directory]::GetFiles($crash,$filter) | Select-Object -First 1
            if($partial){break}
            Start-Sleep -Milliseconds 2
        }until($process.HasExited -or $clock.Elapsed.TotalSeconds -ge 10)
        Start-Sleep -Milliseconds 15
        if($process.HasExited -or !$partial){throw 'Could not observe a partial ZIP before ending the worker'}
        $process.Kill()
        $process.WaitForExit()
    }finally{
        if(!$process.HasExited){$process.Kill();$process.WaitForExit()}
        $process.Dispose()
    }
    if((Test-Path -LiteralPath $target) -or !(Test-Path -LiteralPath $partial)){throw 'Unexpected files after interrupting compression'}
    & $fw3 compress $source --output $target --level 0 --threads 1
    if($LASTEXITCODE -or (Test-Path -LiteralPath $partial) -or
       [IO.File]::ReadAllText($foreign) -ne 'independent file'){throw 'Restart failed to remove only the interrupted output'}
    & $fw3 test $target
    if($LASTEXITCODE){throw 'ZIP created on restart failed integrity verification'}
}
Write-Host 'All tests passed.'
