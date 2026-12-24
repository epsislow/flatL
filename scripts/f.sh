#!/usr/bin/env bash
set -euo pipefail
if [ $# -lt 1 ]; then
	  echo "Usage: $0 <dld-name>" >&2
	    exit 1
fi
arg1="$1"
cd ~
termux-setup-storage
./install-flatl.sh "$arg1"

cd ~/flatL
git status
git add .
#make rebuild

