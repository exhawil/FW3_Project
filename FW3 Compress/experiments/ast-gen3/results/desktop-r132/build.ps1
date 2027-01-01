param([Parameter(Mandatory)][string]$Scratch,[ValidateSet(127,132,133,134)][int]$Mode=134,
[string]$Vcvars='C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat')
$ErrorActionPreference='Stop'
$r=(Resolve-Path "$PSScriptRoot/../../../..").Path
$g="$r/AST/Gen3"
$s="$Scratch/v$Mode"
python "$PSScriptRoot/trial.py" $g $s $Mode
if($LASTEXITCODE){throw 'patch'}
if($Mode -eq 134){
    $probes=@"
cd /d "$s"
cl /O2 /nologo /std:c++20 /DNDEBUG /arch:AVX2 /EHsc /MT /I. /I"$r/build/_deps/engine_xxhash-src" /I"$r/vendor/libdeflate" "$PSScriptRoot/edges.cpp" "$r/build/vendor/libdeflate/Release/deflatestatic.lib" /Fe:edges.exe || exit /b 3
cl /nologo /O2 /MT /std:c++20 /EHsc /DNDEBUG /DNOMINMAX /arch:AVX2 /I"$g/stream" /I"$r/build/_deps/engine_xxhash-src" /I"$r/vendor/libdeflate" /I"$r/build/_deps/engine_lz4-src/lib" "$PSScriptRoot/small.cpp" "$r/build/_deps/engine_lz4-src/lib/lz4.c" "$r/build/vendor/libdeflate/Release/deflatestatic.lib" /Fe:small.exe || exit /b 4
"@
}
$env:TEMP=$env:TMP=$s
$inc="/I`"$g`" /I`"$g/stream`" /I`"$g/io`" /I`"$r/build/_deps/engine_xxhash-src`" /I`"$r/vendor/libdeflate`""
@"
@echo off
call "$Vcvars" >nul || exit /b 1
cd /d "$s"
cl /c /nologo /O2 /Ob2 /MT /std:c++20 /EHsc /DNDEBUG /DNOMINMAX /arch:AVX2 /utf-8 $inc stream.cpp || exit /b 2
cd /d "$r/build"
link /nologo /incremental:no /out:"$s/variant.exe" /implib:"$s/variant.lib" /manifest:embed "/manifestinput:$r/src/long-paths.manifest" fw3.dir/Release/main.obj fw3.dir/Release/conflict.res "$s/stream.obj" AST/Gen3/Release/fw3_ast_gen3.lib vendor/miniz/Release/miniz.lib vendor/libdeflate/Release/deflatestatic.lib Release/fw3_ui.lib advapi32.lib ntdll.lib kernel32.lib user32.lib gdi32.lib winspool.lib shell32.lib ole32.lib oleaut32.lib uuid.lib comdlg32.lib || exit /b 5
$probes
"@|Set-Content "$s/build.cmd" -Encoding ascii
& "$s/build.cmd"
if($LASTEXITCODE){throw 'build'}
