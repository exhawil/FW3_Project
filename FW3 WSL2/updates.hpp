#pragma once
// Included by runtime.cpp. Only fixed repository IDs may be used for unattended discovery.
namespace {
struct Component {
    Text id, local, remote;
    bool newer=false;
};
bool releaseNumber(const Text& value,std::array<int,3>& numbers){
    if(value.empty()||value.size()>23)return false;
    size_t i=0;
    for(size_t field=0;field<3;++field){
        if(i==value.size()||value[i]<L'0'||value[i]>L'9')return false;
        int n=0;
        while(i<value.size()&&value[i]>=L'0'&&value[i]<=L'9'){
            if(n>99999)return false;
            n=10*n+(value[i++]-L'0');
        }
        numbers[field]=n;
        if(field<2&&(i==value.size()||value[i++]!=L'.'))return false;
    }
    return i==value.size();
}
bool componentId(const Text& s){
    return s==L"core"||s==L"autocomplete"||s==L"torch";
}
DWORD updateShell(const Text& script,const LineHandler& line){
    return process(systemTool(L"wsl.exe"),{L"-d",distro,L"-u",L"fw3",L"--cd",L"/home/fw3",
        L"--exec",L"/bin/bash",L"--noprofile",L"--norc",L"-c",script},true,false,nullptr,line);
}
constexpr auto inventory=LR"fw3(
set -eu
export LC_ALL=C PIP_DISABLE_PIP_VERSION_CHECK=1 PIP_NO_INPUT=1 PIP_NO_CACHE_DIR=1
version(){ /usr/bin/python3 -I -c 'import sys,tomllib; print(tomllib.load(open(sys.argv[1],"rb"))["project"]["version"])' "$1"; }
get(){ curl -q -fsSL --proto '=https' --proto-redir '=https' --connect-timeout 4 --max-time 10 "$1"; }
github(){ get "https://api.github.com/repos/$1/releases/latest" | /usr/bin/python3 -I -c 'import sys,json; x=json.load(sys.stdin); print(x["tag_name"].removeprefix("v") if not x["prerelease"] and not x["draft"] else "-")'; }
row(){
  local id="$1" installed="$2" latest
  shift 2
  latest=$("$@" 2>/dev/null) || latest=-
  printf '%s %s %s\n' "$id" "$installed" "$latest"
}
torch=$(venv/bin/python -I -c 'import importlib.metadata as m; print(m.version("torch"))' 2>/dev/null) || torch=-
torchIndex(){
  case "$torch" in
    *+cu[0-9][0-9][0-9]|*+cpu) channel=$(echo "$torch"|cut -d+ -f2) ;;
    *) return 1;;
  esac
  timeout 16 venv/bin/python -I -m pip index versions torch --timeout 7 --retries 0 --index-url "https://download.pytorch.org/whl/$channel" | sed -n 's/^torch (\([0-9.]*\).*$/\1/p'
}
if [ -s .fw3-updates/previous/info ];then printf 'backup %s\n' "$(cat .fw3-updates/previous/info)";fi
row core "$(version ComfyUI/pyproject.toml)" github Comfy-Org/ComfyUI &
row torch "$(echo "$torch"|cut -d+ -f1)" torchIndex &
base=ComfyUI/custom_nodes
if [ -f "$base/ComfyUI-Autocomplete-Plus/pyproject.toml" ];then
 row autocomplete "$(version "$base/ComfyUI-Autocomplete-Plus/pyproject.toml")" github newtextdoc1111/ComfyUI-Autocomplete-Plus &
