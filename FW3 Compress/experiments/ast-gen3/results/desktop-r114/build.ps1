param([Parameter(Mandatory)][string]$Control,[Parameter(Mandatory)][string]$Scratch,
      [Parameter(Mandatory)][string]$Trial,
      [string]$Vcvars='C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat')
$ErrorActionPreference='Stop'
$base=(Resolve-Path "$PSScriptRoot/../..").Path
$repo=(Resolve-Path "$base/../..").Path
$llvm=((Get-Content "$repo/build/CMakeCache.txt"|Where-Object { $_.StartsWith('AST_LLVM_DIR:PATH=') }) -split '=',2)[1]
$xx="$repo/build/_deps/engine_xxhash-src"
$work=(New-Item -ItemType Directory $Scratch).FullName
$env:TEMP=$env:TMP=$work
foreach($part in 'src','vendor','experiments','duo-objects'){
    Copy-Item -LiteralPath "$Control/$part" -Destination $work -Recurse
}
$lab="$work/experiments/ast-research"
$build="$work/src/ast/build-duo.ps1"
$body=[IO.File]::ReadAllText($build).Replace('& "$Llvm/clang-cl.exe" @argsCommon @c','').Replace("if(`$LASTEXITCODE){throw 'AST C build'}",'')
python "$PSScriptRoot/$Trial.py" $lab
if($LASTEXITCODE){throw 'transform'}
$body=$body.Replace('/DSHORT_PARSER=573 @cpp','/DSHORT_PARSER=573 duo-pair.cpp')
if($Trial -in 'cost122','replay123','rotate124'){$body=$body.Replace('573 duo-pair.cpp','573 duo-pair.cpp cmd-native.cpp')}
[IO.File]::WriteAllText($build,$body)
& $build -Out $work -Llvm $llvm -Vcvars $Vcvars -Xxh $xx
Copy-Item "$work/FW3Ast.dll" "$work/route.dll"
Copy-Item "$PSScriptRoot/../desktop-r82/paired.cpp" "$work/paired82.cpp"
if($Trial -eq 'rotate124'){
    python "$PSScriptRoot/driver.py" "$work/paired82.cpp"
    if($LASTEXITCODE){throw 'driver transform'}
}
$header=[IO.File]::ReadAllText("$base/route-run.hpp").Replace('active(pack?trialPath().c_str():file)','active(file)').Replace('../ast-research/',($repo.Replace('\','/')+'/experiments/ast-research/'))
[IO.File]::WriteAllText("$work/route-pair.hpp",$header)
Push-Location $work
try{
    $options=@()
    if($Trial -notin 'audit114','cost122','replay123'){$options+='/DPER_ARM'}
    & "$llvm/clang-cl.exe" @options /nologo /clang:-O3 /clang:-march=x86-64-v3 /c /DNDEBUG /O2 /std:c++20 /EHsc /MD /utf-8 /DNOMINMAX "/I$xx" "/I$base" paired82.cpp
    if($LASTEXITCODE){throw 'driver'}
    & link.exe /nologo /out:paired82.exe paired82.obj
    if($LASTEXITCODE){throw 'driver link'}
}finally{Pop-Location}
