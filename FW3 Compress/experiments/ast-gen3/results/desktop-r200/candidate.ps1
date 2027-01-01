param([string]$Scratch,[string]$Vcvars='C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat')
$ErrorActionPreference='Stop'
$r=(Resolve-Path "$PSScriptRoot/../../../..").Path
$g="$r/AST/Gen3";$s=$Scratch
$env:TEMP=$env:TMP=$s
$inc="/I`"$s`" /I`"$g`" /I`"$g/stream`" /I`"$g/io`" /I`"$r/build/_deps/engine_xxhash-src`" /I`"$r/vendor/libdeflate`" /I`"$r/build/_deps/engine_zstd-src/lib`""
$libs=' fw3.dir/Release/conflict.res AST/Gen3/Release/fw3_ast_gen3.lib vendor/miniz/Release/miniz.lib vendor/libdeflate/Release/deflatestatic.lib Release/fw3_ui.lib advapi32.lib ntdll.lib kernel32.lib user32.lib gdi32.lib winspool.lib shell32.lib ole32.lib oleaut32.lib uuid.lib comdlg32.lib'
python -X utf8 "$PSScriptRoot/candidate.py" $s
if($LASTEXITCODE){throw 'generate'}
@"
@echo off
call "$Vcvars" >nul || exit /b 1
cd /d "$s" || exit /b 1
cl /c /nologo /O2 /Ob2 /MT /std:c++20 /EHsc /DNDEBUG /DNOMINMAX /utf-8 $inc /I"$r/src" archive.cpp || exit /b 3
cl /c /nologo /O2 /Ob2 /MT /std:c++20 /EHsc /DNDEBUG /utf-8 $inc /I"$r/src" file.cpp tree.cpp || exit /b 3
cl /c /nologo /O2 /Ob2 /MT /std:c++20 /EHsc /DNDEBUG /DNOMINMAX /utf-8 /arch:AVX2 $inc stream.cpp || exit /b 4
cl /c /nologo /O2 /Ob2 /MT /std:c++20 /EHsc /DNDEBUG /D_MBCS /DWIN32 /D_WINDOWS /DMINIZ_STATIC_DEFINE /utf-8 $inc /I"$r/src" /I"$r/vendor/miniz" /I"$r/build/vendor/miniz" /I"$r/../FW3 UI_Core" main.cpp || exit /b 5
cl /nologo /O2 /MT /std:c++20 /EHsc /DNDEBUG "$PSScriptRoot/../desktop-r155/compare.cpp" /Fe:compare.exe || exit /b 7
cd /d "$r/build" || exit /b 4
link /nologo /incremental:no /out:"$s/trial.exe" /implib:"$s/trial.lib" /manifest:embed "/manifestinput:$r/src/long-paths.manifest" "$s/file.obj" "$s/tree.obj" "$s/archive.obj" "$s/main.obj" "$s/stream.obj"  $libs || exit /b 5
"@|Set-Content "$s/build.cmd" -Encoding ascii
& "$s/build.cmd"
if($LASTEXITCODE){throw 'build'}
