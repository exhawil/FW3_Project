# Run from an x64 VS developer shell. Keep outputs in one scratch directory.
param(
    [Parameter(Mandatory)][string]$Llvm,
    [Parameter(Mandatory)][string]$Lzbench,
    [Parameter(Mandatory)][string]$Objects,
    [Parameter(Mandatory)][string]$Scratch,
    [switch]$Gate,
    [switch]$SealedGate,
    [switch]$FusedGate,
    [switch]$StreamGate,
    [ValidateSet(0,285,313,314,316,343,345,346,419,420,421,548,573)][int]$ShortParser=0,
    [switch]$FractionGate,
    [switch]$Tagged,
    [switch]$Segments,
    [switch]$Ablate,
    [switch]$SequenceLab,
    [switch]$RankLab,
    [switch]$LaneLab,
    [switch]$DirectLab,
    [switch]$WalkLab,
    [switch]$IslandProbe,
    [ValidateRange(-1,193)][int]$Ridge=-1,
    [switch]$Retained,
    [ValidateScript({$_ -in 0,619,620,627,654 -or ($_ -ge 661 -and $_ -le 823)})][int]$WalkFixed=0,
    [ValidateSet(0,4,9,10,11,12,13,14,15,16)][int]$DecodeLoop=0,
    [ValidateRange(-1,8)][int]$EncodeStream=0,
    [ValidateRange(-1,8)][int]$EncodeCodes=0,
    [switch]$HeadLab,
    [switch]$Phase
)
$ErrorActionPreference = 'Stop'
if($Tagged -and !$FractionGate){throw 'Tagged requires FractionGate'}
if($ShortParser -and !$StreamGate){throw 'ShortParser requires StreamGate'}
if($SequenceLab -and ($ShortParser -ne 573 -or $Phase)){throw 'Sequence diagnostics require the uninstrumented 573 parser'}
if($RankLab -and !$SequenceLab){throw 'Rank transforms require sequence hooks'}
if($DirectLab){$LaneLab=$true}
if($WalkLab -and (!$Segments -or $ShortParser -ne 573 -or $SequenceLab -or ($Phase -and $WalkFixed))){throw 'Walk requires segmented 573 and a selectable parser for timing'}
if($WalkFixed -and !$WalkLab){throw 'Fixed walk requires -WalkLab'}
if($IslandProbe -and ($WalkFixed -ne 715 -or $DecodeLoop -ne 15)){throw 'Island probes use the 715 sparse dispatch and decoder 15'}
if($Ridge -ge 0 -and !$IslandProbe){throw 'Ridge needs the island probe build'}
if($DecodeLoop -and $WalkFixed -ne 654 -and !($WalkLab -and $DecodeLoop -eq 15 -and (!$WalkFixed -or $WalkFixed -ge 661))){throw 'Decode loop requires 654 or the store study'}
if($EncodeStream -and $DecodeLoop -ne 15){throw 'Stream study requires decoder 15'}
if($EncodeCodes -and $DecodeLoop -ne 15){throw 'Code map study requires decoder 15'}
if(($LaneLab -or $HeadLab) -and (!$RankLab -or ($LaneLab -and $HeadLab))){throw 'Select one rank decoder'}
if($ShortParser -ge 327 -and !$Segments){throw 'Segment adapters require -Segments'}
if(($Segments -or $Ablate) -and $Gate){throw 'The stock adapter does not use the research parser'}
if($Ablate -and ($Segments -or $Phase -or $StreamGate -or $FractionGate -or $FusedGate -or $SealedGate)){throw 'Ablation must run on its own'}
$Llvm = (Resolve-Path $Llvm).Path
$Lzbench = (Resolve-Path $Lzbench).Path
$Objects = (Resolve-Path $Objects).Path
$objectsToLink = Get-ChildItem -LiteralPath $Objects -Filter *.obj |
    Where-Object Name -NotIn @('lzbench.obj','rivals.obj','threadpool.obj','zstd_fast.obj') |
    ForEach-Object FullName
