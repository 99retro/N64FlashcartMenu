#!/bin/sh
# Builds libdragon (submodule) into ./.n64inst (persisted) + the menu, inside the local CI image.
# Usage: ./docker-build.sh            (release, -DNDEBUG)
#        FLAGS= ./docker-build.sh     (debug build with debugf over USB)
set -e
cd "$(dirname "$0")"
docker run --rm --platform linux/amd64 -e FLAGS="${FLAGS--DNDEBUG}" -v "$PWD":/w -w /w n64menu-ci bash -lc '
  set -e
  export N64_INST=/w/.n64inst
  export PATH=/opt/libdragon/bin:$N64_INST/bin:$PATH
  if [ ! -x $N64_INST/bin/mips64-elf-gcc ]; then echo "== seeding toolchain into $N64_INST"; mkdir -p $N64_INST; cp -a /opt/libdragon/. $N64_INST/; fi
  if [ ! -f $N64_INST/include/n64.mk ]; then
    echo "== building libdragon into $N64_INST"; (cd libdragon && ./build.sh --no-examples) > /w/libdragon-build.log 2>&1 || { tail -30 /w/libdragon-build.log; exit 1; }
  fi
  echo "== building menu (FLAGS=$FLAGS)"; rm -rf build/menu build/boot build/*.elf build/*.dfs output/*.n64
  make all -j8 FLAGS="$FLAGS" 2>&1 | grep -iE "error|\[Z64\]" | head -10
  ls -la output/sc64menu.n64 build/ra_agent.bin
'
