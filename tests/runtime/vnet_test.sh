#!/bin/bash
# Builds and runs vnet_test.c (discovery, room separation, players meeting through a shared friend, hostile packets),
# net_services_test.c (the services the game talks to) ldn_test.c (local wireless between two
# players), player_test.c (the player's id and name) stringpool_test.c (the fix for the game's shared texts)
# gameheap_test.c (more room for models, noticing a game heap that runs out)
# texture_end_test.c (destroying textures, programs and memory pools without waiting for the render thread)
# and cancel_wait_test.c (which kernel waits a cancel ends).
# Usage: tests/runtime/vnet_test.sh   (from the repository, with MSYS2 on PATH: docs/COMPILAR-WINDOWS.md)
cd "$(dirname "$0")/../.." || exit 1
mkdir -p build
T=build/vnet_test.exe
case "$(uname -s)" in Linux) LIBS=-lpthread ;; *) LIBS="-lws2_32 -Wl,-Bstatic -lpthread -Wl,-Bdynamic" ;; esac
FLAGS="-g -O1 -Wall -Wno-unused-function -Iruntime -D_POSIX_THREAD_SAFE_FUNCTIONS -D_CRT_RAND_S -DWIN32_LEAN_AND_MEAN -DNOMINMAX"
clang $FLAGS $SANITIZE tests/runtime/vnet_test.c -o $T $LIBS || exit 1
S=build/net_services_test.exe
clang $FLAGS $SANITIZE tests/runtime/net_services_test.c runtime/vnet.c -o $S $LIBS || exit 1
W=build/ldn_test.exe
clang $FLAGS $SANITIZE tests/runtime/ldn_test.c runtime/vnet.c -o $W $LIBS || exit 1
P=build/player_test.exe
clang $FLAGS $SANITIZE tests/runtime/player_test.c -o $P $LIBS || exit 1
G=build/stringpool_test.exe
clang $FLAGS $SANITIZE tests/runtime/stringpool_test.c -o $G $LIBS || exit 1
H=build/gameheap_test.exe
clang $FLAGS $SANITIZE tests/runtime/gameheap_test.c -o $H $LIBS || exit 1
E=build/texture_end_test.exe
clang $FLAGS $SANITIZE tests/runtime/texture_end_test.c runtime/nvn/formats.c runtime/nvn/tegra.c -o $E $LIBS || exit 1
K=build/cancel_wait_test.exe
case "$(uname -s)" in
Linux) KERNEL_PLATFORM="runtime/platform/linux.c" KERNEL_LIBS= ;;
*) KERNEL_PLATFORM="runtime/platform/windows.c" KERNEL_LIBS="-lwinmm -ldbghelp" ;;
esac
clang $FLAGS $SANITIZE tests/runtime/cancel_wait_test.c $KERNEL_PLATFORM -o $K $KERNEL_LIBS $LIBS || exit 1
OUT=build/vnet_test_out
rm -rf $OUT && mkdir -p $OUT || exit 1
# scenario <name> <client command...> [-- <echo arguments> ...]: every scenario has ports of its own, so all run at once
scenario() {
    local name=$1 cmd=() echoes=()
    shift
    while [ $# -gt 0 ] && [ "$1" != -- ]; do cmd+=("$1"); shift; done
    while [ $# -gt 0 ]; do shift; $T echo $1 red "$2" $3 $4 > /dev/null & echoes+=($!); shift 4; done
    { echo "== $name"; "${cmd[@]}" && touch "$OUT/$name.passed" || echo "FAILED"; } > "$OUT/$name.txt" 2>&1
    wait "${echoes[@]}"
}
# B is the only address A and C know. Loopback addresses aren't passed on, so this uses the PC's own LAN address.
IP=${HOST_IP:-$(ipconfig 2>/dev/null | tr -d '\r' | sed -n 's/.*IPv4.*: \([0-9.]*\)$/\1/p' | head -1)}
[ -n "$IP" ] || IP=$(hostname -I | cut -d' ' -f1)
scenario "1 same PC, found by broadcast" $T client 28100 " Red " "" 1 1 -- 28100 "" 1 8 &
scenario "2 another room stays apart" $T alone 28200 blue "" 1 -- 28200 "" 1 6 &
scenario "3 two players meet through a shared friend" $T client 28340 red "$IP:28300" 0 2 \
    -- 28300 "" 0 12 -- 28320 "$IP:28300" 0 12 &
scenario "4 hostile packets" $T fuzz &
scenario "5 the game's services" $S &
scenario "6 local wireless, the host" $W host 28700 &
scenario "7 local wireless, the guest" $W guest 28700 &
scenario "8 local wireless with lost packets, the host" $W host 28720 lossy &
scenario "9 local wireless with lost packets, the guest" $W guest 28720 lossy &
scenario "10 local wireless, damaged messages" $W fuzz &
scenario "11 the player's id and name" $P &
scenario "12 typed addresses" $T addresses &
scenario "13 shared texts, the fix on" $G &
scenario "14 shared texts, the fix off" $G nofix &
scenario "15 game heaps, more room for models" $H &
scenario "16 game heaps, the fix off" $H nofix &
scenario "17 textures, programs and pools destroyed without waiting" $E &
scenario "18 kernel waits with a cancel pending" $K &
wait
cat "$OUT"/*.txt
# Counted, so that a scenario that never ran is a failure too
passed=$(ls "$OUT" | grep -c "\.passed$")
echo "$passed of 18 scenarios passed"
[ "$passed" = 18 ]
