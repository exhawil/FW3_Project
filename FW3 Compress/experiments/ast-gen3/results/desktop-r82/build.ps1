param([Parameter(Mandatory)][string]$Control,[Parameter(Mandatory)][string]$Scratch,
      [Parameter(Mandatory)][ValidateSet('audit82','fuse83','loop84','collect85','use85','rep86','span87','span88','span89')][string]$Trial,
      [string]$Profile,[string]$Vcvars='C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat')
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
$flags=''
if($Trial -eq 'collect85'){
    $flags='/clang:-fprofile-instr-generate '
    $body=$body.Replace('/incremental:no @objs','/incremental:no @objs /include:__llvm_profile_runtime clang_rt.profile-x86_64.lib')
}elseif($Trial -eq 'use85'){
    Copy-Item -LiteralPath $Profile -Destination "$work/train85.profdata"
    $flags='/clang:-fprofile-instr-use=../train85.profdata '
}else{
    python "$PSScriptRoot/$Trial.py" $lab
    if($LASTEXITCODE){throw 'transform'}
}
$body=$body.Replace('/DSHORT_PARSER=573 @cpp',"/DSHORT_PARSER=573 ${flags}duo-pair.cpp")
[IO.File]::WriteAllText($build,$body)
& $build -Out $work -Llvm $llvm -Vcvars $Vcvars -Xxh $xx
Copy-Item "$work/FW3Ast.dll" "$work/route.dll"
Copy-Item "$PSScriptRoot/paired.cpp" "$work/paired82.cpp"
$header=[IO.File]::ReadAllText("$base/route-run.hpp").Replace('active(pack?trialPath().c_str():file)','active(file)').Replace('../ast-research/',($repo.Replace('\','/')+'/experiments/ast-research/'))
[IO.File]::WriteAllText("$work/route-pair.hpp",$header)
Push-Location $work
try{
    $options=@()
    if($Trial -in 'span87','span88','span89'){$options+='/DPER_ARM'}
    & "$llvm/clang-cl.exe" @options /nologo /clang:-O3 /clang:-march=x86-64-v3 /c /DNDEBUG /O2 /std:c++20 /EHsc /MD /utf-8 /DNOMINMAX "/I$xx" "/I$base" paired82.cpp
    if($LASTEXITCODE){throw 'driver'}
    & link.exe /nologo /out:paired82.exe paired82.obj
    if($LASTEXITCODE){throw 'driver link'}
}finally{Pop-Location}