fi
wait
)fw3";
std::vector<Component> inspectUpdates(Text& backup){
    std::vector<Component> rows;
    auto code=updateShell(inventory,[&](const std::string& line){
        std::wistringstream stream(Text(line.begin(),line.end()));
        Text key,local,remote;
        stream>>key>>local>>remote;
        std::array<int,3> a{},b{};
        if(key==L"backup"){
            if(componentId(local)&&releaseNumber(remote,b))backup=local+L" "+remote;
        }else if(componentId(key)&&releaseNumber(local,a)){
            const bool ok=releaseNumber(remote,b);
            rows.push_back({key,local,ok?remote:L"-",ok&&b>a});
        }
    });
    if(code||(rows.empty()&&backup.empty()))throw Text(L"설치 버전을 읽지 못했습니다. 설치 점검 및 복구를 확인하세요.");
    return rows;
}
}
Text checkUpdates(){
    if(!installed())throw Text(L"먼저 ComfyUI를 설치하세요.");
    Text backup,info;
    const auto rows=inspectUpdates(backup);
    for(auto key:{L"core",L"autocomplete",L"torch"})
        for(auto& row:rows)if(row.id==key)info+=row.id+L" "+row.local+L" "+row.remote+(row.newer?L" 1\n":L" 0\n");
    if(!backup.empty())info+=L"backup "+backup+L"\n";
    return info;
}
namespace {
constexpr auto transaction=LR"fw3(
set -euo pipefail
umask 077
export PIP_NO_CACHE_DIR=1 PIP_DISABLE_PIP_VERSION_CHECK=1 PIP_NO_INPUT=1 PIP_TIMEOUT=60 PIP_RETRIES=3
base=/home/fw3/.fw3-updates
mkdir -p "$base"
exec 9>"$base/lock"
flock -n 9
prev="$base/previous"
rollback=0
if [ "$kind" = rollback ];then
  rollback=1
  read -r kind want < "$prev/info"
  work="$prev"
else
  work=$(mktemp -d "$base/stage.XXXXXXXX")
fi
case "$kind" in
 core) target=ComfyUI ;;
 autocomplete) target=ComfyUI/custom_nodes/ComfyUI-Autocomplete-Plus ;;
 torch) target= ;;
 *) exit 1;;
esac
[[ "$want" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]
py="$work/venv/bin/python"
src="$work/source"
version(){ /usr/bin/python3 -I -c 'import sys,tomllib; print(tomllib.load(open(sys.argv[1],"rb"))["project"]["version"])' "$1/pyproject.toml"; }
torchVersion(){ "$1" -I -c 'import importlib.metadata as m; print(m.version("torch"))'; }
fetch(){ curl -q -fsSL --proto '=https' --proto-redir '=https' --retry 2 --connect-timeout 10 --max-time 300 "$1" -o "$2"; }
phase(){ echo "progress $1"; }
swap(){ mv -T --exchange --no-copy -- "$1" "$2"; }
moved=()
codeSwapped=0
envSwapped=0
complete=0
cleanup(){
  rc=$?
  trap - EXIT HUP INT TERM
  if [ "$complete" = 0 ];then
    if [ "$envSwapped" = 1 ];then swap venv "$work/venv" || exit 91;fi
    if [ "$codeSwapped" = 1 ];then swap "$target" "$src" || exit 91;fi
    for name in "${moved[@]}";do mv -T -- "$src/$name" "$target/$name" || exit 91;done
    if [ "$rollback" = 0 ];then rm -rf -- "$work";fi
  fi
  exit "$rc"
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
phase 10
if [ "$rollback" = 0 ];then
  # Do not hard-link a mutable Python installation. The installed packages stay untouched.
  if [ "$kind" != autocomplete ];then
    cp -a --reflink=auto venv "$work/venv"
    "$py" -I -m pip list --format=freeze | grep -Ei '^(torch|torchvision|torchaudio|triton|nvidia-.*|cuda-.*)==' > "$work/constraints"
  fi
  phase 30
  if [ "$kind" = torch ];then
    old=$(torchVersion venv/bin/python)
    channel=$(echo "$old"|cut -d+ -f2)
    [[ "$channel" =~ ^(cu[0-9]{3}|cpu)$ ]]
    printf 'torch %s\n' "${old%%+*}" > "$work/info"
    runtime=("torch==$want+$channel" torchvision)
    if grep -qi '^torchaudio==' "$work/constraints";then runtime+=(torchaudio);fi
    phase 45
    "$py" -I -m pip install --upgrade --only-binary=:all: --index-url "https://download.pytorch.org/whl/$channel" "${runtime[@]}" >&2
    test "$(torchVersion "$py")" = "$want+$channel"
  else
    printf '%s %s\n' "$kind" "$(version "$target")" > "$work/info"
    case "$kind" in
      core) repo=Comfy-Org/ComfyUI; ref=refs/tags/v$want;;
      autocomplete) repo=newtextdoc1111/ComfyUI-Autocomplete-Plus; ref=refs/tags/v$want;;
    esac
    fetch "https://codeload.github.com/$repo/tar.gz/$ref" "$work/source.tgz"
    mkdir "$src"
    /usr/bin/python3 -I -c 'import sys,tarfile
