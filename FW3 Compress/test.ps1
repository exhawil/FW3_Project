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
$exactListing=& $fw3 list "$test/roundtrip.zip" --json | ConvertFrom-Json
$exactEntry=$exactListing | Where-Object path -EQ 'source/한글/hello.txt'
if($LASTEXITCODE -or !$exactEntry -or ([datetimeoffset]$exactEntry.modifiedUtc).UtcDateTime -ne $originalTime){
    throw 'ZIP listing lost the Unicode path or precise timestamp'
}

$dosDates="$test/dos-times.zip"
$dosEntries=[ordered]@{
    'a.txt'=[datetimeoffset]::new([datetime]::new(2020,1,25,12,1,6,[DateTimeKind]::Local))
    '한글.txt'=[datetimeoffset]::new([datetime]::new(2020,7,25,12,1,6,[DateTimeKind]::Local))
    'b.txt'=[datetimeoffset]::new([datetime]::new(2020,7,25,12,1,6,[DateTimeKind]::Local))
}
$zipWithDosDates=[IO.Compression.ZipFile]::Open($dosDates,'Create')
try{
    foreach($item in $dosEntries.GetEnumerator()){
        $member=$zipWithDosDates.CreateEntry($item.Key)
        $member.LastWriteTime=$item.Value
        $member.Open().Dispose()
    }
}finally{$zipWithDosDates.Dispose()}
$dosListing=& $fw3 list $dosDates --json | ConvertFrom-Json
if($LASTEXITCODE -or $dosListing.Count -ne $dosEntries.Count){throw 'DOS timestamp listing failed'}
foreach($member in $dosListing){
    if(!$dosEntries.Contains($member.path) -or ([datetimeoffset]$member.modifiedUtc).UtcDateTime -ne $dosEntries[$member.path].UtcDateTime){
        throw "ZIP listing lost a DOS timestamp: $($member.path)"
    }
}

