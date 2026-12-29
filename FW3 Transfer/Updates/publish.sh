#!/bin/bash
# Serialize SSH releases, candidate publication and expiry renewal.
set -euo pipefail
umask 077
[[ $# -ge 3 && $2 =~ ^[0-9a-f]{64}$ && $3 =~ ^[0-9a-f]{64}$ ]]
src=$(realpath "$1")
cd "$(dirname "$0")"
exec 9>publish.lock
flock -w 30 9 || { echo "Another release is being published." >&2; exit 1; }
[[ ! -d trial ]] || { echo "Pending pilot release" >&2; exit 1; }
base=$(printf '%064d' 0)
if [[ -f last-release.txt ]]; then base=$(sha256sum last-release.txt | cut -d' ' -f1); fi
[[ $base == "$3" ]] || { echo "Server release changed during build. Run again." >&2; exit 1; }
work=$(mktemp -d ./.release.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
install -m 600 "$src/release.txt" "$work/list"
echo "$2  $work/list" | sha256sum -c -
now=$(date +%s)
echo "FW3-1 $now $((now+90*86400))" > "$work/catalog"
declare -A known
changed=0
if [[ -f public/catalog.p7m ]]; then
    openssl cms -verify -binary -inform DER -in public/catalog.p7m -nointern -certfile keys/release.crt -noverify -out "$work/previous"
fi
while read -r app version sha extra; do
    [[ $app =~ ^FW3[A-Za-z0-9]+$ && $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ && $sha =~ ^[a-f0-9]{64}$ && -z $extra ]]
    [[ -z ${known[$app]:-} ]]
    if [[ -f last-release.txt ]]; then grep -q "^$app " last-release.txt; fi
    known[$app]=1
    old=$(awk -v app="$app" '$1==app{print $2}' last-release.txt 2>/dev/null || :)
    if [[ $old != "$version" ]]; then changed=1; fi
    if [[ -n $old ]]; then
        [[ $(printf '%s\n' "$old" "$version" | sort -V | tail -1) == "$version" ]]
        if [[ $old == "$version" ]]; then
            grep -Fqx "$app $version $sha" last-release.txt
            digest=$(awk -v app="$app" -v ver="$version" '$1==app && $2==ver{print $4}' "$work/previous")
            if [[ $digest =~ ^[a-f0-9]{64}$ && -f public/$digest.msi ]]; then
                echo "$digest  public/$digest.msi" | sha256sum -c - >/dev/null
                bytes=$(stat -c %s "public/$digest.msi")
                echo "$app $version $bytes $digest" >> "$work/catalog"
                echo "$app $version $bytes reused"
                continue
            fi
        fi
    fi
    pkg="$src/$app-Setup.msi"
    install -m 600 "$pkg" "$work/input"
    echo "$sha  $work/input" | sha256sum -c - >/dev/null
    out="$work/$app.msi"
    osslsigncode sign -certs keys/release.crt -key keys/release.key -h sha256 -in "$work/input" -out "$out" >"$work/sign.log" || { cat "$work/sign.log"; exit 1; }
    osslsigncode verify -CAfile keys/release.crt -in "$out" >"$work/verify.log" || { cat "$work/verify.log"; exit 1; }
    bytes=$(stat -c %s "$out")
    ((bytes <= 10000000))
    digest=$(sha256sum "$out" | cut -d' ' -f1)
    echo "$app $version $bytes $digest" >> "$work/catalog"
    chmod 644 "$out"
    mv "$out" "public/$digest.msi"
    echo "$app $version $bytes"
done < "$work/list"
[[ ${#known[@]} == 14 ]]
openssl cms -sign -binary -nodetach -md sha256 -in "$work/catalog" -signer keys/release.crt -inkey keys/release.key -outform DER -out "$work/catalog.p7m"
openssl cms -verify -binary -inform DER -in "$work/catalog.p7m" -nointern -certfile keys/release.crt -noverify -out "$work/verified"
cmp "$work/catalog" "$work/verified"
chmod 644 "$work/catalog.p7m"
chmod 644 "$work/list"
if [[ -n ${4:-} ]]; then
    [[ $4 =~ ^[a-f0-9]{64}$ && $changed == 1 ]]
    mkdir "$work/trial"
    echo "$4" > "$work/trial/pilot"
    mv "$work/list" "$work/catalog.p7m" "$work/trial/"
    mv "$work/trial" trial
    bash ./announce.sh trial/catalog.p7m
    exit 0
fi
mv "$work/list" last-release.txt
mv "$work/catalog.p7m" public/catalog.p7m
if ((changed)); then
    bash ./announce.sh
fi
echo "Published $2 ($changed)"