with tarfile.open(sys.argv[1]) as f:
 for entry in f:
  if not (entry.isfile() or entry.isdir()): continue
  entry.name=entry.name.partition("/")[2]
  if entry.name: f.extract(entry,sys.argv[2],filter="data")' "$work/source.tgz" "$src"
    test "$(version "$src")" = "$want"
    rm -f "$work/source.tgz"
    phase 45
    case "$kind" in
      core)
        test -s "$src/main.py";test -s "$src/requirements.txt"
        touch "$src/.source-ready"
        "$py" -I -m pip install -c "$work/constraints" -r "$src/requirements.txt" >&2;;
      autocomplete)
        test -s "$src/__init__.py"
)fw3" LR"fw3(        # A new dependency must not change the active environment without a snapshot.
        if [ -s "$src/requirements.txt" ];then
          cp -a --reflink=auto venv "$work/venv"
          "$py" -I -m pip list --format=freeze | grep -Ei '^(torch|torchvision|torchaudio|triton|nvidia-.*|cuda-.*)==' > "$work/constraints"
          "$py" -I -m pip install -c "$work/constraints" -r "$src/requirements.txt" >&2
        fi;;
    esac
  fi
  if [ -d "$work/venv" ];then
    # pip creates console launchers with the staging path in the shebang.
    for launcher in "$work/venv/bin/"*;do
      if [ -f "$launcher" ] && [ ! -L "$launcher" ] && grep -q "^#!$work/venv/bin/" "$launcher";then
        sed -i "1s|^#!$work/venv/bin/|#!/home/fw3/venv/bin/|" "$launcher"
      fi
    done
  fi
fi
phase 75
if [ -n "$target" ];then
  test -d "$src"; test -d "$target"; test ! -L "$target"
  test "$(version "$src")" = "$want"
  /usr/bin/python3 -I -m compileall -q "$src" >&2
fi
if [ -d "$work/venv" ];then
  "$py" -I -m pip check >&2
  "$py" -I -c 'import torch,torchvision,aiohttp,comfyui_frontend_package
if "+cu" in torch.__version__ and not torch.cuda.is_available():raise RuntimeError("CUDA unavailable")' >&2
fi
phase 85
# Avoid a signal between a successful rename and its matching rollback flag.
trap '' HUP INT TERM
# Keep data on the same filesystem. Only the selected code tree changes hands.
preserve=()
if [ "$kind" = core ];then preserve=(models user input output temp custom_nodes extra_model_paths.yaml);fi
if [ "$kind" = autocomplete ];then preserve=(data csv_meta.json);fi
for name in "${preserve[@]}";do
  if [ -e "$target/$name" ] || [ -L "$target/$name" ];then
    if [ -e "$src/$name" ];then mv -T "$src/$name" "$work/packaged-$name";fi
    mv -T "$target/$name" "$src/$name"
    moved+=("$name")
  fi
done
if [ -n "$target" ];then swap "$target" "$src";codeSwapped=1;fi
if [ -d "$work/venv" ];then swap venv "$work/venv";envSwapped=1;fi
trap 'exit 1' HUP INT TERM
phase 92
test -s ComfyUI/main.py
if [ "$kind" = torch ];then actual=$(torchVersion venv/bin/python);test "${actual%%+*}" = "$want";fi
if [ "$rollback" = 0 ];then
  # Verify startup with private data paths before committing the backup.
  mkdir -p "$work/check"/{user,input,output,temp}
  (cd ComfyUI; timeout -k 10 150 ../venv/bin/python -B main.py --cpu --quick-test-for-ci --disable-all-custom-nodes \
    --user-directory "$work/check/user" --input-directory "$work/check/input" --output-directory "$work/check/output" --temp-directory "$work/check/temp" 2>&1 | tee "$work/check/start.log" >&2)
  rm -rf -- "$work/check"
  trap '' HUP INT TERM
  if [ -d "$prev" ];then swap "$work" "$prev";else mv -T "$work" "$prev";fi
  complete=1
  if [ -d "$work" ];then rm -rf -- "$work" || true;fi
else
  complete=1
  rm -rf -- "$prev" || true
fi
phase 100
)fw3";

