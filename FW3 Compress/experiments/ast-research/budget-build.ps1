param([string]$Llvm,[string]$Lzbench,[string]$Objects)
$ErrorActionPreference='Stop'
$lib="$Lzbench/lz+entropy/zstd/lib"
if((Get-FileHash "$lib/decompress/zstd_decompress_block.c").Hash -ne 'C6E34030F071F774A9A5A319603E1AD5B6090BC42C2BDEC21DC376CB8D99C647'){throw 'Review decoder version'}
& "$Llvm/clang-cl.exe" --target=x86_64-pc-windows-msvc /nologo /MD /DNDEBUG /O2 /clang:-O3 /clang:-march=alderlake /clang:-flto=full /Gy /Gw "/I$lib" /c "$PSScriptRoot/budget-reader.c"
if($LASTEXITCODE){throw 'budget reader'}
$inputs=Get-ChildItem -LiteralPath $Objects -Filter *.obj | Where-Object Name -In @('entropy_common.obj','error_private.obj','debug.obj','zstd_common.obj','fse_decompress.obj','huf_decompress.obj','hufasm.obj','zstd_ddict.obj','zstd_decompress.obj','xxhash.obj','hist.obj','fse_compress.obj','huf_compress.obj')|ForEach-Object FullName
& "$Llvm/ld.lld.exe" -flavor link /nologo '/opt:ref,icf,lldlto=3' /dll /out:budget-reader.dll /incremental:no budget-reader.obj @inputs
if($LASTEXITCODE){throw 'budget link'}
