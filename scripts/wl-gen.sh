#!/bin/sh
# wl-gen.sh SCANNER MODE INPUT OUTPUT — wayland-scanner wrapper.
# Generated protocol headers are legacy C code to Safe C; generated source is
# machine output as well, so it is emitted into a sibling .inc marked legacy
# and included by the .c file Meson compiles.
set -eu
scanner=$1 mode=$2 input=$3 output=$4
if [ "$mode" = client-header ] || [ "$mode" = server-header ]; then
    "$scanner" "$mode" "$input" "$output.tmp"
    {
        printf '#ifdef __SAFE_C__\n#pragma clang safe_c legacy\n#endif\n'
        cat "$output.tmp"
    } > "$output"
    rm -f "$output.tmp"
else
    base=$(basename "$output")
    "$scanner" "$mode" "$input" "$output.inc.tmp"
    {
        printf '#ifdef __SAFE_C__\n#pragma clang safe_c legacy\n#endif\n'
        cat "$output.inc.tmp"
    } > "$output.inc"
    rm -f "$output.inc.tmp"
    printf '#include "%s.inc"\n' "$base" > "$output"
fi