Text manageUpdate(const Text& action,const Progress& report){
    if(!installed())throw Text(L"먼저 ComfyUI를 설치하세요.");
    if(reachable()||!linuxRun(owns))throw Text(L"ComfyUI를 중지한 뒤 다시 시도하세요.");
    Text key=L"rollback",version=L"0.0.0";
    if(action!=L"rollback"){
        std::wistringstream args(action);
        Text verb,expected,extra,backup;
        args>>verb>>key>>expected>>extra;
        if(verb!=L"upgrade"||!componentId(key)||!extra.empty())throw Text(L"업데이트 항목을 확인하세요.");
        report(3,L"업데이트 확인",L"설치 버전과 배포 버전 확인 중");
        auto rows=inspectUpdates(backup);
        auto it=std::find_if(rows.begin(),rows.end(),[&](const Component& c){return c.id==key;});
        if(it==rows.end()||it->remote==L"-")throw Text(L"배포 버전을 확인할 수 없습니다.");
        if(!it->newer)throw Text(L"설치할 새 버전이 없습니다.");
        if(!expected.empty()&&expected!=it->remote)throw Text(L"배포 버전이 변경되었습니다. 새로 고침하세요.");
        version=it->remote;
        if(key!=L"autocomplete"&&fs::space(home()).available<(key==L"torch"?18000000000ULL:10000000000ULL))
            throw Text(L"업데이트 준비 공간이 부족합니다. 본체·노드는 10 GB, PyTorch는 18 GB를 권장합니다.");
    }
    const bool restore=key==L"rollback";
    report(6,restore?L"이전 버전 복원":L"업데이트 준비",L"ComfyUI 상태 확인");
    if(reachable()||!linuxRun(owns))throw Text(L"ComfyUI를 중지한 뒤 다시 시도하세요.");
    const auto code=updateShell(L"kind="+key+L"\nwant="+version+L"\n"+transaction,[&](const std::string& s){
        if(!s.starts_with("progress "))return;
        int p=std::atoi(s.c_str()+9);
        report(p,restore?L"이전 버전 복원":L"업데이트 · "+version,
            p==10?L"복구 환경 준비":p==30?L"배포 파일 내려받기":p==45?L"필수 패키지 설치":
            p==75?L"버전과 의존성 검사":p==85?L"설치 파일 전환":p==92?L"실행 환경 확인":L"완료");
    });
    if(code==91)throw Text(L"자동 복원에 실패했습니다. 추가 변경을 중단하고 launcher.log를 확인하세요.");
    if(code==93)throw Text(L"커스텀 노드 연동에 실패해 이전 버전으로 복원했습니다.");
    if(code)throw Text(restore?L"이전 버전을 복원할 수 없습니다. launcher.log를 확인하세요.":
        L"업데이트가 완료되지 않았습니다. 기존 버전을 유지합니다. launcher.log를 확인하세요.");
    return restore?L"이전 버전을 복원했습니다.":L"업데이트 완료 · "+version;
}
}
