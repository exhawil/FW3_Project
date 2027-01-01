param([string]$Scratch,[string]$Vcvars='C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat')
$ErrorActionPreference='Stop'
$r=(Resolve-Path "$PSScriptRoot/../../../..").Path
$g="$r/AST/Gen3";$s=$Scratch
$env:TEMP=$env:TMP=$s
$a=[IO.File]::ReadAllText("$g/archive.cpp")
$a=$a.Replace('void batch(U count,unsigned workers,auto visit){','void batch(U count,unsigned workers,auto visit){ if(std::getenv("AST_SERIAL"))workers=1;').Replace('if(extraction && extraction->freshLocalNtfs','if(!std::getenv("AST_NOAHEAD") && extraction && extraction->freshLocalNtfs')
[IO.File]::WriteAllText("$s/archive.cpp",$a)
$inc="/I`"$g`" /I`"$g/stream`" /I`"$g/io`" /I`"$r/build/_deps/engine_xxhash-src`" /I`"$r/vendor/libdeflate`" /I`"$r/build/_deps/engine_zstd-src/lib`""
$libs='fw3.dir/Release/main.obj fw3.dir/Release/conflict.res AST/Gen3/Release/fw3_ast_gen3.lib vendor/miniz/Release/miniz.lib vendor/libdeflate/Release/deflatestatic.lib Release/fw3_ui.lib advapi32.lib ntdll.lib kernel32.lib user32.lib gdi32.lib winspool.lib shell32.lib ole32.lib oleaut32.lib uuid.lib comdlg32.lib'
@"
@echo off
call "$Vcvars" >nul || exit /b 1
cd /d "$s" || exit /b 1
cl /c /nologo /O2 /Ob2 /MT /std:c++20 /EHsc /DNDEBUG /DNOMINMAX /utf-8 $inc /I"$r/src" archive.cpp || exit /b 2
cl /nologo /O2 /MT /std:c++20 /EHsc /DNDEBUG "$PSScriptRoot/compare.cpp" /Fe:compare.exe || exit /b 7
cl /c /nologo /O2 /Ob2 /MT /std:c++20 /EHsc /DNDEBUG /DNOMINMAX /utf-8 /arch:AVX2 $inc "$PSScriptRoot/common.cpp" || exit /b 3
cd /d "$r/build" || exit /b 4
link /nologo /incremental:no /out:"$s/toggle.exe" /implib:"$s/toggle.lib" /manifest:embed "/manifestinput:$r/src/long-paths.manifest" "$s/archive.obj" $libs || exit /b 5
link /nologo /incremental:no /out:"$s/common.exe" /implib:"$s/common.lib" /manifest:embed "/manifestinput:$r/src/long-paths.manifest" "$s/archive.obj" "$s/common.obj" "$s/gen1/Release/codec1.lib" "$s/gen1/_deps/engine_zstd-build/lib/Release/zstd_static.lib" $libs || exit /b 6
"@|Set-Content "$s/common.cmd" -Encoding ascii
& "$s/common.cmd"
if($LASTEXITCODE){throw 'build'}
