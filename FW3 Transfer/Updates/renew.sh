#!/bin/bash
# Called only on a catalog read in the final seven days. Caller owns publish.lock.
set -euo pipefail
umask 077
work=$(mktemp -d .renew.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
openssl cms -verify -binary -inform DER -in "$1" -nointern -certfile keys/release.crt -noverify -out "$work/old"
now=$(date +%s)
read -r tag issued expires < "$work/old"
[[ $tag == FW3-1 && $issued -le $((now+300)) ]]
((expires <= now+604800)) || exit 0
tail -n +2 "$work/old" > "$work/entries"
[[ $(wc -l < "$work/entries") == 14 ]]
while read -r app ver bytes digest; do
    [[ $digest =~ ^[a-f0-9]{64}$ && $(stat -c %s "public/$digest.msi") == "$bytes" ]]
    echo "$digest  public/$digest.msi" | sha256sum -c - >/dev/null
done < "$work/entries"
{ echo "FW3-1 $now $((now+7776000))"; cat "$work/entries"; } > "$work/catalog"
openssl cms -sign -binary -nodetach -md sha256 -in "$work/catalog" -signer keys/release.crt -inkey keys/release.key -outform DER -out "$work/new"
openssl cms -verify -binary -inform DER -in "$work/new" -nointern -certfile keys/release.crt -noverify -out "$work/check"
cmp "$work/catalog" "$work/check"
chmod 644 "$work/new"
mv "$work/new" "$1"
