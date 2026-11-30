#!/bin/bash
# Builds launcher.prx. Needs clang, ld.lld, llvm-objcopy, the OpenOrbis toolchain and orbis-compat.
#   OO_PS4_TOOLCHAIN   OpenOrbis toolchain      COMPAT  orbis-compat checkout, built
#   PROSPERO           prospero-win checkout (for wine/ps5/pw_wine_prx.h)
#   FSELF              create-fself for this machine
set -eu
cd "$(dirname "$0")"; HERE="$PWD"; OUT="$HERE/build"; mkdir -p "$OUT"; R="$HERE/../build-ps4-module"
: "${OO_PS4_TOOLCHAIN:?}" "${COMPAT:?}" "${PROSPERO:?}"; TC="$OO_PS4_TOOLCHAIN"; FSELF="${FSELF:-$TC/bin/linux/create-fself}"
[ -f launcher_font.h ] || python3 gen_font.py launcher_font.h
[ -f launcher_sounds.h ] || python3 gen_sounds.py launcher_sounds.h
CC="clang --target=x86_64-pc-freebsd12-elf -isysroot $TC -isystem $COMPAT/include -isystem $TC/include -fPIC -m64 -O2 -fno-stack-protector"
$CC -Wall -Wno-unused-function -c pcps4_launcher.c -o "$OUT/pcps4_launcher.o"
$CC -I"$PROSPERO/wine/ps5" -c launcher_desc.c -o "$OUT/launcher_desc.o"
llvm-objcopy --localize-symbol=module_start --localize-symbol=module_stop "$OUT/launcher_desc.o"
$CC -c "$R/ps4_tls_shim.c" -o "$OUT/ps4_tls_shim.o"
cd "$OUT"
ld.lld -m elf_x86_64 -shared -Bsymbolic --eh-frame-hdr --script="$R/link_ps4mod.x" "$COMPAT/build/crt/crtlib.o" -soname launcher.prx -o launcher.so pcps4_launcher.o launcher_desc.o ps4_tls_shim.o -L"$TC/lib" -L"$COMPAT/build" --start-group -lorbis-compat -lSceVideoOut -lScePad -lSceUserService -lc -lkernel -lc++ -lc++abi -lunwind --end-group --warn-unresolved-symbols
"$FSELF" -in=launcher.so -out=launcher.oelf --lib=launcher.prx --paid 0x3800000000000011
python3 "$R/patch_tls_dyn.py" launcher.prx
