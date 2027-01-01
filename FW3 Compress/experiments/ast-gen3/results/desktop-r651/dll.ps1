param([string]$Scratch,[string]$Llvm,[string]$Vcvars,[string]$Extra='/DROUTE_METER',[string]$Patch='')
$ErrorActionPreference='Stop'
$r=(Resolve-Path "$PSScriptRoot/../../../..").Path
$g="$r/AST/Gen3"
New-Item -ItemType Directory -Force $Scratch,"$Scratch/src","$Scratch/experiments"|Out-Null
Copy-Item "$g/src/ast" "$Scratch/src" -Recurse -Force
Copy-Item "$g/experiments/ast-research" "$Scratch/experiments" -Recurse -Force
$builder="$Scratch/src/ast/build-duo.ps1"
$s=Get-Content $builder -Raw
$s=$s.Replace('$root/../../vendor/ast1989/lib',"$r/vendor/ast1989/lib").Replace('/DDUO_KERNELS',"$Extra /DDUO_KERNELS")
$s|Set-Content $builder -Encoding ascii
if($Patch){
    python -X utf8 "$PSScriptRoot/$Patch" "$Scratch/experiments/ast-research"
    if($LASTEXITCODE){throw 'patch'}
}
$env:TEMP=$env:TMP=$Scratch
& $builder $Scratch $Llvm $Vcvars "$r/build/_deps/engine_xxhash-src"
