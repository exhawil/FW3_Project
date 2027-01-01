param([Parameter(Mandatory)][string]$Scratch,
      [ValidateSet('96','97','98','99','guards','phase')][string]$Trial='99',
      [string]$Vcvars='C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat')
$ErrorActionPreference='Stop'
$base=(Resolve-Path "$PSScriptRoot/../..").Path
$repo=(Resolve-Path "$base/../..").Path
$llvm=((Get-Content "$repo/build/CMakeCache.txt" | Where-Object { $_.StartsWith('AST_LLVM_DIR:PATH=') }) -split '=',2)[1]
$work=(New-Item -ItemType Directory $Scratch).FullName
$env:TEMP=$env:TMP=$work
$vars=& cmd.exe /d /s /c "call `"$Vcvars`" >nul && set"
if($LASTEXITCODE){throw 'MSVC environment'}
foreach($line in $vars){
    if($line -match '^([^=]+)=(.*)$'){[Environment]::SetEnvironmentVariable($Matches[1],$Matches[2],'Process')}
}
$opts=@()
$unit=$Trial
if($Trial -match '^9[6-9]$'){$unit='screen';$opts+="/DROUND=$Trial"}
Push-Location $work
try{
    & "$llvm/clang-cl.exe" @opts /nologo /clang:-O3 /clang:-march=x86-64-v3 /c /DNDEBUG /O2 /std:c++20 /EHsc /MD /utf-8 /DNOMINMAX "/I$base" "/I$repo/experiments/ast-research" "/I$repo/build/_deps/engine_xxhash-src" "$PSScriptRoot/$unit.cpp" /Fotrial.obj
    if($LASTEXITCODE){throw 'compile'}
    & link.exe /nologo "/out:$Trial.exe" trial.obj
    if($LASTEXITCODE){throw 'link'}
}finally{Pop-Location}
