#!/bin/sh
# Builds libdragon (submodule) + the menu inside the locally-built CI image (n64menu-ci).
set -e
cd "$(dirname "$0")"
docker run --rm --platform linux/amd64 -v "$PWD":/w -w /w n64menu-ci bash -lc '
  set -e
  export N64_INST=${N64_INST:-/opt/libdragon}
  export PATH=$N64_INST/bin:$PATH
  echo "N64_INST=$N64_INST gcc=$(mips64-elf-gcc --version | head -1)"
  if [ ! -f $N64_INST/include/n64.mk ]; then
    echo "== building libdragon"; (cd libdragon && ./build.sh --no-examples) > /w/libdragon-build.log 2>&1 || { tail -30 /w/libdragon-build.log; exit 1; }
  fi
  echo "== building menu"; make all -j8 FLAGS=-DNDEBUG 2>&1 | tail -40
  ls -la output/*.n64 build/ra_agent.bin 2>/dev/null || true
'