$outsideDirectory="$test/outside-central-directory.zip"
$bytes=[IO.File]::ReadAllBytes("$test/roundtrip.zip")
$end=$bytes.Length-22
if([BitConverter]::ToUInt32($bytes,$end) -ne 0x06054b50){throw 'Missing ZIP end record in round-trip fixture'}
$locator=$end-20
if([BitConverter]::ToUInt32($bytes,$locator) -eq 0x07064b50){
    $zip64=[int][BitConverter]::ToUInt64($bytes,$locator+8)
    if([BitConverter]::ToUInt32($bytes,$zip64) -ne 0x06064b50){throw 'Missing ZIP64 end record in round-trip fixture'}
    [BitConverter]::GetBytes([uint64]$bytes.Length).CopyTo($bytes,$zip64+48)
}else{
    [BitConverter]::GetBytes([uint32]$bytes.Length).CopyTo($bytes,$end+16)
}
[IO.File]::WriteAllBytes($outsideDirectory,$bytes)
$failure=& $fw3 test $outsideDirectory 2>&1
if(!$LASTEXITCODE -or ($failure -join ' ') -notmatch 'Invalid or unsupported ZIP'){
    throw 'Reader accepted a central directory outside the input'
}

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
 $chosen=Join-Path $test '지정 폴더'
 & $fw3 extract $path --archive-folder $chosen
 if($LASTEXITCODE){throw "Folder extraction failed: $($s.Name)"}
 foreach($member in $s.Entries){
  if(!(Test-Path -LiteralPath "$chosen\$($s.Name)\$member")){throw "Missing archive folder: $member"}
 }
}
& $fw3 extract "$test\archives\two.zip" --archive-folder "$test\선택 대상" --include a
if($LASTEXITCODE -or !(Test-Path "$test\선택 대상\two\a\f.txt") -or (Test-Path "$test\선택 대상\two\b")){
 throw 'Invalid archive folder selection'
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
# Index hints must not decide validity when the ordinary stream is readable.
$zipBytes=[IO.File]::ReadAllBytes("$test/indexed.zip")
$eocd=$zipBytes.Length-22
if([BitConverter]::ToUInt32($zipBytes,$eocd) -ne 0x06054b50){throw 'Missing fixture end record'}
$central=[BitConverter]::ToUInt32($zipBytes,$eocd+16)
if($central -eq [uint32]::MaxValue){
    $zip64=[int][BitConverter]::ToUInt64($zipBytes,$eocd-12)
    $central=[int][BitConverter]::ToUInt64($zipBytes,$zip64+48)
}
if([BitConverter]::ToUInt32($zipBytes,$central) -ne 0x02014b50){throw 'Missing fixture central directory'}
$field=$central+46+[BitConverter]::ToUInt16($zipBytes,$central+28)
$end=$field+[BitConverter]::ToUInt16($zipBytes,$central+30)
while($field+4 -le $end -and [BitConverter]::ToUInt16($zipBytes,$field) -ne 0xf3c1){
    $field+=4+[BitConverter]::ToUInt16($zipBytes,$field+2)
}
if($field+16 -gt $end -or [BitConverter]::ToUInt32($zipBytes,$field+4) -ne 0x31495746){
    throw 'Missing fixture restart index'
}
$first=[BitConverter]::ToUInt32($zipBytes,$field+8)
$second=[BitConverter]::ToUInt32($zipBytes,$field+12)
[BitConverter]::GetBytes([uint32]($first+1)).CopyTo($zipBytes,$field+8)
[BitConverter]::GetBytes([uint32]($second-1)).CopyTo($zipBytes,$field+12)
$staleIndex="$test/indexed-stale-hint.zip"
[IO.File]::WriteAllBytes($staleIndex,$zipBytes)
& $fw3 test $staleIndex --threads 4
if($LASTEXITCODE){throw 'An invalid optional restart index hid a valid stream'}
& $fw3 extract $staleIndex --threads 4 --output "$test/stale-index-extract"
if($LASTEXITCODE -or (Get-FileHash -LiteralPath "$test/stale-index-extract/indexed-stale-hint/indexed.bin").Hash -ne
   (Get-FileHash -LiteralPath $large).Hash){throw 'Extraction did not fall back to the standard ZIP stream'}
$localData=30+[BitConverter]::ToUInt16($zipBytes,26)+[BitConverter]::ToUInt16($zipBytes,28)
$zipBytes[$localData]=0x07 # Reserved DEFLATE block type.
[IO.File]::WriteAllBytes($staleIndex,$zipBytes)
& $fw3 test $staleIndex --threads 4 2>$null
if(!$LASTEXITCODE){throw 'Corrupt DEFLATE stream passed indexed verification'}
& $fw3 extract "$test/indexed.zip" --threads 4 --output "$test/groups"
if($LASTEXITCODE -or (Get-FileHash $large).Hash -ne (Get-FileHash "$test/groups/indexed/indexed.bin").Hash){throw 'Restart group mismatch'}

$late="$test/late-compressible.bin"
$lateSource=[IO.File]::Open($late,'CreateNew')
$random=[Random]::new(73811)
$sample=[byte[]]::new(2MB)
try {
    foreach($i in 1..17){
        $random.NextBytes($sample)
        $lateSource.Write($sample)
    }
    $lateSource.SetLength($lateSource.Length+4MB+17)
}finally{$lateSource.Dispose()}
$lateHash=(Get-FileHash -LiteralPath $late).Hash
foreach($level in 1,6){
    $lateZip="$test/late-level-$level.zip"
    & $fw3 compress $late --output $lateZip --threads 4 --level "$level"
    if($LASTEXITCODE){throw 'Late compressible fixture failed'}
    $member=(& $fw3 list $lateZip --json | ConvertFrom-Json)[0]
    if($LASTEXITCODE -or $member.size-$member.packedSize -lt 3MB){throw 'The compressible tail was stored without compression'}
    & $fw3 extract $lateZip --output "$test/late-out-$level" --threads 4
    $extracted="$test/late-out-$level/late-level-$level/late-compressible.bin"
    if($LASTEXITCODE -or (Get-FileHash -LiteralPath $extracted).Hash -ne $lateHash){throw 'Late compressible fixture did not round trip'}
}

$badIndexedCrc="$test/indexed-bad-crc.zip"
$zipBytes=[IO.File]::ReadAllBytes("$test/indexed.zip")
$zipBytes[$central+16]=$zipBytes[$central+16] -bxor 1
[IO.File]::WriteAllBytes($badIndexedCrc,$zipBytes)
$crcOutput="$test/bad-indexed-output"
$crcFolder=New-Item -ItemType Directory "$crcOutput/indexed-bad-crc"
$crcDestination=Join-Path $crcFolder.FullName 'indexed.bin'
[IO.File]::WriteAllText($crcDestination,'previous indexed output')
& $fw3 extract $badIndexedCrc --output $crcOutput --threads 4 --on-conflict overwrite 2>$null
if(!$LASTEXITCODE -or [IO.File]::ReadAllText($crcDestination) -ne 'previous indexed output' -or
   (Get-ChildItem -LiteralPath $crcFolder.FullName -Filter '.fw3tmp-*' -Force)){
    throw 'An indexed ZIP with the wrong CRC replaced the existing file or left temporary output'
}

$storedArchive="$test/windowed-store.zip"
& $fw3 compress $large --level 0 --output $storedArchive
if($LASTEXITCODE){throw 'Large stored fixture failed'}
$storedOutput="$test/windowed-output"
& $fw3 extract $storedArchive --output $storedOutput --threads 4
$storedDestination="$storedOutput/windowed-store/indexed.bin"
if($LASTEXITCODE -or (Get-FileHash -LiteralPath $storedDestination).Hash -ne (Get-FileHash -LiteralPath $large).Hash){
    throw 'Windowed extraction did not preserve the stored payload'
}
$writtenHash=(Get-FileHash -LiteralPath $storedDestination).Hash
$storedZip=[IO.File]::Open($storedArchive,'Open','ReadWrite')
try {
    $localHeader=[byte[]]::new(30)
    $storedZip.ReadExactly($localHeader)
    if([BitConverter]::ToUInt16($localHeader,8) -ne 0){throw 'Expected a stored fixture member'}
    $storedZip.Position=30+[BitConverter]::ToUInt16($localHeader,26)+[BitConverter]::ToUInt16($localHeader,28)+(Get-Item -LiteralPath $large).Length-1
    $storedZip.WriteByte(1)
}finally{$storedZip.Dispose()}
& $fw3 extract $storedArchive --output $storedOutput --threads 4 --on-conflict overwrite 2>$null
if(!$LASTEXITCODE -or (Get-FileHash -LiteralPath $storedDestination).Hash -ne $writtenHash -or
   (Get-ChildItem -LiteralPath "$storedOutput/windowed-store" -Filter '.fw3tmp-*' -Force)){
    throw 'A corrupt final stored window replaced the existing file or left temporary output'
}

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

# Cover concurrent streaming verification with Store and DEFLATE in one ZIP.
$parallelVerify="$test/parallel-verify.zip"
$file=[IO.File]::Open($parallelVerify,'CreateNew')
$archive=[IO.Compression.ZipArchive]::new($file,'Create')
$block=[byte[]]::new(5MB)
[Random]::new(568).NextBytes($block)
$archiveEntry=0
try{
    foreach($level in 'NoCompression','Fastest','Fastest'){
        $entry=$archive.CreateEntry(("member-{0}.bin" -f $archiveEntry),$level)
        $archiveEntry++
        $stream=$entry.Open()
        try{$stream.Write($block)}finally{$stream.Dispose()}
    }
}finally{$archive.Dispose();$file.Dispose()}
& $fw3 test $parallelVerify --threads 4
if($LASTEXITCODE){throw 'Parallel verification rejected a valid mixed ZIP'}
$file=[IO.File]::Open($parallelVerify,'Open','ReadWrite')
try{
    $header=[byte[]]::new(30)
    $file.ReadExactly($header)
    if([BitConverter]::ToUInt16($header,8) -ne 0){throw 'Expected a stored verification fixture member'}
    $payload=30+[BitConverter]::ToUInt16($header,26)+[BitConverter]::ToUInt16($header,28)
    $file.Position=$payload
    $original=$file.ReadByte()
    $file.Position=$payload
    $file.WriteByte($original -bxor 1)
}finally{$file.Dispose()}
& $fw3 test $parallelVerify --threads 4 2>$null
if(!$LASTEXITCODE){throw 'Parallel verification accepted a corrupted stored member'}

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

$smallBad="$test/small-bad-crc.zip"
$stored=Join-Path $test 'small-stored.bin'
[IO.File]::WriteAllBytes($stored,[byte[]]::new(64KB))
& $fw3 compress $stored --output $smallBad --level 0
if($LASTEXITCODE){throw 'Could not create the small Store fixture'}
$bytes=[IO.File]::ReadAllBytes($smallBad)
$payload=30+[BitConverter]::ToUInt16($bytes,26)+[BitConverter]::ToUInt16($bytes,28)
$bytes[$payload]=1
[IO.File]::WriteAllBytes($smallBad,$bytes)
$smallOutput=New-Item -ItemType Directory "$test/preserve-existing/small-bad-crc"
$smallDestination=Join-Path $smallOutput.FullName 'small-stored.bin'
[IO.File]::WriteAllText($smallDestination,'previous contents')
$failure=& $fw3 extract $smallBad --output "$test/preserve-existing" --on-conflict overwrite 2>&1
if(!$LASTEXITCODE -or ($failure -join ' ') -notmatch 'ZIP CRC mismatch' -or
    [IO.File]::ReadAllText($smallDestination) -cne 'previous contents' -or
    (Get-ChildItem -LiteralPath $smallOutput.FullName -Filter '.fw3tmp-*' -Force)){
    throw 'Small Store CRC failure did not preserve the previous output'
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

$lockedFolder="$test/long-out/files"
$lockedDestination=Join-Path $lockedFolder $longName
[IO.File]::WriteAllText($lockedDestination,'existing locked contents')
$lockedFile=[IO.File]::Open($lockedDestination,'Open','Read','Read')
try {
    & $fw3 extract $longZip --output "$test/long-out" --on-conflict overwrite 2>$null
    if(!$LASTEXITCODE -or [IO.File]::ReadAllText($lockedDestination) -ne 'existing locked contents' -or
       (Get-ChildItem -LiteralPath $lockedFolder -Filter '.fw3tmp-*' -Force)){
        throw 'A locked destination was replaced or left temporary output'
    }
}finally{$lockedFile.Dispose()}
Push-Location -LiteralPath $test
try {
    & $fw3 extract $longZip --output 'long-out' --on-conflict overwrite
    if($LASTEXITCODE -or [IO.File]::ReadAllText($lockedDestination) -ne 'long filename'){
        throw 'Retry with a relative output path did not replace the unlocked destination'
    }
}finally{Pop-Location}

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
try {foreach($name in 'dir/É.txt','dir\é.txt'){$writer.CreateEntry($name).Open().Dispose()}}
finally{$writer.Dispose();$handle.Dispose()}
& $fw3 extract $aliases --output "$test/duplicate-rejected" --on-conflict fail 2>$null
if(!$LASTEXITCODE -or (Test-Path "$test/duplicate-rejected")){throw 'Unicode case and separator aliases allowed partial extraction'}

$mixedSeparators="$test/mixed-separators.zip"
$handle=[IO.File]::Open($mixedSeparators,[IO.FileMode]::CreateNew)
$writer=[IO.Compression.ZipArchive]::new($handle,[IO.Compression.ZipArchiveMode]::Create)
try {foreach($name in 'dir/empty/','dir\nested/한글.txt'){$writer.CreateEntry($name).Open().Dispose()}}
finally{$writer.Dispose();$handle.Dispose()}
& $fw3 extract $mixedSeparators --output "$test/mixed-separators-out"
if($LASTEXITCODE -or !(Test-Path "$test/mixed-separators-out/dir/empty" -PathType Container) -or
    !(Test-Path "$test/mixed-separators-out/dir/nested/한글.txt" -PathType Leaf)){throw 'Mixed separators changed ZIP output paths'}

$trailing=(New-Item -ItemType Directory "$test/trailing-folder").FullName
[IO.File]::WriteAllText("$trailing/hello.txt",'folder')
& $fw3 compress "$trailing/"
if($LASTEXITCODE -or !(Test-Path "$trailing.zip")){throw 'Directory with trailing separator failed default compression'}
if($InterruptedWork){
    function Stop-OnPartialOutput([Diagnostics.ProcessStartInfo]$start,[string]$directory){
        $process=[Diagnostics.Process]::Start($start)
        $filter='.fw3tmp-{0}-*' -f $process.Id
        try{
            $clock=[Diagnostics.Stopwatch]::StartNew()
            do{
                $partial=[IO.Directory]::GetFiles($directory,$filter) | Select-Object -First 1
                if($partial){break}
                Start-Sleep -Milliseconds 2
            }until($process.HasExited -or $clock.Elapsed.TotalSeconds -ge 10)
            Start-Sleep -Milliseconds 15
            if($process.HasExited -or !$partial){throw 'Could not observe partial output before ending the worker'}
            $process.Kill()
            $process.WaitForExit()
            return $partial
        }finally{
            if(!$process.HasExited){$process.Kill();$process.WaitForExit()}
            $process.Dispose()
        }
    }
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
    $partial=Stop-OnPartialOutput $start $crash
    if((Test-Path -LiteralPath $target) -or !(Test-Path -LiteralPath $partial)){throw 'Unexpected files after interrupting compression'}
    & $fw3 compress $source --output $target --level 0 --threads 1
    if($LASTEXITCODE -or (Test-Path -LiteralPath $partial) -or
       [IO.File]::ReadAllText($foreign) -ne 'independent file'){throw 'Restart failed to remove only the interrupted output'}
    & $fw3 test $target
    if($LASTEXITCODE){throw 'ZIP created on restart failed integrity verification'}

    $extractRoot=Join-Path $crash 'extract'
    $extractFolder=(New-Item -ItemType Directory "$extractRoot/archive").FullName
    $existingOutput=Join-Path $extractFolder 'source.bin'
    [IO.File]::WriteAllText($existingOutput,'existing output')
    $archiveHash=(Get-FileHash -LiteralPath $target).Hash
    $start.ArgumentList.Clear()
    foreach($arg in @('extract',$target,'--output',$extractRoot,'--on-conflict','overwrite','--threads','4')){
        $start.ArgumentList.Add($arg)
    }
    $partial=Stop-OnPartialOutput $start $extractFolder
    if(!(Test-Path -LiteralPath $partial) -or [IO.File]::ReadAllText($existingOutput) -ne 'existing output'){
        throw 'Interrupted stored extraction replaced the existing output'
    }
    & $fw3 cleanup-interrupted
    if($LASTEXITCODE -or (Test-Path -LiteralPath $partial) -or
       [IO.File]::ReadAllText($existingOutput) -ne 'existing output' -or
       [IO.File]::ReadAllText($foreign) -ne 'independent file' -or
       (Get-FileHash -LiteralPath $target).Hash -ne $archiveHash){
        throw 'Restart did not clean only the interrupted stored extraction'
    }

    # An external DEFLATE stream that wraps the large output ring and several input views.
    $ordinary="$test/ordinary-stream.zip"
    $file=[IO.File]::Open($ordinary,'CreateNew')
    $zip=[IO.Compression.ZipArchive]::new($file,'Create')
    $sha=[Security.Cryptography.IncrementalHash]::CreateHash([Security.Cryptography.HashAlgorithmName]::SHA256)
    try {
        $entry=$zip.CreateEntry('payload.bin','Fastest').Open()
        $block=[byte[]]::new(4MB)
        $noise=[byte[]]::new(1MB)
        $random=[Random]::new(64913)
        try {
            foreach($chunk in 1..128){
                $random.NextBytes($noise)
                [Array]::Copy($noise,$block,$noise.Length)
                $entry.Write($block)
                $sha.AppendData($block)
            }
            $tail=[byte[]](1,7,2,9,3,5)
            $entry.Write($tail)
            $sha.AppendData($tail)
        }finally{$entry.Dispose()}
        $expected=[Convert]::ToHexString($sha.GetHashAndReset())
    }finally{$sha.Dispose();$zip.Dispose();$file.Dispose()}
    & $fw3 extract $ordinary --output "$test/ordinary-output" --threads 4
    $result="$test/ordinary-output/ordinary-stream/payload.bin"
    if($LASTEXITCODE -or (Get-FileHash -LiteralPath $result).Hash -ne $expected){
        throw 'Windowed ordinary DEFLATE extraction did not preserve the payload'
    }

    # Reject a stream whose CRC is wrong after the final block was written.
    $stream=[IO.File]::Open($ordinary,'Open','ReadWrite')
    try {
        $end=[byte[]]::new(22)
        $stream.Position=$stream.Length-$end.Length
        $stream.ReadExactly($end)
        if([BitConverter]::ToUInt32($end,0) -ne 0x06054b50){throw 'Missing ordinary ZIP end record'}
        $stream.Position=[BitConverter]::ToUInt32($end,16)
        $header=[byte[]]::new(20)
        $stream.ReadExactly($header)
        if([BitConverter]::ToUInt32($header,0) -ne 0x02014b50){throw 'Missing ordinary ZIP central directory'}
        $stream.Position-=4
        $stream.WriteByte($header[16] -bxor 1)
    }finally{$stream.Dispose()}
    & $fw3 extract $ordinary --output "$test/ordinary-output" --threads 4 --on-conflict overwrite 2>$null
    if(!$LASTEXITCODE -or (Get-FileHash -LiteralPath $result).Hash -ne $expected -or
        (Get-ChildItem -LiteralPath (Split-Path $result) -Filter '.fw3tmp-*' -Force)){
        throw 'Ordinary DEFLATE CRC rejection replaced the existing output or left a temporary file'
    }
}
Write-Host 'All tests passed.'
