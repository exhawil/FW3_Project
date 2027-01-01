param([Parameter(Mandatory)][string]$Scratch,[ValidateSet(134,141,142,143)][int]$Mode=134,
[string]$Vcvars='C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat')
$ErrorActionPreference='Stop'
$r=(Resolve-Path "$PSScriptRoot/../../../..").Path
$g="$r/AST/Gen3"
$s="$Scratch/v$Mode"
python "$PSScriptRoot/prepare.py" $s $Mode
if($LASTEXITCODE){throw 'patch'}
$env:TEMP=$env:TMP=$s
$inc="/I`"$s`" /I`"$g`" /I`"$g/stream`" /I`"$g/io`" /I`"$r/build/_deps/engine_xxhash-src`" /I`"$r/vendor/libdeflate`""
@"
@echo off
call "$Vcvars" >nul || exit /b 1
cd /d "$s"
cl /c /nologo /O2 /Ob2 /MT /std:c++20 /EHsc /DNDEBUG /DNOMINMAX /arch:AVX2 /utf-8 $inc stream.cpp || exit /b 2
cl /c /nologo /O2 /Ob2 /MT /std:c++20 /EHsc /DNDEBUG /DNOMINMAX /utf-8 $inc /I"$r/src" archive.cpp || exit /b 6
cl /c /nologo /O2 /Ob2 /MT /std:c++20 /EHsc /DNDEBUG /D_MBCS /DWIN32 /D_WINDOWS /DMINIZ_STATIC_DEFINE /utf-8 $inc /I"$r/src" /I"$r/vendor/miniz" /I"$r/build/vendor/miniz" /I"$r/../FW3 UI_Core" main.cpp || exit /b 3
cd /d "$r/build"
link /nologo /incremental:no /out:"$s/variant.exe" /implib:"$s/variant.lib" /manifest:embed "/manifestinput:$r/src/long-paths.manifest" "$s/main.obj" fw3.dir/Release/conflict.res "$s/stream.obj" "$s/archive.obj" AST/Gen3/Release/fw3_ast_gen3.lib vendor/miniz/Release/miniz.lib vendor/libdeflate/Release/deflatestatic.lib Release/fw3_ui.lib advapi32.lib ntdll.lib kernel32.lib user32.lib gdi32.lib winspool.lib shell32.lib ole32.lib oleaut32.lib uuid.lib comdlg32.lib || exit /b 5

"@|Set-Content "$s/build.cmd" -Encoding ascii
& "$s/build.cmd"
if($LASTEXITCODE){throw 'build'}
