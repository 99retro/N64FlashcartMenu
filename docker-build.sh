#!/bin/sh
# Builds libdragon (submodule, preview branch) and then the menu inside the public libdragon image.
set -e
cd "$(dirname "$0")"
docker run --rm --platform linux/amd64 -v "$PWD":/w -w /w anacierdem/libdragon:latest sh -c '
  set -e
  export N64_INST=/usr/local
  if [ ! -f /tmp/.libdragon_built ]; then
    echo "== building libdragon submodule"; make -C libdragon -j8 install >/tmp/libdragon.log 2>&1 || { tail -30 /tmp/libdragon.log; exit 1; }
    make -C libdragon tools-install >/tmp/libdragon-tools.log 2>&1 || true
  fi
  echo "== building menu"; make -j8 2>&1 | tail -40
  ls -la output/*.n64 build/ra_agent.bin 2>/dev/null || true
'
