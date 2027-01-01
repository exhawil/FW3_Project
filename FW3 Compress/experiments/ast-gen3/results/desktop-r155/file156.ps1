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
python "$PSScriptRoot/file156.py" $s
if($LASTEXITCODE){throw 'generate'}
@"
@echo off
call "$Vcvars" >nul || exit /b 1
cd /d "$s" || exit /b 1
cl /c /nologo /O2 /Ob2 /MT /std:c++20 /EHsc /DNDEBUG /DNOMINMAX /utf-8 /arch:AVX2 $inc file156.cpp || exit /b 3
cd /d "$r/build" || exit /b 4
link /nologo /incremental:no /out:"$s/file156.exe" /implib:"$s/file156.lib" /manifest:embed "/manifestinput:$r/src/long-paths.manifest" "$s/archive.obj" "$s/file156.obj" $libs || exit /b 5
"@|Set-Content "$s/build156.cmd" -Encoding ascii
& "$s/build156.cmd"
if($LASTEXITCODE){throw 'build'}