if ($objectsToLink.Count -ne 27) { throw 'Expected 27 optimized 948 codec objects' }
Push-Location -LiteralPath $Scratch
$savedCL=$env:CL
try {
    if($Ablate){$env:CL="/DLAB_ABLATE $env:CL"}
    if($WalkLab){$env:CL="/DLAB_WALK $env:CL"}
    if($WalkFixed){$env:CL="/DWALK_FIXED=$WalkFixed $env:CL"}
    if($IslandProbe){$env:CL="/DISLAND_PROBE $env:CL"}
    if($Ridge -ge 0){$env:CL="/DRIDGE_LAB=$Ridge $env:CL"}
    if($Retained){$env:CL="/DRETAINED_TRACE $env:CL"}
    if($DecodeLoop){
        & "$PSScriptRoot/decode-lab.ps1" $Llvm $Lzbench $Objects $Scratch $DecodeLoop $DecodeLoop -ObjectOnly
        $objectsToLink=@($objectsToLink | Where-Object { (Split-Path $_ -Leaf) -ne 'zstd_decompress_block.obj' }) + "decode$DecodeLoop.obj"
    }
    if($Segments){
        $env:CL="/DLAB_SEGMENTS $env:CL"
        $objectsToLink=@($objectsToLink | Where-Object { (Split-Path $_ -Leaf) -ne 'zstd_preSplit.obj' })
        if($objectsToLink.Count -ne 26){throw 'Missing original splitter object'}
    }
    if($EncodeStream){
        & "$PSScriptRoot/encode-lab.ps1" "$Lzbench/lz+entropy/zstd/lib" $Llvm $EncodeStream
        $objectsToLink=@($objectsToLink | Where-Object { (Split-Path $_ -Leaf) -ne 'zstd_compress_sequences.obj' }) + 'ast_stream.obj'
    }
    if($EncodeCodes){
        & "$PSScriptRoot/encode-map.ps1" "$Lzbench/lz+entropy/zstd/lib" $Llvm $EncodeCodes
        $objectsToLink=@($objectsToLink | Where-Object { (Split-Path $_ -Leaf) -ne 'zstd_compress.obj' })+'ast_codes.obj'
    }
    $phaseDll=$Phase -and ($ShortParser -eq 548 -or $WalkLab) -and $StreamGate
    if (([int]$Gate.IsPresent+[int]$SealedGate.IsPresent+[int]$FusedGate.IsPresent+[int]$StreamGate.IsPresent+[int]$FractionGate.IsPresent+[int]($Phase -and !$phaseDll)) -gt 1) { throw 'Choose one adapter per build' }
    if ($Gate) {
        # Use the unmodified fast parser and keep the reference DLL intact.
        New-Item -ItemType Directory -Force -Path gate | Out-Null
        & "$Llvm/clang-cl.exe" --target=x86_64-pc-windows-msvc /nologo /MD /DNDEBUG /O2 /clang:-O3 /clang:-march=alderlake /clang:-flto=full /Gy /Gw /I. "/I$PSScriptRoot/../../build/_deps/engine_xxhash-src" "/I$Lzbench/lz+entropy/zstd/lib" /std:c++20 /EHsc /DNOMINMAX /c "$PSScriptRoot/gate.cpp"
        if ($LASTEXITCODE) { throw 'Adapter compile failed' }
        $stock = @($objectsToLink) + "$Objects/zstd_fast.obj" | Sort-Object
        & "$Llvm/ld.lld.exe" -flavor link /nologo '/opt:ref,icf,lldlto=3' /dll /out:gate/fw.dll /incremental:no gate.obj @stock
        if ($LASTEXITCODE) { throw 'Adapter link failed' }
        return
    }
    foreach ($file in 'codecs.h','fw.lib','fw.dll') {
        if (!(Test-Path -LiteralPath $file)) { throw "Missing $file" }
    }
    if($SequenceLab){
        $lib="$Lzbench/lz+entropy/zstd/lib"
        & "$PSScriptRoot/sequence-lab.ps1" $lib
        & "$Llvm/clang-cl.exe" --target=x86_64-pc-windows-msvc /nologo /MD /DNDEBUG /O2 /clang:-O3 /clang:-march=alderlake /clang:-flto=full /Gy /Gw "/I$lib" "/I$lib/compress" /c sequence_compress.c
        if ($LASTEXITCODE) { throw 'Sequence hook failed' }
        $objectsToLink=@($objectsToLink | Where-Object { (Split-Path $_ -Leaf) -ne 'zstd_compress.obj' }) + 'sequence_compress.obj'
        if($RankLab){
            if($LaneLab){
                & "$PSScriptRoot/lane-lab.ps1" $lib -Direct:$DirectLab
                Copy-Item -LiteralPath lane_decompress.c -Destination rank_decompress.c
            }else{ & "$PSScriptRoot/rank-lab.ps1" $lib -Head:$HeadLab }
            & "$Llvm/clang-cl.exe" --target=x86_64-pc-windows-msvc /nologo /MD /DNDEBUG /O2 /clang:-O3 /clang:-march=alderlake /clang:-flto=full /Gy /Gw "/I$lib" "/I$lib/decompress" /c rank_decompress.c
            if ($LASTEXITCODE) { throw 'Rank decoder hook failed' }
            $objectsToLink=@($objectsToLink | Where-Object { (Split-Path $_ -Leaf) -ne 'zstd_decompress_block.obj' }) + 'rank_decompress.obj'
        }
    }
    if($Phase){
        $lib="$Lzbench/lz+entropy/zstd/lib"
        & "$PSScriptRoot/phase.ps1" $lib -Codes:$WalkLab
        & "$Llvm/clang-cl.exe" --target=x86_64-pc-windows-msvc /nologo /MD /DNDEBUG /O2 /clang:-O3 /clang:-march=alderlake /clang:-flto=full /Gy /Gw "/I$lib" "/I$lib/compress" /c phase_compress.c
        if ($LASTEXITCODE) { throw 'Timer hooks failed' }
        $objectsToLink=@($objectsToLink | Where-Object { (Split-Path $_ -Leaf) -ne 'zstd_compress.obj' }) + 'phase_compress.obj'
        $env:CL="/DLAB_PHASE $env:CL"
    }
    & "$Llvm/clang-cl.exe" --target=x86_64-pc-windows-msvc /nologo /MD /DNDEBUG /O2 /clang:-O3 /clang:-march=alderlake /clang:-flto=full /Gy /Gw /I. "/I$PSScriptRoot/../../build/_deps/engine_xxhash-src" "/I$Lzbench/lz+entropy/zstd/lib" "/I$Lzbench/lz/lz4/lib" /std:c++20 /EHsc /DNOMINMAX /c "$PSScriptRoot/frontier.cpp"
    if ($LASTEXITCODE) { throw 'Compile failed' }
    & "$Llvm/clang-cl.exe" --target=x86_64-pc-windows-msvc /nologo /MD /DNDEBUG /O2 /clang:-O3 /clang:-march=alderlake /clang:-flto=full /Gy /Gw "/I$Lzbench/lz+entropy/zstd/lib" /std:c++20 /c "$PSScriptRoot/paired.cpp"
    if ($LASTEXITCODE) { throw 'Parser compile failed' }
    & "$Llvm/clang-cl.exe" --target=x86_64-pc-windows-msvc /nologo /MD /DNDEBUG /O2 /clang:-O3 /clang:-march=alderlake /clang:-flto=full /Gy /Gw "/I$Lzbench/lz+entropy/zstd/lib" /c "$PSScriptRoot/dispatch.c"
    if ($LASTEXITCODE) { throw 'Bridge compile failed' }
    if ($SealedGate -or $FusedGate -or $StreamGate -or $FractionGate) {
        $folder='sealed'
        $defines=@('/DSEALED_GATE')
        if ($FusedGate) { $folder='fused'; $defines+='/DFUSED_GATE' }
        if ($StreamGate) { $folder='stream'; $defines+=@('/DFUSED_GATE','/DSTREAM_GATE') }
        if ($ShortParser) { $folder="short$ShortParser"; $defines+="/DSHORT_PARSER=$ShortParser" }
        if ($phaseDll) { $folder="trace$ShortParser" }
        if ($SequenceLab) { $folder="sequence$ShortParser" }
        if ($RankLab) { $folder="rank$ShortParser" }
        if ($LaneLab) { $folder="lane$ShortParser" }
        if ($DirectLab) { $folder="direct$ShortParser" }
        if ($HeadLab) { $folder="head$ShortParser" }
        if ($WalkLab) { $folder="walk$ShortParser" }
        if ($phaseDll -and $WalkLab) { $folder="phaseWalk" }
        if ($WalkFixed) { $folder="fixed$WalkFixed" }
        if ($DecodeLoop) { $folder="decoder$DecodeLoop" }
        if ($DecodeLoop -eq 15 -and $WalkFixed -ne 654) { $folder="store$WalkFixed" }
        if ($IslandProbe) { $folder='island1414' }
        if ($Ridge -ge 0) { $folder="ridge$Ridge" }
        if ($Retained) { $folder="retained$WalkFixed" }
        if ($EncodeStream) { $folder="emit$EncodeStream" }
        if ($EncodeCodes) { $folder="codes$EncodeCodes-$EncodeStream" }
        if ($FractionGate) { $folder='fraction'; $defines+=@('/DFUSED_GATE','/DSTREAM_GATE','/DFRACTION_GATE') }
        if ($Tagged) { $folder='tagged'; $defines+='/DTAGGED_GATE' }
        New-Item -ItemType Directory -Force -Path $folder | Out-Null
        & "$Llvm/clang-cl.exe" --target=x86_64-pc-windows-msvc /nologo /MD /DNDEBUG @defines /O2 /clang:-O3 /clang:-march=alderlake /clang:-flto=full /Gy /Gw /I. "/I$PSScriptRoot/../../build/_deps/engine_xxhash-src" "/I$Lzbench/lz+entropy/zstd/lib" /std:c++20 /EHsc /DNOMINMAX /c "$PSScriptRoot/gate.cpp"
        if ($LASTEXITCODE) { throw 'Checked adapter compile failed' }
        & "$Llvm/ld.lld.exe" -flavor link /nologo '/opt:ref,icf,lldlto=3' /dll "/out:$folder/fw.dll" /incremental:no gate.obj paired.obj dispatch.obj @objectsToLink
        if ($LASTEXITCODE) { throw 'Checked adapter link failed' }
        return
    }
    & "$Llvm/ld.lld.exe" -flavor link /nologo '/opt:ref,icf,lldlto=3' /out:frontier.exe /incremental:no frontier.obj paired.obj dispatch.obj fw.lib @objectsToLink
    if ($LASTEXITCODE) { throw 'Link failed' }
    & .\frontier.exe
    if ($LASTEXITCODE) { throw 'Transform self-test failed' }
} finally {
    $env:CL=$savedCL
    Pop-Location
}
