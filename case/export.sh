#!/bin/sh
set -eu

cd "$(dirname "$0")"
out=${OUT:-out}
mkdir -p "$out"
scad=anduril-case.scad
osc() { openscad --backend=manifold "$@"; }

parts="body band bezel tray plunger mic_boot neck head head_door liner"
checks="bezel_board tray_board bezel_tray plungers_board plungers_bezel plungers_tray boots_board body_belly body_band band_belly body_neck neck_belly neck_head head_door head_liner head_belly head_body mic_paths cube_view"

bed_x=$(sed -n 's/^bed = \[\([0-9.]*\), *\([0-9.]*\), *\([0-9.]*\)\];/\1/p' params.scad)
bed_y=$(sed -n 's/^bed = \[\([0-9.]*\), *\([0-9.]*\), *\([0-9.]*\)\];/\2/p' params.scad)
bed_z=$(sed -n 's/^bed = \[\([0-9.]*\), *\([0-9.]*\), *\([0-9.]*\)\];/\3/p' params.scad)
margin=$(sed -n 's/^bed_margin = \([0-9.]*\);/\1/p' params.scad)

fail=0
for p in $parts; do
    osc -D "part=\"$p\"" -o "$out/$p.stl" --export-format asciistl "$scad" 2>"$out/$p.log" || { echo "FAIL $p: render error"; cat "$out/$p.log"; fail=1; continue; }
    osc -D "part=\"$p\"" -o "$out/$p.3mf" "$scad" 2>/dev/null || { echo "FAIL $p: 3mf export error"; fail=1; }
    awk -v p="$p" -v bx="$bed_x" -v by="$bed_y" -v bz="$bed_z" -v m="$margin" '
        $1 == "vertex" {
            if (n == 0) { x0 = x1 = $2; y0 = y1 = $3; z0 = z1 = $4 }
            if ($2 < x0) x0 = $2; if ($2 > x1) x1 = $2
            if ($3 < y0) y0 = $3; if ($3 > y1) y1 = $3
            if ($4 < z0) z0 = $4; if ($4 > z1) z1 = $4
            n++
        }
        END {
            sx = x1 - x0; sy = y1 - y0; sz = z1 - z0
            ok = (n > 0 && sx <= bx - 2 * m && sy <= by - 2 * m && sz <= bz && z0 > -0.01 && z0 < 0.01)
            printf "%s %s: %.1f x %.1f x %.1f mm, bottom z %.2f\n", ok ? "OK  " : "FAIL", p, sx, sy, sz, z0
            exit ok ? 0 : 1
        }' "$out/$p.stl" || fail=1
done

for c in $checks; do
    rc=0
    osc -D "check_pair=\"$c\"" -o "$out/check.stl" "$scad" >"$out/check.log" 2>&1 || rc=$?
    if grep -q "Current top level object is empty" "$out/check.log"; then
        echo "OK   no interference: $c"
    elif [ "$rc" = 0 ]; then
        echo "FAIL interference $c"
        fail=1
    else
        echo "FAIL $c: check render error"
        cat "$out/check.log"
        fail=1
    fi
done
rm -f "$out/check.stl" "$out/check.log"

if [ "${PREVIEWS:-1}" = 1 ]; then
    prev=${PREVIEWS_OUT:-previews}
    mkdir -p "$prev"
    view() { osc --render -o "$prev/$1.png" --imgsize=1200,1000 --colorscheme=Tomorrow --viewall --autocenter --camera="$2" -D "part=\"$3\"" "$scad" 2>/dev/null || { echo "FAIL preview $1"; fail=1; }; }
    view front-3q 0,0,0,62,0,330,600 assembly
    view front 0,0,0,72,0,0,600 assembly
    view above 0,0,0,38,0,330,600 assembly
    view side 0,0,0,82,0,270,600 assembly
    view back 0,0,0,62,0,150,600 assembly
    view belly 0,0,0,62,0,300,300 belly
    view head 0,0,0,70,0,335,300 head_all
fi

exit $fail
