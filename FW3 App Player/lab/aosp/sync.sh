#!/bin/bash
set -eu
cd ~/android
exec 9>~/sync.lock
flock -n 9 || exit 1
mkdir -p ~/logs
rm -f ~/synced
export PATH=/usr/local/bin:/usr/bin:/bin
export GIT_TERMINAL_PROMPT=0
export REPO_NO_INTERACTIVE=1
for jobs in 6 4 3 2 2; do
  date -Is
  echo "sync workers=$jobs"
  if repo sync -c --no-tags --no-clone-bundle --no-use-superproject --retry-fetches=2 -j"$jobs" --fail-fast >~/logs/sync-$jobs-$$.log 2>&1; then
    date -Is
    echo synced
    touch ~/synced
    exit 0
  fi
  tail -12 ~/logs/sync-$jobs-$$.log
  sleep 30
done
exit 1
