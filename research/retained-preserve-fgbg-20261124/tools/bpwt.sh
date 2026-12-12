#!/bin/bash
# Isolated BlackParrot worktree for a sim RTL variant: bpwt.sh <name> <base-ref>
# Creates /home/coyang/bp-wt/<name> on branch sim/<name> from <base-ref> and links
# the nested external/ submodules from the main BP tree (same gitlinks assumed;
# fine for RTL experiments, not for routing). Prints the path.
set -e
M=/home/coyang/bp-retained-preserve-20261124
W=/home/coyang/bp-wt/$1
if [ ! -d "$W" ]; then
  mkdir -p /home/coyang/bp-wt
  git -C $M worktree add -q -b sim/$1 "$W" "$2" >&2
  rmdir "$W"/external/* 2>/dev/null || true
  for s in basejump_stl bedrock HardFloat; do rm -rf "$W/external/$s"; ln -s $M/external/$s "$W/external/$s"; done
fi
echo "$W"
