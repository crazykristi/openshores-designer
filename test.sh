#!/usr/bin/env bash
#
# Runs the generator over a matrix of templates and hulls and validates every
# blueprint it produces with the engine's own report. Also starts the graphical
# tool once to make sure it comes up.
#
set -uo pipefail
# A quiet grep that reads all its input. With pipefail, 'cmd | grep -q' fails
# at random: grep -q stops at the first match, and cmd is killed (SIGPIPE)
# if it has more to write.
qgrep() { grep "$@" > /dev/null; }

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TC="${TOOLCHAIN:-$HOME/.local/hazeron-toolchain}"
export LD_LIBRARY_PATH="$TC/usr/lib64:${LD_LIBRARY_PATH:-}"
SHIPGEN="$HERE/build/bin/shipgen"
SHIPGEN_GUI="$HERE/build/bin/shipgen-gui"
SHIPGEN_MESH="$HERE/build/bin/shipgen-mesh"
# macOS has neither GNU timeout nor an X11 desktop. Use Cocoa for GUI tests.
ON_MAC=0
if [ "$(uname -s)" = Darwin ]; then
	ON_MAC=1
	timeout() {
		python3 - "$@" <<'PYTHON'
import os
import subprocess
import sys

env = os.environ.copy()
env.pop("QT_QPA_PLATFORM", None)
try:
    result = subprocess.run(sys.argv[2:], env=env, timeout=float(sys.argv[1]))
    sys.exit(result.returncode if result.returncode >= 0 else 128 - result.returncode)
except subprocess.TimeoutExpired:
    sys.exit(124)
PYTHON
	}
fi

WORK="$HERE/work/test"
DESIGNS="${DESIGNS:-$HOME/Documents/designs}"
EXAMPLE_BUILDINGS="${EXAMPLE_BUILDINGS:-$HOME/Documents/designs/examplebuildings}"

if [ ! -x "$SHIPGEN" ]; then
	echo "shipgen has not been built. Run ./build.sh first."
	exit 1
fi

rm -rf "$WORK"
mkdir -p "$WORK"

# The hulls to try.
HULLS=()
for f in "$HERE/testdata/testhull.stl" "$HERE/testdata/testhull.3ds"; do
	[ -e "$f" ] && HULLS+=("--model|$f")
done
for f in "$DESIGNS"/*.soh "$DESIGNS"/*.SoH; do
	[ -e "$f" ] && HULLS+=("--hull|$f")
done

TEMPLATES=(military_frigate cargo_hauler science_lab colony_transport patrol_cutter shuttle)
BUILDING_TEMPLATES=(office_block shop grocery cantina bank hotel residential barracks command_post weapons_base shield_base warehouse factory biodome power_plant farm park street_light sea_platform ground_platform aerial_platform)

pass=0
fail=0
validated=0

check() {
	local label="$1" design="$2"
	local errors
	errors="$("$SHIPGEN" validate "$design" 2>&1 | sed -n '/^Errors/,/^$/p' | grep -c "Error:")"
	if [ "$errors" = "0" ]; then
		pass=$((pass+1))
		validated=$((validated+1))
		printf "  ok    %s\n" "$label"
	else
		fail=$((fail+1))
		printf "  FAIL  %s\n" "$label"
		"$SHIPGEN" validate "$design" 2>&1 | sed -n '/^Errors/,/^$/p' | head -5
	fi
}

# The engine's report does not look at everything that matters for a ship the
# player can walk around in: a room may poke out of the hull, two rooms may
# share space, or a door may have no room behind it. The inspect command says
# all of that, so the test reads it.
check_interior() {
	local label="$1" design="$2"
	local report="$WORK/interior.txt"
	if ! "$SHIPGEN" inspect "$design" > "$report" 2>&1; then
		fail=$((fail+1))
		printf "  FAIL  %s (could not be inspected)\n" "$label"
		return
	fi

	local problems=""
	if grep -q 'OUTSIDE' "$report"; then
		problems="$problems; a room is outside the hull"
	fi
	if ! grep -q '(no room parts)' "$report"; then
		if ! grep -q '^Room overlaps: none$' "$report"; then
			problems="$problems; two rooms share space"
		fi
		if ! grep -q 'states: ' "$report"; then
			problems="$problems; there are rooms but no doors"
		fi
		if grep -q 'open state room voids: NONE' "$report"; then
			problems="$problems; a door has no room void"
		fi
		if grep -q 'open state hull voids: NONE' "$report"; then
			problems="$problems; a hull door has no hull void"
		fi
		if grep -q '^Rooms without a door: [1-9]' "$report"; then
			problems="$problems; a room has no door"
		fi
		if grep -q '^Rooms that are only there while a door is open' "$report"; then
			problems="$problems; a room's only void is tied to a door"
		fi
	fi

	if [ -z "$problems" ]; then
		pass=$((pass+1))
		printf "  ok    %s interior\n" "$label"
	else
		fail=$((fail+1))
		printf "  FAIL  %s interior%s\n" "$label" "$problems"
	fi
}

# The exact check. It builds a closed triangle mesh for every hull part and
# tests each room against the triangles, so it catches a room that is inside
# the silhouette projections but in the open air of a concavity. A hull part
# that is not closed cannot answer the question at all, so that fails too:
# a room there is not certified, it is merely unchecked.
check_audit() {
	local label="$1" design="$2"
	local report="$WORK/audit.txt"
	if "$SHIPGEN" audit "$design" > "$report" 2>&1; then
		pass=$((pass+1))
		printf "  ok    %s exact containment\n" "$label"
	else
		fail=$((fail+1))
		printf "  FAIL  %s exact containment\n" "$label"
		sed -n '/OUTSIDE/p;/CANNOT BE CHECKED/p;/NOT CLOSED/p;/^Note:/p' "$report" | head -5
	fi
}

echo "== Spacecraft =="
for t in "${TEMPLATES[@]}"; do
	"$SHIPGEN" brief "$t" "$WORK/$t.json" > /dev/null || exit 1
done

for entry in "${HULLS[@]}"; do
	kind="${entry%%|*}"
	file="${entry#*|}"
	name="$(basename "$file")"
	for t in "${TEMPLATES[@]}"; do
		out="$WORK/out/${t}_${name}"
		mkdir -p "$out"
		"$SHIPGEN" generate "$kind" "$file" --brief "$WORK/$t.json" --out "$out" > "$WORK/log.txt" 2>&1
		if [ $? -ne 0 ]; then
			if grep -q 'not a spacecraft design' "$WORK/log.txt"; then
				pass=$((pass+1))
				echo "  ok    $t / $name skipped: not a spacecraft design"
			elif grep -q 'the design has no hull part' "$WORK/log.txt"; then
				pass=$((pass+1))
				echo "  ok    $t / $name skipped: the source design has no hull"
			elif grep -q 'not a closed solid' "$WORK/log.txt"; then
				pass=$((pass+1))
				echo "  ok    $t / $name refused: the hull is not a closed solid"
			else
				fail=$((fail+1))
				echo "  FAIL  $t / $name could not be generated"
				head -3 "$WORK/log.txt"
			fi
			continue
		fi
		# The model must not have more faces than the game can carry.
		faces=$(grep -o "Faces: [0-9]*" "$WORK/log.txt" | head -1 | grep -o "[0-9]*")
		if [ -n "$faces" ] && [ "$faces" -gt 15000 ]; then
			fail=$((fail+1))
			echo "  FAIL  $t / $name has $faces faces, which is over the limit of 15000"
		fi
		for design in "$out"/*.SoH; do
			[ -e "$design" ] || continue
			check "$t / $name / $(basename "$design")" "$design"
			check_interior "$t / $name / $(basename "$design")" "$design"
			check_audit "$t / $name / $(basename "$design")" "$design"
		done
	done
done

# What the game wants, on a generated ship: hulls wound with a negative
# signed volume, rooms positive, and one engineer running the FTL drive.
frigate=$(ls "$WORK/out/military_frigate_testhull.stl"/*decks*.SoH 2>/dev/null | head -1)
if [ -n "$frigate" ]; then
	"$SHIPGEN" parts "$frigate" > "$WORK/frigate-parts.txt" 2>&1
	if grep -E '  Hull  .*signed volume -' "$WORK/frigate-parts.txt" > /dev/null &&
			! grep -E '  Room  .*signed volume -' "$WORK/frigate-parts.txt" > /dev/null &&
			[ "$(grep -c 'Engineer Console' "$WORK/frigate-parts.txt")" = "1" ]; then
		pass=$((pass+1))
		echo "  ok    the generated frigate is wound the way the game wants, with one engineer"
	else
		fail=$((fail+1))
		echo "  FAIL  the generated frigate is wound wrongly or has the wrong engineers"
		grep -E '  (Hull|Room)  |Engineer' "$WORK/frigate-parts.txt" | head -6
	fi
	# The bridge is at the bow (+Y, the fore half of the ship) and looks out
	# through windows cut in the hull.
	if awk '/  Room  \[Bridge\]/{ for(i=1;i<=NF;i++) if($i=="y"){ split($(i+1),b,"\\.\\."); if(b[1]+b[2] > 0) fore=1 } } END{ exit fore?0:1 }' "$WORK/frigate-parts.txt" &&
			grep -q '  Window  \[Bridge\]' "$WORK/frigate-parts.txt"; then
		pass=$((pass+1))
		echo "  ok    the generated frigate's bridge is at the bow, with windows"
	else
		fail=$((fail+1))
		echo "  FAIL  the generated frigate's bridge is not at the bow, or has no windows"
		grep -E '  Room  \[Bridge\]|Window' "$WORK/frigate-parts.txt" | head -4
	fi
fi

# The hull volume counted by rows of bits (0.4.1) gives the very cubes the
# old point test for every cube gave, on random hulls and the frigate, and
# with pixels taken as unsure, where the rows fall back on the point test.
if [ -n "$frigate" ]; then
	if "$SHIPGEN" hull-volume-check --shapes 150 --seed 3 "$frigate" > "$WORK/hull-volume-check.txt" 2>&1 &&
			grep -q '^150 of 150 random hulls counted the same both ways' "$WORK/hull-volume-check.txt" &&
			grep -q '^same ' "$WORK/hull-volume-check.txt"; then
		pass=$((pass+1))
		echo "  ok    the hull volume counted by rows is the old count, cube for cube"
	else
		fail=$((fail+1))
		echo "  FAIL  the hull volume counted by rows differs from the old count"
		grep -v '^same ' "$WORK/hull-volume-check.txt" | head -4
	fi
fi

# A blueprint back into a plan: its hull, rooms and doors; the plan builds
# into a blueprint the engine accepts.
if [ -n "$frigate" ]; then
	"$SHIPGEN" plan-from-blueprint "$frigate" "$WORK/frigate-plan.json" > "$WORK/frigate-import.txt" 2>&1
	rooms=$(grep -o "From the blueprint: [0-9]* rooms" "$WORK/frigate-import.txt" | grep -o "[0-9]*")
	"$SHIPGEN" build-plan "$WORK/frigate-plan.json" --out "$WORK/frigate-again.SoH" > "$WORK/frigate-again.txt" 2>&1
	doors=$(grep -o "triangles, [0-9]* doors" "$WORK/frigate-import.txt" | grep -o "[0-9]*")
	if [ -n "$rooms" ] && [ "$rooms" -ge 4 ] && [ "${doors:-0}" -ge 4 ] && grep -q "Errors (0)" "$WORK/frigate-again.txt"; then
		pass=$((pass+1))
		echo "  ok    a blueprint becomes a plan with its rooms ($rooms) and doors ($doors), and builds again without errors"
	else
		fail=$((fail+1))
		echo "  FAIL  a blueprint did not become a plan that builds"
		grep -E "From the blueprint|Error" "$WORK/frigate-import.txt" "$WORK/frigate-again.txt" | head -4
	fi
fi

echo
echo "== Buildings =="
for t in "${BUILDING_TEMPLATES[@]}"; do
	"$SHIPGEN" building-brief "$t" "$WORK/$t.json" > /dev/null || exit 1
	out="$WORK/bout/$t"
	mkdir -p "$out"
	"$SHIPGEN" generate-building --brief "$WORK/$t.json" --out "$out" > "$WORK/log.txt" 2>&1
	faces=$(grep -o "faces           : [0-9]*" "$WORK/log.txt" | head -1 | grep -o "[0-9]*$")
	if [ -n "$faces" ] && [ "$faces" -gt 15000 ]; then
		fail=$((fail+1))
		echo "  FAIL  $t has $faces faces, which is over the limit of 15000"
	fi
	for design in "$out"/*.SoH; do
		[ -e "$design" ] || continue
		check "$t / $(basename "$design")" "$design"
		check_interior "$t / $(basename "$design")" "$design"
		check_audit "$t / $(basename "$design")" "$design"
	done
done
# Lots of generated parking: no spot overlaps another, a berth or the
# hull, and the site covers them all.
"$SHIPGEN" building-brief office_block "$WORK/parking.json" > /dev/null
python3 - "$WORK/parking.json" <<'PY'
import json, sys
b = json.load(open(sys.argv[1]))
b.update(groundParking=14, spaceParking=6, rocketParking=3, spacecraftParking=1)
json.dump(b, open(sys.argv[1], 'w'))
PY
rm -rf "$WORK/bout/parking"
"$SHIPGEN" generate-building --brief "$WORK/parking.json" --out "$WORK/bout/parking" > /dev/null 2>&1
pdesign=$(ls "$WORK"/bout/parking/*.SoH 2>/dev/null | head -1)
if [ -n "$pdesign" ] && "$SHIPGEN" parts "$pdesign" | python3 -c '
import re, sys
R = []; site = None
for l in sys.stdin:
    m = re.search(r"\d+  (.*?)  \d+ tris.*x (\S+)\.\.(\S+)  y (\S+)\.\.(\S+)", l)
    if not m: continue
    n = m.group(1); r = tuple(map(float, m.group(2, 3, 4, 5)))
    if "Parking" in n or n == "Hull": R.append(r)
    if n == "Site": site = r
if len(R) != 25 or not site: sys.exit(1)
for i in range(len(R)):
    for j in range(i + 1, len(R)):
        a, b = R[i], R[j]
        if a[0] < b[1] - .01 and b[0] < a[1] - .01 and a[2] < b[3] - .01 and b[2] < a[3] - .01: sys.exit(1)
for r in R:
    if r[0] < site[0] - .1 or r[1] > site[1] + .1 or r[2] < site[2] - .1 or r[3] > site[3] + .1: sys.exit(1)
'; then
	pass=$((pass+1))
	echo "  ok    generated parking spots never overlap and lie on the site"
else
	fail=$((fail+1))
	echo "  FAIL  generated parking spots overlap, or stick out of the site"
fi
# A building with a teleporter room: its transporter stands in that room
# and has pads on the floor there, clear of it and of each other.
"$SHIPGEN" building-brief office_block "$WORK/teleporter.json" > /dev/null
python3 - "$WORK/teleporter.json" <<'PY'
import json, sys
b = json.load(open(sys.argv[1]))
b['volumes']['transporters'] = 1
b['rooms'] = [{"type": "Office", "size": [20, 16, 12]}, {"type": "Teleporter Room", "size": [24, 20, 12]}]
json.dump(b, open(sys.argv[1], 'w'))
PY
rm -rf "$WORK/bout/teleporter"
mkdir -p "$WORK/bout/teleporter"
"$SHIPGEN" generate-building --brief "$WORK/teleporter.json" --out "$WORK/bout/teleporter" --layout grid > /dev/null 2>&1
telParts="$("$SHIPGEN" parts "$WORK/bout/teleporter/"*.SoH 2>&1)"
if grep -q 'Transporter Console .*pad effect 1, pads ([^)]*) ([^)]*)' <<< "$telParts" &&
		[ "$(grep -c '  Mesh  \[Teleporter Room\]' <<< "$telParts")" -ge 2 ]; then
	pass=$((pass+1))
	echo "  ok    a building's transporter gets pads in its teleporter room"
else
	fail=$((fail+1))
	echo "  FAIL  pads for a building's transporter"
	grep -E 'Transporter|Teleporter' <<< "$telParts" | head
fi

# A primitive base is a closed solid on its own, so it has to make a valid
# blueprint without any model at all.
# Textures have to reach the faces, not just the palette. A palette entry on
# its own shows nothing in the game, so the test checks that every hull vertex
# has texture coordinates as well.
echo
echo "== Painting =="
out="$WORK/paint"
mkdir -p "$out"
"$SHIPGEN" generate --model "$HERE/testdata/testhull.stl" --brief "$WORK/shuttle.json" \
	--out "$out" --texture '#3a6ea5' --texture '#b5651d' --paint by-face --paint-scale 6 \
	> "$WORK/log.txt" 2>&1
paint_design=$(ls "$out"/*.SoH 2>/dev/null | head -1)
if [ -z "$paint_design" ]; then
	fail=$((fail+1))
	echo "  FAIL  painting made no blueprint"
	head -5 "$WORK/log.txt"
else
	if grep -q 'painted 1 hull part' "$WORK/log.txt"; then
		pass=$((pass+1))
		echo "  ok    the hull was painted"
	else
		fail=$((fail+1))
		echo "  FAIL  the hull was not painted"
		grep -i 'paint' "$WORK/log.txt" | head -3
	fi
	# One hull part cannot use two textures. The tool has to say so rather
	# than silently dropping one.
	if grep -q 'Each hull part takes one texture' "$WORK/log.txt"; then
		pass=$((pass+1))
		echo "  ok    the unused texture was reported"
	else
		fail=$((fail+1))
		echo "  FAIL  the unused texture was not reported"
	fi
	"$SHIPGEN" inspect "$paint_design" > "$WORK/paint.txt" 2>&1
	slots=$(grep -c '^  slot ' "$WORK/paint.txt")
	if [ "$slots" -ge 2 ]; then
		pass=$((pass+1))
		echo "  ok    the palette holds $slots textures"
	else
		fail=$((fail+1))
		echo "  FAIL  the palette holds $slots textures, not 2"
	fi
	if grep -Eq 'UVs on [1-9][0-9]* of' "$WORK/paint.txt"; then
		pass=$((pass+1))
		echo "  ok    the hull faces have texture coordinates"
	else
		fail=$((fail+1))
		echo "  FAIL  the hull faces have no texture coordinates"
	fi
	check "painted ship / $(basename "$paint_design")" "$paint_design"

	# Decals: an image laid over the hull as the game's Decal part, trimmed to
	# the image and lifted off the hull. A soft-edged image (half-transparent
	# pixels) has to be blended, which only faces below full opacity are.
	printf '%s' 'iVBORw0KGgoAAAANSUhEUgAAACAAAAAQCAYAAAB3AH1ZAAAAZ0lEQVR42mNgGGDAiEvihJzcf3Qxi0ePGGnuAGwW09IhTKRaToo6kkKAHEORQ0Iu6k4DqfofLVNpYBroRMhESZBSIyoGRwiMOmDAHUBuwUKNAolpUNUFpGQrahXHTOQYSs26YMBrQwBlriga0aBd1AAAAABJRU5ErkJggg==' | base64 -d > "$WORK/decal.png"
	decal_out="$out/decal.SoH"
	if "$SHIPGEN" decal "$paint_design" "$decal_out" "$WORK/decal.png" --from starboard --width 12 --sides both \
			> "$WORK/decal.txt" 2>&1 && grep -q 'in 2 part(s)' "$WORK/decal.txt" && grep -q 'soft edges' "$WORK/decal.txt" \
			&& [ "$("$SHIPGEN" parts "$decal_out" 2>/dev/null | grep -c ' Decal ')" -eq 2 ]; then
		pass=$((pass+1))
		echo "  ok    a decal goes on both sides of the hull as two Decal parts"
		check "decal on the painted ship" "$decal_out"
	else
		fail=$((fail+1))
		echo "  FAIL  the decal did not go on both sides"
		head -3 "$WORK/decal.txt"
	fi
	if "$SHIPGEN" decal "$paint_design" "$out/decal-wrap.SoH" "$WORK/decal.png" --from top --width 10 --wrap \
			> "$WORK/decal.txt" 2>&1 && grep -q 'in 1 part(s), wrap' "$WORK/decal.txt"; then
		pass=$((pass+1))
		echo "  ok    a decal wraps round the hull from the top"
	else
		fail=$((fail+1))
		echo "  FAIL  the wrapped decal failed"
		head -3 "$WORK/decal.txt"
	fi
	# Over the face budget: nothing is written unless forced.
	rm -f "$out/over.SoH"
	"$SHIPGEN" decal "$paint_design" "$out/over.SoH" "$WORK/decal.png" --max-faces 10 > /dev/null 2>&1
	code=$?
	if [ "$code" -eq 3 ] && [ ! -e "$out/over.SoH" ]; then
		pass=$((pass+1))
		echo "  ok    a decal over the face budget is refused"
	else
		fail=$((fail+1))
		echo "  FAIL  a decal over the face budget was not refused (exit $code)"
	fi
fi

echo
echo "== Primitive base shapes =="
for shape in rectangle circle hexagon; do
	out="$WORK/base/$shape"
	mkdir -p "$out"
	"$SHIPGEN" generate-building \
		--base "$shape" --base-size 160x120 --base-height 24 \
		--brief "$WORK/office_block.json" --out "$out" --layout grid > "$WORK/log.txt" 2>&1
	faces=$(grep -o "faces           : [0-9]*" "$WORK/log.txt" | head -1 | grep -o "[0-9]*$")
	if [ -z "$faces" ] || [ "$faces" -gt 15000 ]; then
		fail=$((fail+1))
		echo "  FAIL  the $shape base has '$faces' faces"
	else
		pass=$((pass+1))
		echo "  ok    the $shape base has $faces faces"
	fi
	for design in "$out"/*.SoH; do
		[ -e "$design" ] || continue
		check "$shape base / $(basename "$design")" "$design"
	done
done

echo
echo "== Example building blueprints =="
if [ -d "$EXAMPLE_BUILDINGS" ]; then
	for design in "$EXAMPLE_BUILDINGS"/*.SoH; do
		[ -e "$design" ] || continue
		if "$SHIPGEN" inspect "$design" > "$WORK/log.txt" 2>&1; then
			pass=$((pass+1))
			echo "  ok    read $(basename "$design")"
		else
			fail=$((fail+1))
			echo "  FAIL  could not read $(basename "$design")"
			head -3 "$WORK/log.txt"
		fi
	done
else
	echo "  (no building examples at $EXAMPLE_BUILDINGS)"
fi

echo
echo "== The real models =="
MODELS="$HERE/testdata/models"
if [ -d "$MODELS" ] && [ -e "$MODELS/aetherite_top.stl" ]; then
	# The Aetherite is a Capitol. It is in three parts, so it needs three
	# model arguments.
	"$SHIPGEN" building-brief capitol "$WORK/capitol.json" > /dev/null
	out="$WORK/models/capitol"
	mkdir -p "$out"
	"$SHIPGEN" generate-building \
		--model "$MODELS/aetherite_bottom.stl" \
		--model "$MODELS/aetherite_ring.stl" \
		--model "$MODELS/aetherite_top.stl" \
		--fit 120 --brief "$WORK/capitol.json" --out "$out" > "$WORK/log.txt" 2>&1
	faces=$(grep -o "faces           : [0-9]*" "$WORK/log.txt" | head -1 | grep -o "[0-9]*$")
	if [ -n "$faces" ] && [ "$faces" -gt 15000 ]; then
		fail=$((fail+1))
		echo "  FAIL  the Capitol has $faces faces, which is over the limit of 15000"
	else
		pass=$((pass+1))
		echo "  ok    the Capitol has $faces faces"
	fi
	for design in "$out"/*.SoH; do
		[ -e "$design" ] || continue
		check "capitol from the Aetherite / $(basename "$design")" "$design"
	done

	# The Capitol has to come out like the reference blueprint.
	if [ -e "$HERE/testdata/aetherite_capitol_reference.SoH" ]; then
		ref="$HERE/testdata/aetherite_capitol_reference.SoH"
		mine="$WORK/models/capitol/Capitol_grid.SoH"
		if [ -e "$mine" ]; then
			"$SHIPGEN" inspect "$ref" > "$WORK/ref.txt" 2>&1
			"$SHIPGEN" inspect "$mine" > "$WORK/mine.txt" 2>&1
			same=1
			for what in "Industry" "Hull:" "Ground Vehicle Parking Spot" "Space Vehicle Parking Spot" "Site"; do
				r=$(grep -c "$what" "$WORK/ref.txt")
				m=$(grep -c "$what" "$WORK/mine.txt")
				if [ "$r" != "$m" ]; then
					same=0
					echo "    the '$what' count differs: reference $r, ours $m"
				fi
			done
			if [ "$same" = "1" ]; then
				pass=$((pass+1))
				echo "  ok    the Capitol matches the reference blueprint"
			else
				fail=$((fail+1))
				echo "  FAIL  the Capitol does not match the reference blueprint"
			fi
		fi
	fi

	# A model in three parts gets three textures, one per hull part.
	out="$WORK/models/paint-parts"
	mkdir -p "$out"
	"$SHIPGEN" generate-building \
		--model "$MODELS/aetherite_bottom.stl" \
		--model "$MODELS/aetherite_ring.stl" \
		--model "$MODELS/aetherite_top.stl" \
		--fit 120 --brief "$WORK/capitol.json" --out "$out" \
		--texture '#a33' --texture '#3a3' --texture '#33a' > "$WORK/log.txt" 2>&1
	paint_design=$(ls "$out"/*.SoH 2>/dev/null | head -1)
	if [ -z "$paint_design" ]; then
		fail=$((fail+1))
		echo "  FAIL  painting a model in parts made no blueprint"
	else
		"$SHIPGEN" inspect "$paint_design" > "$WORK/paint-parts.txt" 2>&1
		painted=$(grep -c 'UVs on [1-9][0-9]* of' "$WORK/paint-parts.txt")
		if [ "$painted" -ge 3 ]; then
			pass=$((pass+1))
			echo "  ok    $painted model parts were painted separately"
		else
			fail=$((fail+1))
			echo "  FAIL  only $painted model parts were painted, not 3"
		fi
		check "painted model in parts / $(basename "$paint_design")" "$paint_design"
	fi

	# Every shape on offer has to give a blueprint that the game accepts.
	for preset in as-is spire obelisk column flared spiral spiral-cluster cathedral ring tower rough wide; do
		out="$WORK/models/preset-$preset"
		mkdir -p "$out"
		"$SHIPGEN" generate-building \
			--model "$MODELS/aetherite_bottom.stl" \
			--model "$MODELS/aetherite_ring.stl" \
			--model "$MODELS/aetherite_top.stl" \
			--fit 397 --preset "$preset" --brief "$WORK/capitol.json" --out "$out" > "$WORK/log.txt" 2>&1
		if ! grep -q "saved as" "$WORK/log.txt"; then
			fail=$((fail+1))
			echo "  FAIL  the shape '$preset' did not make a blueprint"
			continue
		fi
		faces=$(grep -o "faces           : [0-9]*" "$WORK/log.txt" | head -1 | grep -o "[0-9]*$")
		if [ -n "$faces" ] && [ "$faces" -gt 15000 ]; then
			fail=$((fail+1))
			echo "  FAIL  the shape '$preset' has $faces faces, which is over the limit of 15000"
			continue
		fi
		for design in "$out"/*.SoH; do
			[ -e "$design" ] || continue
			check "the shape $preset / $(basename "$design")" "$design"
		done
	done

	# A set of buildings from the same model.
	cat > "$WORK/set.json" << SETJSON
{
    "name": "Aetherite Buildings",
    "fit": 397,
    "faces": 5000,
    "model": [
        "$MODELS/aetherite_bottom.stl",
        "$MODELS/aetherite_ring.stl",
        "$MODELS/aetherite_top.stl"
    ],
    "buildings": [
        { "template": "capitol", "shape": "cathedral", "name": "Crystal Capitol" },
        { "template": "arena", "shape": "spiral", "name": "Spiral Arena" },
        { "template": "office_block", "shape": "tower", "name": "Crystal Tower", "variations": 2 }
    ]
}
SETJSON
	out="$WORK/models/set"
	mkdir -p "$out"
	"$SHIPGEN" generate-set --set "$WORK/set.json" --out "$out" > "$WORK/log.txt" 2>&1
	count=$(ls "$out"/*.SoH 2>/dev/null | wc -l)
	if [ "$count" != "4" ]; then
		fail=$((fail+1))
		echo "  FAIL  the set gave $count blueprints, not 4"
	else
		pass=$((pass+1))
		echo "  ok    the set gave 4 blueprints"
	fi
	for design in "$out"/*.SoH; do
		[ -e "$design" ] || continue
		check "a building from the set / $(basename "$design")" "$design"
	done

	# A set of variations of the same look.
	out="$WORK/models/variations"
	mkdir -p "$out"
	"$SHIPGEN" generate-building \
		--model "$MODELS/aetherite_bottom.stl" \
		--model "$MODELS/aetherite_ring.stl" \
		--model "$MODELS/aetherite_top.stl" \
		--fit 397 --preset cathedral --vary 3 --brief "$WORK/capitol.json" --out "$out" > "$WORK/log.txt" 2>&1
	count=$(ls "$out"/*.SoH 2>/dev/null | wc -l)
	if [ "$count" != "6" ]; then
		fail=$((fail+1))
		echo "  FAIL  three variations of two layouts gave $count blueprints, not 6"
	else
		pass=$((pass+1))
		echo "  ok    three variations of two layouts gave 6 blueprints"
	fi
	for design in "$out"/*.SoH; do
		[ -e "$design" ] || continue
		check "a variation / $(basename "$design")" "$design"
	done

	# The Moogle Warrior is an arena.
	"$SHIPGEN" building-brief arena "$WORK/arena.json" > /dev/null
	out="$WORK/models/arena"
	mkdir -p "$out"
	"$SHIPGEN" generate-building \
		--model "$MODELS/moogle_warrior.stl" \
		--fit 200 --brief "$WORK/arena.json" --out "$out" > "$WORK/log.txt" 2>&1
	for design in "$out"/*.SoH; do
		[ -e "$design" ] || continue
		check "arena from the Moogle Warrior / $(basename "$design")" "$design"
	done

	# Two models on a primitive base: each file is its own object, put in a
	# grid that follows the base.
	out="$WORK/models/base_grid"
	mkdir -p "$out"
	"$SHIPGEN" generate-building \
		--base rectangle --base-size 260x180 --base-height 6 \
		--model "$MODELS/graha.stl" --model "$MODELS/mithra.stl" \
		--fit 90 --faces 4000 \
		--brief "$WORK/office_block.json" --out "$out" --layout grid > "$WORK/log.txt" 2>&1
	if [ -e "$out"/*.SoH ]; then
		for design in "$out"/*.SoH; do
			[ -e "$design" ] || continue
			check "two models on a base / $(basename "$design")" "$design"
		done
	else
		fail=$((fail+1))
		echo "  FAIL  two models on a base made no blueprint"
	fi

	# A miniature used as a ship. At 80 feet the hull is only 13 feet wide
	# inside, which is too small for a room and a door, so the miniature is
	# scaled to 160 feet. That still exercises the same path.
	"$SHIPGEN" brief shuttle "$WORK/shuttle.json" > /dev/null
	out="$WORK/models/ship"
	mkdir -p "$out"
	"$SHIPGEN" generate \
		--model "$MODELS/mithra.stl" --fit 160 \
		--brief "$WORK/shuttle.json" --out "$out" > "$WORK/log.txt" 2>&1
	for design in "$out"/*.SoH; do
		[ -e "$design" ] || continue
		check "ship from the Mithra / $(basename "$design")" "$design"
	done
else
	echo "  (the models have not been taken out of the zip files."
	echo "   Run testdata/extract_models.sh to get them.)"
fi

echo
echo "== The mesh tool =="
if [ -x "$SHIPGEN_MESH" ]; then
	# The tool takes a model down to a number of faces and keeps the shape.
	if [ -e "$MODELS/aetherite_top.stl" ]; then
		out="$WORK/mesh"
		mkdir -p "$out"
		"$SHIPGEN" reduce --model "$MODELS/aetherite_top.stl" --faces 2000 \
			--out "$out/reduced.stl" > "$WORK/log.txt" 2>&1
		if [ -e "$out/reduced.stl" ]; then
			pass=$((pass+1))
			echo "  ok    the model was reduced to 2000 faces"
			# The reduced model has to be readable again.
			faces=$("$SHIPGEN" reduce --model "$out/reduced.stl" --faces 100000 \
				--out "$out/again.stl" 2>&1 | grep -o "kept [0-9]*" | grep -o "[0-9]*")
			if [ -n "$faces" ] && [ "$faces" -ge 1900 ] && [ "$faces" -le 2100 ]; then
				pass=$((pass+1))
				echo "  ok    the reduced model reads back with $faces faces"
			else
				fail=$((fail+1))
				echo "  FAIL  the reduced model reads back with $faces faces, not about 2000"
			fi
		else
			fail=$((fail+1))
			echo "  FAIL  the model was not reduced"
			head -5 "$WORK/log.txt"
		fi
	fi
	# The tool has to be able to say what is wrong with a model.
	if [ -e "$MODELS/aetherite_top.stl" ]; then
		if "$SHIPGEN" mesh-info --model "$MODELS/aetherite_top.stl" > "$WORK/info.txt" 2>&1; then
			if grep -q "triangles" "$WORK/info.txt" && grep -q "windings" "$WORK/info.txt"; then
				pass=$((pass+1))
				echo "  ok    the model report works"
			else
				fail=$((fail+1))
				echo "  FAIL  the model report did not say much"
				head -5 "$WORK/info.txt"
			fi
		else
			fail=$((fail+1))
			echo "  FAIL  the model report did not run"
			head -5 "$WORK/info.txt"
		fi
	fi
	# A small window has to work, which means the panel has to scroll.
	if QT_QPA_PLATFORM=offscreen timeout 30 "$SHIPGEN_MESH" --size 760x480 \
			--screenshot "$WORK/mesh.png" > "$WORK/mesh.log" 2>&1; then
		pass=$((pass+1))
		echo "  ok    the mesh tool starts"
	else
		fail=$((fail+1))
		echo "  FAIL  the mesh tool did not start"
		head -5 "$WORK/mesh.log"
	fi
else
	echo "  (the mesh tool was not built)"
fi

# A binary STL that keeps a colour in each triangle's attribute bytes (as
# Materialise and VisCAM write them, "COLOR=" in the header): the engine's
# reader skipped that many bytes and lost its place, 151 triangles from 158,300.
python3 - "$WORK/colour.stl" <<'PY'
import struct, sys
tris = []
pts = [(0,0,0),(10,0,0),(0,10,0),(0,0,10)]
for a, b, c in [(0,2,1),(0,1,3),(0,3,2),(1,2,3)]:
    tris.append((pts[a], pts[b], pts[c]))
with open(sys.argv[1], 'wb') as f:
    f.write(b'STLB ATF 15.15.0.0 COLOR=' + b'\x80\x80\x80\xff' + b' ' * (80 - 29))
    f.write(struct.pack('<I', len(tris)))
    for t in tris:
        f.write(struct.pack('<3f', 0, 0, 0))
        for p in t:
            f.write(struct.pack('<3f', *p))
        f.write(struct.pack('<H', 0x7c1f))
PY
if "$SHIPGEN" mesh-info --model "$WORK/colour.stl" 2>&1 | qgrep 'triangles      : 4$' &&
		"$SHIPGEN" mesh-info --model "$WORK/colour.stl" 2>&1 | qgrep 'the model is closed'; then
	pass=$((pass+1))
	echo "  ok    a binary STL with colours in its attribute bytes reads whole"
else
	fail=$((fail+1))
	echo "  FAIL  a binary STL with colours in its attribute bytes"
	"$SHIPGEN" mesh-info --model "$WORK/colour.stl" 2>&1 | head -4
fi

# FBX, glTF and the other formats come through the Assimp library, when the
# build found it (build.sh says so). A 10 ft cube as glTF.
if "$SHIPGEN" mesh-info --model "$HERE/testdata/cube.gltf" 2>&1 | qgrep 'unsupported model format'; then
	echo "  (built without Assimp: glTF and FBX are not read)"
elif "$SHIPGEN" mesh-info --model "$HERE/testdata/cube.gltf" 2>&1 | qgrep 'triangles      : 12$' &&
		"$SHIPGEN" mesh-info --model "$HERE/testdata/cube.gltf" 2>&1 | qgrep 'the model is closed' &&
		"$SHIPGEN" plan-from-model "$HERE/testdata/cube.gltf" "$WORK/cube-plan.json" --length 50 > "$WORK/cube-plan.log" 2>&1 &&
		grep -q '"width": 1[0-2],' "$WORK/cube-plan.json"; then
	pass=$((pass+1))
	echo "  ok    a glTF model (through Assimp) reads closed and becomes a plan"
else
	fail=$((fail+1))
	echo "  FAIL  a glTF model through Assimp"
	"$SHIPGEN" mesh-info --model "$HERE/testdata/cube.gltf" 2>&1 | head -4
	tail -3 "$WORK/cube-plan.log"
fi

# A very long ship (the user, 2026-12-14): a model made 3000 ft long does not
# fit 400 cells of 5 ft, so the cells grow (and the ends are not cut off); one
# that fits keeps its 5 ft cells.
if "$SHIPGEN" plan-from-model "$HERE/testdata/testhull.stl" "$WORK/long-plan.json" --length 3000 > "$WORK/long-plan.log" 2>&1 &&
		"$SHIPGEN" plan-from-model "$HERE/testdata/testhull.stl" "$WORK/short-plan.json" --length 150 > "$WORK/short-plan.log" 2>&1 &&
		grep -q 'A very long ship' "$WORK/long-plan.log" && ! grep -q 'Too big for the grid' "$WORK/long-plan.log" &&
		! grep -q 'A very long ship' "$WORK/short-plan.log" &&
		grep -Eq '"cellFeet": (7\.5|10|12\.5|15)' "$WORK/long-plan.json" && grep -q '"cellFeet": 5' "$WORK/short-plan.json" &&
		! grep -Eq '"(width|depth)": 400,' "$WORK/long-plan.json"; then
	pass=$((pass+1))
	echo "  ok    a ship too long for the grid gets bigger cells; one that fits keeps its 5 ft cells"
else
	fail=$((fail+1))
	echo "  FAIL  bigger cells for a very long ship"
	tail -4 "$WORK/long-plan.log"
fi

# The game's limit on a ship's hull (255 x 255 x 1600 = 104,040,000 m3): the
# import tells the model's own hull volume against it, and the build says so
# before the engine's "Hull too big".
if "$SHIPGEN" plan-from-model "$HERE/testdata/testhull.stl" "$WORK/vol-fine.json" --length 3000 > "$WORK/vol-fine.log" 2>&1 &&
		"$SHIPGEN" plan-from-model "$HERE/testdata/testhull.stl" "$WORK/vol-close.json" --length 3550 > "$WORK/vol-close.log" 2>&1 &&
		"$SHIPGEN" plan-from-model "$HERE/testdata/testhull.stl" "$WORK/vol-over.json" --length 4000 > "$WORK/vol-over.log" 2>&1 &&
		{ "$SHIPGEN" build-plan "$WORK/vol-over.json" --out "$WORK/vol-over.SoH" > "$WORK/vol-over-build.log" 2>&1 || true; } &&
		grep -q "^Hull volume about 57,[0-9,]* m.* 55% of the game's limit of 104,040,000" "$WORK/vol-fine.log" &&
		! grep -Eq "close to the game|over the game" "$WORK/vol-fine.log" &&
		grep -q "That is close to the game's limit. The longest that fits is about 36" "$WORK/vol-close.log" &&
		grep -q "130% of the game's limit of 104,040,000 m.. That is probably over the game's limit: the game will refuse it" "$WORK/vol-over.log" &&
		grep -q "The longest that fits is about 36" "$WORK/vol-over.log" &&
		grep -q "^Warning: Hull volume 135,260,240 .*probably over the game's limit" "$WORK/vol-over-build.log" &&
		grep -q "Hull too big" "$WORK/vol-over-build.log" &&
		grep -q "^The game's Preview can freeze on a ship this big" "$WORK/vol-fine.log" &&
		grep -q "^Warning: The game's Preview can freeze on a ship this big" "$WORK/vol-over-build.log" &&
		! grep -q "game's Preview" "$WORK/short-plan.log"; then
	pass=$((pass+1))
	echo "  ok    the import and the build tell a hull volume against the game's limit (plain, close, over), and when Preview can freeze"
else
	fail=$((fail+1))
	echo "  FAIL  hull volume against the game's limit"
	tail -n 3 "$WORK/vol-fine.log" "$WORK/vol-close.log" "$WORK/vol-over.log"; grep -i "volume" "$WORK/vol-over-build.log" | head -3
fi

echo "== Files from a newer game build =="
# The White Star was saved by a game build that writes a part type (90) the
# engine source does not know. The tolerant loader (src/sohfile.h) must read
# every other part and write the unknown one back unchanged.
WHITESTAR="$DESIGNS/whitestar-notele.SoH"
if [ -e "$WHITESTAR" ]; then
	"$SHIPGEN" inspect "$WHITESTAR" > "$WORK/whitestar.txt" 2>&1
	if grep -q '^Parts        : 88$' "$WORK/whitestar.txt" && grep -q 'type 90' "$WORK/whitestar.txt"; then
		pass=$((pass+1))
		echo "  ok    the White Star reads in full (88 parts, one of a newer type kept unread)"
	else
		fail=$((fail+1))
		echo "  FAIL  the White Star did not read in full"
		head -8 "$WORK/whitestar.txt"
	fi
	if "$SHIPGEN" resave "$WHITESTAR" "$WORK/whitestar-resaved.SoH" > /dev/null 2>&1 &&
			"$SHIPGEN" inspect "$WORK/whitestar-resaved.SoH" 2>&1 | qgrep '^Parts        : 88$'; then
		pass=$((pass+1))
		echo "  ok    the White Star survives being saved again"
	else
		fail=$((fail+1))
		echo "  FAIL  the White Star lost parts when it was saved again"
	fi
else
	echo "  (no $WHITESTAR)"
fi

echo
echo "== The triangle designer =="
# A plan drawn with triangles (src/triplan.h) becomes a blueprint
# (src/planbuild.h). The example has a hull over two decks, four rooms,
# interior doors, a hull door, a ladder and paint.
mkdir -p "$WORK/plan"
if "$SHIPGEN" plan-example "$WORK/plan/example.json" > /dev/null 2>&1 &&
		"$SHIPGEN" build-plan "$WORK/plan/example.json" --out "$WORK/plan/example.SoH" > "$WORK/plan/build.txt" 2>&1; then
	pass=$((pass+1))
	echo "  ok    the example plan builds"
	check "the example plan" "$WORK/plan/example.SoH"
	check_interior "the example plan" "$WORK/plan/example.SoH"
	check_audit "the example plan" "$WORK/plan/example.SoH"
	# A saved plan holds every setting, also those at their usual value (a
	# later version with other defaults builds it the same), and saving it
	# again changes nothing.
	cp "$WORK/plan/example.json" "$WORK/plan/saved1.json"
	"$SHIPGEN" plan-tool "$WORK/plan/saved1.json" set_settings '{"name":"Example"}' > /dev/null 2>&1
	cp "$WORK/plan/saved1.json" "$WORK/plan/saved2.json"
	"$SHIPGEN" plan-tool "$WORK/plan/saved2.json" set_settings '{"name":"Example"}' > /dev/null 2>&1
	missing=$(python3 -c '
import json, sys
d = json.load(open(sys.argv[1]))
keys = ("maneuverDrive station streamline fireControlModule maxFaces windowSill windowTop joinWindows wallTexture floorTexture "
        "ceilingTexture doorTexture flatWindows windowStyle hullWindowGlass windowLining roofsWalkable bridgeStyle "
        "deskStanding consoleHolo statusDisplays directionSigns deckPlans holoDisplays holoMap holoNavPlace holoSensorPlace volumeGrid panelLines "
        "ceilingLights lightColour lightStrength lightRoomsDim interiorStyle interiorShapes textureCompression textureMaxSide "
        "deskHeight canopyInside pilotEye handModules statsQuality hullDoorExit hullStyle slopedDecks smoothing panels").split()
print(" ".join(k for k in keys if k not in d))' "$WORK/plan/saved1.json" 2>&1)
	if [ -z "$missing" ] && cmp -s "$WORK/plan/saved1.json" "$WORK/plan/saved2.json"; then
		pass=$((pass+1))
		echo "  ok    a saved plan holds every setting, and saving it again changes nothing"
	else
		fail=$((fail+1))
		echo "  FAIL  a saved plan leaves out settings ($missing) or changes when saved again"
	fi
	# The same plan builds to the same file, every time, from the command line
	# or the designer. A window or door in the plan makes the engine's cuts
	# matter, which is where the order of its parts shows.
	"$SHIPGEN" build-plan "$WORK/plan/example.json" --out "$WORK/plan/again.SoH" > /dev/null 2>&1
	designerSame=yes
	if [ -x "$(dirname "$SHIPGEN")/shipgen-designer" ]; then
		QT_QPA_PLATFORM=offscreen "$(dirname "$SHIPGEN")/shipgen-designer" --open "$WORK/plan/example.json" --export "$WORK/plan/again-designer.SoH" > /dev/null 2>&1
		cmp -s "$WORK/plan/example.SoH" "$WORK/plan/again-designer.SoH" || designerSame=no
	fi
	if cmp -s "$WORK/plan/example.SoH" "$WORK/plan/again.SoH" && [ "$designerSame" = yes ]; then
		pass=$((pass+1))
		echo "  ok    the same plan builds to the same file, from the command line and the designer"
	else
		fail=$((fail+1))
		echo "  FAIL  the same plan built to different files (designer the same: $designerSame)"
	fi
	# A repaint through the hull cache equals a full build (the user,
	# 2026-12-14): the example with another colour, built after the plan as it
	# was, keeps the hull it shaped and still writes the same file as a build
	# from nothing. A livery cut changes what the hull is shaped from.
	python3 - "$WORK/plan/example.json" "$WORK/plan/repaint.json" "$WORK/plan/repaint-cut.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
d['palette'][0]['colour'] = '#3050a0'
d['palette'][0].update(shine=80, reflect=0.4, selfLit=0.2)
json.dump(d, open(sys.argv[2], 'w'))
d['palette'][-1]['livery'] = not d['palette'][-1].get('livery', False)
json.dump(d, open(sys.argv[3], 'w'))
PY
	"$SHIPGEN" build-plan "$WORK/plan/repaint.json" --out "$WORK/plan/repaint-full.SoH" --no-hull-cache > /dev/null 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/repaint.json" --after "$WORK/plan/example.json" --out "$WORK/plan/repaint-fast.SoH" > "$WORK/plan/repaint-fast.txt" 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/repaint-cut.json" --out "$WORK/plan/repaint-cut-full.SoH" --no-hull-cache > /dev/null 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/repaint-cut.json" --after "$WORK/plan/example.json" --out "$WORK/plan/repaint-cut-fast.SoH" > "$WORK/plan/repaint-cut-fast.txt" 2>&1
	if grep -q '^Hull cache   : kept$' "$WORK/plan/repaint-fast.txt" &&
			cmp -s "$WORK/plan/repaint-full.SoH" "$WORK/plan/repaint-fast.SoH" &&
			! cmp -s "$WORK/plan/example.SoH" "$WORK/plan/repaint-fast.SoH" &&
			grep -q '^Hull cache   : shaped again$' "$WORK/plan/repaint-cut-fast.txt" &&
			cmp -s "$WORK/plan/repaint-cut-full.SoH" "$WORK/plan/repaint-cut-fast.SoH"; then
		pass=$((pass+1))
		echo "  ok    a repaint keeps the hull and builds the same file as a full build; a livery cut shapes it again"
	else
		fail=$((fail+1))
		echo "  FAIL  a repaint through the hull cache differs from a full build, or the cache did not (or did) keep the hull"
		grep '^Hull cache' "$WORK/plan/repaint-fast.txt" "$WORK/plan/repaint-cut-fast.txt"
	fi
	if grep -q '^Ladders      : 1$' "$WORK/plan/build.txt" && grep -q '^Doors        : 3$' "$WORK/plan/build.txt"; then
		pass=$((pass+1))
		echo "  ok    the example plan has its doors and its ladder"
	else
		fail=$((fail+1))
		echo "  FAIL  the example plan lost doors or the ladder"
		sed -n 1,12p "$WORK/plan/build.txt"
	fi
	# Walkways (#19): a balcony with railings drawn out in the air gets a
	# floor of its own and railings, a Barrier to stand on and a hull void
	# over it, and nothing of it counts as sticking out of the hull. The
	# example plan's roof is a walkway by itself only once people can get onto
	# it: not at first, then through a door out of the bridge's ceiling. With
	# roofsWalkable off there are none.
	cp "$WORK/plan/example.json" "$WORK/plan/walk.json"
	"$SHIPGEN" plan-tool "$WORK/plan/walk.json" resize_grid '{"sizeX":36,"sizeY":20}' > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$WORK/plan/walk.json" add_walkway '{"deck":2,"x":8,"y":18,"sizeX":6,"sizeY":2,"railings":true}' > /dev/null 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/walk.json" --out "$WORK/plan/walk.SoH" > "$WORK/plan/walk.txt" 2>&1
	cp "$WORK/plan/walk.json" "$WORK/plan/walk-up.json"
	"$SHIPGEN" plan-tool "$WORK/plan/walk-up.json" add_hatch '{"deck":2,"x":24,"y":10,"sizeX":2,"sizeY":2,"through":"ceiling","way":"ladder"}' > /dev/null 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/walk-up.json" --out "$WORK/plan/walk-up.SoH" > "$WORK/plan/walk-up.txt" 2>&1
	cp "$WORK/plan/example.json" "$WORK/plan/noroof.json"
	"$SHIPGEN" plan-tool "$WORK/plan/noroof.json" set_settings '{"roofsWalkable":false}' > /dev/null 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/noroof.json" --out "$WORK/plan/noroof.SoH" > "$WORK/plan/noroof.txt" 2>&1
	walkBarriers=$("$SHIPGEN" parts "$WORK/plan/walk.SoH" 2>&1 | grep -c 'Barrier  \[Walkway\]')
	walkVoids=$("$SHIPGEN" parts "$WORK/plan/walk.SoH" 2>&1 | grep -c 'Hull Void  \[Walkway\]')
	if grep -q 'Walkways (experimental): 1,' "$WORK/plan/walk.txt" && grep -q 'with a floor of its own out in the air' "$WORK/plan/walk.txt" &&
			grep -q '1 roof(s) .* are not walkways: nobody gets onto them' "$WORK/plan/walk.txt" &&
			grep -q 'Walkways (experimental): 2,' "$WORK/plan/walk-up.txt" && ! grep -q 'not walkways' "$WORK/plan/walk-up.txt" &&
			grep -q 'Errors (0)' "$WORK/plan/walk-up.txt" &&
			grep -q 'railing(s)' "$WORK/plan/walk.txt" && [ "$walkVoids" -eq 1 ] && [ "$walkBarriers" -ge 1 ] &&
			! grep -q "'Walkway' reaches" "$WORK/plan/walk.txt" && grep -q 'Errors (0)' "$WORK/plan/walk.txt" &&
			! grep -q 'Walkways' "$WORK/plan/noroof.txt" && grep -q '"roofsWalkable": false' "$WORK/plan/noroof.json"; then
		pass=$((pass+1))
		echo "  ok    walkways on a railed balcony and on a roof people get onto, each a barrier with a void over it; none with roofs off"
	else
		fail=$((fail+1))
		echo "  FAIL  walkways"
		grep -hE 'Walkway|walkway|roof|Errors' "$WORK/plan/walk.txt" "$WORK/plan/walk-up.txt" "$WORK/plan/noroof.txt" | head -10
		echo "barriers $walkBarriers voids $walkVoids"
	fi
	# Door pictures (by default): every door without a texture of its own
	# shows its kind's picture from one image in one palette slot: the room
	# doors, the hull door and the round hatch of the walkway plan with a door
	# out of the bridge's ceiling; the room door's big faces take the room
	# door's cell (top left of the image: u up to a quarter, v from a quarter
	# up). doorLook plain keeps the old tinted look, and no image.
	if [ -f "$WORK/plan/walk-up.SoH" ]; then
		"$SHIPGEN" faces "$WORK/plan/walk-up.SoH" > "$WORK/plan/doorpic-faces.txt" 2>&1
		doorSlot=$(sed -n 's/^  slot \([0-9]*\): .*doors-1.png$/\1/p' "$WORK/plan/doorpic-faces.txt")
		roomDoor=$("$SHIPGEN" parts "$WORK/plan/walk-up.SoH" 2>&1 | awk '/Automatic Door/{ print $1; exit }')
		cp "$WORK/plan/walk-up.json" "$WORK/plan/doorplain.json"
		"$SHIPGEN" plan-tool "$WORK/plan/doorplain.json" set_settings '{"doorLook":"plain"}' > /dev/null 2>&1
		"$SHIPGEN" build-plan "$WORK/plan/doorplain.json" --out "$WORK/plan/doorplain.SoH" > "$WORK/plan/doorplain.txt" 2>&1
		if [ -n "$doorSlot" ] && [ -n "$roomDoor" ] &&
				grep -q 'Door pictures (texture slot [0-9]*): .*between rooms, .*through the hull, .*round hatches' "$WORK/plan/walk-up.txt" &&
				"$SHIPGEN" tris "$WORK/plan/walk-up.SoH" "$roomDoor" 0 --uv 2>&1 | head -1 | qgrep  "^slot $doorSlot " &&
				"$SHIPGEN" tris "$WORK/plan/walk-up.SoH" "$roomDoor" 0 --uv 2>&1 | head -1 |
					awk '{ n = split($0, a, "|"); for(i = 2; i <= n; i++){ split(a[i], b, /[ )]+/); if(b[2] > .26 || b[3] < .24) bad = 1 } exit bad }' &&
				grep -q '"doorTexture": -2' "$WORK/plan/doorplain.json" && ! grep -q 'Door pictures' "$WORK/plan/doorplain.txt" &&
				! "$SHIPGEN" faces "$WORK/plan/doorplain.SoH" 2>&1 | qgrep  'doors-1.png' && grep -q 'Errors (0)' "$WORK/plan/doorplain.txt"; then
			pass=$((pass+1))
			echo "  ok    door pictures: room doors, a hull door and a round hatch from one image; plain doors without"
			check "door pictures" "$WORK/plan/walk-up.SoH"
		else
			fail=$((fail+1))
			echo "  FAIL  door pictures"
			grep -E 'Door pictures|Errors' "$WORK/plan/walk-up.txt" "$WORK/plan/doorplain.txt"; grep doors-1 "$WORK/plan/doorpic-faces.txt"
			"$SHIPGEN" tris "$WORK/plan/walk-up.SoH" "$roomDoor" 0 --uv 2>&1 | head -1 | cut -c1-200
		fi
	fi
	# Outdoor stairs (#18): on the example ship with more room round it, a
	# balcony walkway out in the air with stairs from it up onto the roof of
	# deck 1; people walk up and down them as the game moves them, and the
	# balcony's railings leave the foot of the stairs open. In a small
	# building, stairs from the ground up to an upper room's hull door are
	# that door's way out (no ramp of its own).
	cp "$WORK/plan/example.json" "$WORK/plan/stairs-out.json"
	"$SHIPGEN" plan-tool "$WORK/plan/stairs-out.json" resize_grid '{"sizeX":36,"sizeY":28}' > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$WORK/plan/stairs-out.json" add_walkway '{"deck":1,"x":8,"y":0,"sizeX":6,"sizeY":3,"railings":true}' > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$WORK/plan/stairs-out.json" add_outdoor_stairs '{"deck":1,"x":10,"y":3,"climbs":"port"}' > "$WORK/plan/stairs-out-add.txt" 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/stairs-out.json" --out "$WORK/plan/stairs-out.SoH" > "$WORK/plan/stairs-out.txt" 2>&1
	walkUp=$("$SHIPGEN" walk "$WORK/plan/stairs-out.SoH" 64 -37.5 2.3 55.2 -37.5 2.3 2>&1; "$SHIPGEN" walk "$WORK/plan/stairs-out.SoH" 55.2 -37.5 2.3 39.6 -37.5 12.3 2>&1; "$SHIPGEN" walk "$WORK/plan/stairs-out.SoH" 39.6 -37.5 12.3 55.2 -37.5 2.3 2>&1)
	P="$WORK/plan/door-stairs.json"
	"$SHIPGEN" plan-tool "$P" new_plan '{"kind":"building","sizeX":20,"sizeY":20,"decks":2,"cellFeet":5,"deckFeet":10}' --new > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$P" add_room '{"type":"Hall","label":"Hall","deck":1,"x":4,"y":4,"sizeX":9,"sizeY":8}' > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$P" add_room '{"type":"Hall","label":"Loft","deck":2,"x":4,"y":4,"sizeX":9,"sizeY":11}' > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$P" add_door '{"from":"Hall","to":"outside","side":"starboard"}' > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$P" add_door '{"from":"Loft","to":"outside","side":"fore"}' > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$P" connect_decks '{"lower":"Hall","upper":"Loft"}' > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$P" add_outdoor_stairs '{"deck":1,"x":16,"y":9,"climbs":"aft"}' > "$WORK/plan/door-stairs-add.txt" 2>&1
	"$SHIPGEN" build-plan "$P" --out "$WORK/plan/door-stairs.SoH" > "$WORK/plan/door-stairs.txt" 2>&1
	if grep -q 'Outdoor stairs on deck 1 from cell 10,3' "$WORK/plan/stairs-out-add.txt" &&
			grep -q 'Outdoor stairs and ramps (experimental): 1' "$WORK/plan/stairs-out.txt" &&
			[ "$(printf '%s\n' "$walkUp" | grep -c '^clear for')" -eq 3 ] && grep -q 'Errors (0)' "$WORK/plan/stairs-out.txt" &&
			grep -q 'up to a hull door' "$WORK/plan/door-stairs-add.txt" &&
			grep -q 'are the way out of a hull door' "$WORK/plan/door-stairs.txt" &&
			grep -q '^Ramps        : 1$' "$WORK/plan/door-stairs.txt" && grep -q 'Errors (0)' "$WORK/plan/door-stairs.txt"; then
		pass=$((pass+1))
		echo "  ok    outdoor stairs from a balcony up onto a roof, walked both ways; up to a hull door as its way out"
	else
		fail=$((fail+1))
		echo "  FAIL  outdoor stairs"
		cat "$WORK/plan/stairs-out-add.txt" "$WORK/plan/door-stairs-add.txt"
		printf '%s\n' "$walkUp"
		grep -hE 'Outdoor|outdoor|Ramps|Errors' "$WORK/plan/stairs-out.txt" "$WORK/plan/door-stairs.txt" | head -8
	fi
	# Doors out through the hull in a floor or a ceiling (#22, #23), each over
	# several cells, with a ladder or a ramp where the drop is: up from the
	# ground through a floor, up from the room's floor out of a ceiling onto
	# the roof (whose walkway leaves the opening clear). Each is walked as the
	# game moves people; with the doors shut, the ceiling's ladder is blocked.
	H="$WORK/plan/hatch-out.json"
	cp "$WORK/plan/example.json" "$H"
	"$SHIPGEN" plan-tool "$H" add_hatch '{"deck":1,"x":10,"y":10,"sizeX":2,"sizeY":2,"through":"floor","way":"ladder"}' > "$WORK/plan/hatch-out-add.txt" 2>&1
	"$SHIPGEN" plan-tool "$H" add_hatch '{"deck":1,"x":10,"y":14,"sizeX":2,"sizeY":2,"through":"ceiling","way":"ladder"}' >> "$WORK/plan/hatch-out-add.txt" 2>&1
	"$SHIPGEN" plan-tool "$H" add_hatch '{"deck":1,"x":16,"y":7,"sizeX":4,"sizeY":2,"through":"floor","way":"ramp","rampSide":"fore"}' >> "$WORK/plan/hatch-out-add.txt" 2>&1
	"$SHIPGEN" plan-tool "$H" add_hatch '{"deck":2,"x":22,"y":6,"sizeX":4,"sizeY":2,"through":"ceiling","way":"ramp","rampSide":"aft"}' >> "$WORK/plan/hatch-out-add.txt" 2>&1
	"$SHIPGEN" build-plan "$H" --out "$WORK/plan/hatch-out.SoH" > "$WORK/plan/hatch-out.txt" 2>&1
	S2="$WORK/plan/hatch-out.SoH"
	hatchWalks=$("$SHIPGEN" walk "$S2" -19.1 -35 -4.9 -19.1 -35 3.8 2>&1; "$SHIPGEN" walk "$S2" 0 5.6 -2.4 0 10 3.8 2>&1;
			"$SHIPGEN" walk "$S2" -35 -30.9 3.8 -35 -30.9 15.3 2>&1; "$SHIPGEN" walk "$S2" -35 -30.9 15.3 -35 -28 15.3 2>&1;
			"$SHIPGEN" walk "$S2" 5 37.3 13.8 5 20 25.3 2>&1)
	hatchShut=$("$SHIPGEN" walk "$S2" -35 -30.9 3.8 -35 -30.9 15.3 --closed 2>&1)
	if [ "$(grep -c 'out through the hull' "$WORK/plan/hatch-out-add.txt")" -eq 4 ] &&
			[ "$(printf '%s\n' "$hatchWalks" | grep -c '^clear for')" -eq 5 ] && echo "$hatchShut" | qgrep '^stopped' &&
			grep -q '^Floor doors  : 4$' "$WORK/plan/hatch-out.txt" && grep -q '^Ramps        : 3$' "$WORK/plan/hatch-out.txt" &&
			[ "$("$SHIPGEN" parts "$S2" | grep -c 'Hull Door  \[Hull Door\]')" -ge 5 ] &&
			"$SHIPGEN" plan-tool "$H" show_deck '{"deck":1}' 2>&1 | qgrep 'hatch in the ceiling (out onto the roof): cell 10,14, with a ladder' &&
			grep -q 'Errors (0)' "$WORK/plan/hatch-out.txt"; then
		pass=$((pass+1))
		echo "  ok    doors out through floors and ceilings, with ladders and ramps, walked"
	else
		fail=$((fail+1))
		echo "  FAIL  doors out through floors and ceilings"
		cat "$WORK/plan/hatch-out-add.txt"
		printf '%s\n%s\n' "$hatchWalks" "$hatchShut"
		grep -hE 'Floor doors|Ramps|Ladders|door out|ramp|ladder|Errors' "$WORK/plan/hatch-out.txt" | head -10
	fi
	# Walking room round the hull: where the game's outlines of the hull
	# (each 2 ft bigger than its view from the top, the side and the front)
	# would stop people short of it, hull voids open the ground up, never
	# reaching within a foot of a part. Beside the example's tapering bow the
	# ground is blocked without them and free with them.
	"$SHIPGEN" build-plan "$WORK/plan/example.json" --out "$WORK/plan/noclear.SoH" --no-hull-clearance > /dev/null 2>&1
	clearWith=$("$SHIPGEN" probe "$WORK/plan/example.SoH" -4.5 92.5 -2.3 2>&1)
	clearWithout=$("$SHIPGEN" probe "$WORK/plan/noclear.SoH" -4.5 92.5 -2.3 2>&1)
	if grep -q 'Walking room round the hull: [1-9]' "$WORK/plan/build.txt" &&
			"$SHIPGEN" parts "$WORK/plan/example.SoH" | qgrep 'Hull Void  \[Hull Clearance\]' &&
			! "$SHIPGEN" parts "$WORK/plan/noclear.SoH" | qgrep 'Hull Clearance' &&
			echo "$clearWith" | qgrep "the ship's test: free" && echo "$clearWith" | qgrep 'in void .*\[Hull Clearance\]' &&
			echo "$clearWithout" | qgrep "the ship's test: blocked"; then
		pass=$((pass+1))
		echo "  ok    hull voids give walking room where the game's outlines of the hull would stop people"
	else
		fail=$((fail+1))
		echo "  FAIL  walking room round the hull"
		grep 'Walking room' "$WORK/plan/build.txt"
		echo "  with: $clearWith"
		echo "  without: $clearWithout"
	fi
	# Decals kept in the plan, with the image next to it, go on at the end of
	# the build.
	cp "$WORK/decal.png" "$WORK/plan/decal.png"
	sed 's/"format": "shipgen-triplan",/"format": "shipgen-triplan", "decals": [ { "image": "decal.png", "projection": "flat", "from": [1, 0, 0], "width": 8, "sides": "both" } ],/' \
		"$WORK/plan/example.json" > "$WORK/plan/decals.json"
	if "$SHIPGEN" build-plan "$WORK/plan/decals.json" --out "$WORK/plan/decals.SoH" > "$WORK/plan/decals.txt" 2>&1 \
			&& grep -q '^Decals       : 2 ' "$WORK/plan/decals.txt"; then
		pass=$((pass+1))
		echo "  ok    the plan's decals go on the built hull"
		check "the example plan with decals" "$WORK/plan/decals.SoH"
	else
		fail=$((fail+1))
		echo "  FAIL  the plan's decals did not go on"
		grep -i 'decal' "$WORK/plan/decals.txt" | head -3
	fi
	# A building's decals as well (its build used to end before them, silently).
	sed 's/"format": "shipgen-triplan",/"format": "shipgen-triplan", "mode": "building", "decals": [ { "image": "decal.png", "projection": "flat", "from": [0, -1, 0], "width": 8 } ],/' \
		"$WORK/plan/example.json" > "$WORK/plan/bdecals.json"
	if "$SHIPGEN" build-plan "$WORK/plan/bdecals.json" --out "$WORK/plan/bdecals.SoH" > "$WORK/plan/bdecals.txt" 2>&1 \
			&& grep -q '^Decals       : 1 ' "$WORK/plan/bdecals.txt" &&
			[ "$("$SHIPGEN" parts "$WORK/plan/bdecals.SoH" 2>&1 | grep -c '  Decal  ')" = 1 ]; then
		pass=$((pass+1))
		echo "  ok    a building's decals go on it"
		check "the building with a decal" "$WORK/plan/bdecals.SoH"
	else
		fail=$((fail+1))
		echo "  FAIL  a building's decals did not go on"
		grep -i 'decal' "$WORK/plan/bdecals.txt" | head -3
	fi
	# Maintenance consoles (service panels): on a real wall of the engine
	# room, never in a doorway or out of the hull; none without an engine room.
	"$SHIPGEN" parts "$WORK/plan/example.SoH" > "$WORK/plan/example-parts.txt" 2>&1
	sed 's/"type": "Engine Room"/"type": "Hall"/' "$WORK/plan/example.json" > "$WORK/plan/no-engine.json"
	"$SHIPGEN" build-plan "$WORK/plan/no-engine.json" --out "$WORK/plan/no-engine.SoH" > /dev/null 2>&1
	if [ "$(grep -c 'Service Panel' "$WORK/plan/example-parts.txt")" = 5 ] &&
			! grep 'Service Panel' "$WORK/plan/example-parts.txt" | qgrep -v 'y -50.0..-50.0' &&
			! "$SHIPGEN" audit "$WORK/plan/example.SoH" 2>&1 | qgrep 'Service Panel' &&
			[ "$("$SHIPGEN" parts "$WORK/plan/no-engine.SoH" 2>&1 | grep -c 'Service Panel')" = 0 ]; then
		pass=$((pass+1))
		echo "  ok    maintenance consoles go on a free wall of the engine room, and only there"
	else
		fail=$((fail+1))
		echo "  FAIL  maintenance consoles are misplaced"
		grep 'Service Panel' "$WORK/plan/example-parts.txt"
	fi
	# The hull's inside, seen through the windows (where the game shows the
	# sky), is covered: few rays from the rooms still see out past the glass.
	"$SHIPGEN" window-check "$WORK/plan/example.SoH" > "$WORK/plan/window-check.txt" 2>&1
	if grep -q '^Window lining: [0-9]* faces$' "$WORK/plan/build.txt" &&
			awk '/^Leaky windows/ { gsub(/[(]/, ""); split($0, f, " "); leaks = f[4] + 0; rays = f[6] + 0 } END { exit !(rays > 0 && leaks * 50 < rays) }' "$WORK/plan/window-check.txt"; then
		pass=$((pass+1))
		echo "  ok    the hull's inside behind the windows is lined (under 2 % of rays see out past the glass)"
	else
		fail=$((fail+1))
		echo "  FAIL  the hull's inside shows through round the windows"
		grep -E '^Window lining' "$WORK/plan/build.txt"; sed -n 1,3p "$WORK/plan/window-check.txt"
	fi
	if grep -q '^Windows      : 29$' "$WORK/plan/build.txt"; then
		pass=$((pass+1))
		echo "  ok    the example plan has its 29 windows (8 at the sides of the bridge, 20 round the bow, 1 in the hall)"
	else
		fail=$((fail+1))
		echo "  FAIL  the example plan lost windows"
		grep '^Windows' "$WORK/plan/build.txt"
	fi
	# Turned around, the example keeps all it has; turned twice, it is the
	# same plan (TriPlan::Flip). Mirrored and upside down twice too.
	if "$SHIPGEN" plan-flip "$WORK/plan/example.json" "$WORK/plan/turned.json" --turn > /dev/null 2>&1 &&
			"$SHIPGEN" build-plan "$WORK/plan/turned.json" --out "$WORK/plan/turned.SoH" > "$WORK/plan/turned.txt" 2>&1 &&
			diff <(grep -E '^(Rooms|Doors|Windows|Ladders|Stations|Errors)' "$WORK/plan/build.txt") \
				<(grep -E '^(Rooms|Doors|Windows|Ladders|Stations|Errors)' "$WORK/plan/turned.txt") > /dev/null; then
		pass=$((pass+1))
		echo "  ok    the example plan turned around keeps its rooms, doors, windows, ladder and stations"
	else
		fail=$((fail+1))
		echo "  FAIL  the example plan turned around lost something"
		diff <(grep -E '^(Rooms|Doors|Windows|Ladders|Stations|Errors)' "$WORK/plan/build.txt") \
			<(grep -E '^(Rooms|Doors|Windows|Ladders|Stations|Errors)' "$WORK/plan/turned.txt")
	fi
	twice=ok
	for how in --turn --mirror --fore-aft --upside-down; do
		"$SHIPGEN" plan-flip "$WORK/plan/example.json" "$WORK/plan/once.json" $how > /dev/null 2>&1
		"$SHIPGEN" plan-flip "$WORK/plan/once.json" "$WORK/plan/twice.json" $how > /dev/null 2>&1
		cmp -s "$WORK/plan/example.json" "$WORK/plan/twice.json" || twice="not the same after $how twice"
	done
	# A quarter turn (TriPlan::Rotate): clockwise then anticlockwise, and
	# four times clockwise, are the plan again; turned once it builds with
	# all it had, the grid's width and depth swapped.
	"$SHIPGEN" plan-flip "$WORK/plan/example.json" "$WORK/plan/once.json" --clockwise > /dev/null 2>&1
	"$SHIPGEN" plan-flip "$WORK/plan/once.json" "$WORK/plan/twice.json" --anticlockwise > /dev/null 2>&1
	cmp -s "$WORK/plan/example.json" "$WORK/plan/twice.json" || twice="not the same after a quarter turn back"
	cp "$WORK/plan/example.json" "$WORK/plan/four.json"
	for i in 1 2 3 4; do
		"$SHIPGEN" plan-flip "$WORK/plan/four.json" "$WORK/plan/four.json" --clockwise > /dev/null 2>&1
	done
	cmp -s "$WORK/plan/example.json" "$WORK/plan/four.json" || twice="not the same after four quarter turns"
	if "$SHIPGEN" build-plan "$WORK/plan/once.json" --out "$WORK/plan/quarter.SoH" > "$WORK/plan/quarter.txt" 2>&1 &&
			diff <(grep -E '^(Rooms|Doors|Windows|Ladders|Stations|Errors)' "$WORK/plan/build.txt") \
				<(grep -E '^(Rooms|Doors|Windows|Ladders|Stations|Errors)' "$WORK/plan/quarter.txt") > /dev/null &&
			python3 -c "import json,sys; a=json.load(open(sys.argv[1])); b=json.load(open(sys.argv[2])); sys.exit(0 if (a['width'],a['depth'])==(b['depth'],b['width']) else 1)" \
				"$WORK/plan/example.json" "$WORK/plan/once.json"; then
		pass=$((pass+1))
		echo "  ok    the example plan turned a quarter turn keeps its rooms, doors, windows, ladder and stations"
	else
		fail=$((fail+1))
		echo "  FAIL  the example plan turned a quarter turn lost something"
		diff <(grep -E '^(Rooms|Doors|Windows|Ladders|Stations|Errors)' "$WORK/plan/build.txt") \
			<(grep -E '^(Rooms|Doors|Windows|Ladders|Stations|Errors)' "$WORK/plan/quarter.txt")
	fi
	# One deck a quarter turn: the grid grows when it would not fit, and the
	# deck keeps every triangle; turned back it is where it was.
	"$SHIPGEN" plan-flip "$WORK/plan/example.json" "$WORK/plan/deck1.json" --clockwise --deck 1 > "$WORK/plan/deck1.txt" 2>&1
	"$SHIPGEN" plan-flip "$WORK/plan/deck1.json" "$WORK/plan/deck1back.json" --anticlockwise --deck 1 > /dev/null 2>&1
	if python3 - "$WORK/plan/example.json" "$WORK/plan/deck1.json" "$WORK/plan/deck1back.json" <<'PY'
import json, sys
def dec(s):
    out = []
    for p in s.split(','):
        if p:
            n, v = p.split('*'); out += [int(v)] * int(n)
    return out
plans = [json.load(open(f)) for f in sys.argv[1:]]
counts = [[sum(1 for v in dec(L['hull']) if v) for L in p['layers']] for p in plans]
if not (counts[0] == counts[1] == counts[2]):
    sys.exit(1)
# Back where it was: each deck's drawn cells, from the middle of the grid.
def cells(p, d):
    W, D = p['width'], p['depth']
    h = dec(p['layers'][d]['hull'])
    return sorted((i // 4 % W - W / 2, i // 4 // W - D / 2, i % 4) for i, v in enumerate(h) if v)
sys.exit(0 if all(cells(plans[0], d) == cells(plans[2], d) for d in range(len(plans[0]['layers']))) else 1)
PY
	then
		pass=$((pass+1))
		echo "  ok    one deck turned a quarter turn keeps its hull, and turned back is where it was"
	else
		fail=$((fail+1))
		echo "  FAIL  one deck turned a quarter turn"
		cat "$WORK/plan/deck1.txt"
	fi
	# Fighter mode (experimental): a model at its real length becomes a
	# fighter plan (small cells, low decks, no FTL, no automatic berths); with
	# nothing drawn the build says what is missing; with a cockpit, a side
	# door and a helm placed by hand the engine takes it with no warnings.
	"$SHIPGEN" plan-from-model "$HERE/testdata/testhull.stl" "$WORK/plan/fighter.json" --length 45 --fighter > /dev/null 2>&1
	python3 - "$WORK/plan/fighter.json" "$WORK/plan/fighter-cockpit.json" <<'PY'
import json, sys
p = json.load(open(sys.argv[1])); W, D = p['width'], p['depth']
def dec(s):
    o = []
    for part in s.split(','):
        if part:
            n, v = part.split('*'); o += [int(v)] * int(n)
    return o
def enc(a):
    out = []; i = 0
    while i < len(a):
        j = i
        while j < len(a) and a[j] == a[i]: j += 1
        out.append(f"{j-i}*{a[i]}"); i = j
    return ','.join(out)
full = lambda h, cx, cy: 0 <= cx < W and 0 <= cy < D and all(h[(cy*W+cx)*4+k] for k in range(4))
best = None
for d, L in enumerate(p['layers']):
    h = dec(L['hull'])
    for cy in range(D):
        for cx in range(W):
            if best is None and all(full(h, cx+i, cy+j) for i in range(4) for j in range(2)):
                best = (d, cx, cy)
d, cx, cy = best
L = p['layers'][d]; h = dec(L['hull']); r = dec(L['room']) if L.get('room') else [-1] * len(h)
for i in range(4):
    for j in range(2):
        for k in range(4): r[((cy+j)*W+cx+i)*4+k] = 0
L['room'] = enc(r)
p['stations'] = [{'deck': d, 'x': cx + 2.6, 'y': cy + 1.0, 'yaw': 0, 'type': 'helm', 'seat': 'chair'}]
p['doors'] = [{'deck': d, 'x': cx + 1, 'y': cy, 'side': 0}]
json.dump(p, open(sys.argv[2], 'w'))
PY
	"$SHIPGEN" build-plan "$WORK/plan/fighter.json" --out "$WORK/plan/fighter.SoH" > "$WORK/plan/fighter.txt" 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/fighter-cockpit.json" --out "$WORK/plan/fighter-cockpit.SoH" > "$WORK/plan/fighter-cockpit.txt" 2>&1
	if python3 -c "import json,sys; p=json.load(open(sys.argv[1])); sys.exit(0 if p.get('mode')=='fighter' and p['template']=='fighter' and p['cellFeet']==2.5 and p['deckFeet']==4.5 and p.get('autoBerths') is False else 1)" "$WORK/plan/fighter.json" &&
			grep -q 'Fighter mode: there is no cockpit' "$WORK/plan/fighter.txt" &&
			grep -q 'Fighter mode: there is no way in' "$WORK/plan/fighter.txt" &&
			grep -q '^Stations     : 1 (1 placed by hand)$' "$WORK/plan/fighter-cockpit.txt" &&
			grep -q '^Berths       : 0$' "$WORK/plan/fighter-cockpit.txt" &&
			grep -q 'Fighter mode is experimental' "$WORK/plan/fighter-cockpit.txt" &&
			! grep -q 'Fighter mode: there is' "$WORK/plan/fighter-cockpit.txt" &&
			grep -q 'Errors (0)' "$WORK/plan/fighter-cockpit.txt" && grep -q 'Warnings (0)' "$WORK/plan/fighter-cockpit.txt"; then
		pass=$((pass+1))
		echo "  ok    fighter mode (experimental): a fighter from a model, with a cockpit, door and helm"
	else
		fail=$((fail+1))
		echo "  FAIL  fighter mode"
		grep -E 'Fighter|^Stations|^Berths|Error|Warning' "$WORK/plan/fighter.txt" "$WORK/plan/fighter-cockpit.txt"
	fi
	# Building mode: the example plan drawn as an office building. It is
	# built as a building blueprint (structure 3, office), stands on the
	# ground, gets a site and parking, and the engine takes it.
	"$SHIPGEN" building-brief office_block "$WORK/plan/office-brief.json" > /dev/null 2>&1
	python3 - "$WORK/plan/example.json" "$WORK/plan/office-brief.json" "$WORK/plan/building.json" <<'PY'
import json, sys
p = json.load(open(sys.argv[1]))
b = json.load(open(sys.argv[2]))
b['rooms'] = []
p['mode'] = 'building'
p['building'] = b
p['name'] = 'Drawn Office'
json.dump(p, open(sys.argv[3], 'w'))
PY
	"$SHIPGEN" build-plan "$WORK/plan/building.json" --out "$WORK/plan/building.SoH" > "$WORK/plan/building.txt" 2>&1
	"$SHIPGEN" parts "$WORK/plan/building.SoH" > "$WORK/plan/building-parts.txt" 2>&1
	"$SHIPGEN" inspect "$WORK/plan/building.SoH" > "$WORK/plan/building-inspect.txt" 2>&1
	if grep -q 'Errors (0)' "$WORK/plan/building.txt" &&
			grep -q ' Site ' "$WORK/plan/building-parts.txt" &&
			grep -q 'Ground Vehicle Parking Spot' "$WORK/plan/building-parts.txt" &&
			grep -qi 'building' "$WORK/plan/building-inspect.txt" &&
			grep -q 'hull volume' "$WORK/plan/building.txt"; then
		pass=$((pass+1))
		echo "  ok    building mode: a drawn plan becomes a building blueprint with a site and parking"
	else
		fail=$((fail+1))
		echo "  FAIL  building mode"
		grep -E 'Error|Warning|Note' "$WORK/plan/building.txt" | head -10
	fi
	# The building's site (plot): without one drawn, the closest rectangle
	# round everything; a site drawn is the game's site, the generated parking
	# goes inside it (or is left out), and whatever is outside it stops the
	# build. A ship plan has no site.
	python3 - "$WORK/plan/building.json" "$WORK/plan" "$WORK/plan/example.json" <<'PY'
import json, sys
p = json.load(open(sys.argv[1]))
def save(name, site):
    q = json.loads(json.dumps(p))
    q['areas'] = [dict(deck=0, x0=site[0], y0=site[1], x1=site[2], y1=site[3], kind='site')]
    json.dump(q, open(sys.argv[2] + '/' + name, 'w'))
save('site-big.json', (-3, -16, 39, 19))      # Room for all, the parking too.
save('site-tight.json', (-3, -3, 39, 19))     # The building, no room for the parking.
save('site-small.json', (0, 0, 20, 16))       # Half the hull outside.
s = json.load(open(sys.argv[3]))
s['areas'] = [dict(deck=0, x0=0, y0=0, x1=4, y1=4, kind='site')]
json.dump(s, open(sys.argv[2] + '/site-ship.json', 'w'))
PY
	for n in big tight small ship; do
		"$SHIPGEN" build-plan "$WORK/plan/site-$n.json" --out "$WORK/plan/site-$n.SoH" > "$WORK/plan/site-$n.txt" 2>&1
	done
	if grep -q 'No site was drawn: the site is the closest rectangle' "$WORK/plan/building.txt" &&
			grep -q '^Errors (0)' "$WORK/plan/site-big.txt" && grep -q 'The site drawn: 210 by 175 ft' "$WORK/plan/site-big.txt" &&
			! grep -q 'did not fit in the site' "$WORK/plan/site-big.txt" &&
			grep -q '^Errors (0)' "$WORK/plan/site-tight.txt" && grep -q 'parking spot(s) did not fit in the site' "$WORK/plan/site-tight.txt" &&
			grep -q 'Site: [0-9]* hull cells (with their skin) on deck 1 are outside the site' "$WORK/plan/site-small.txt" &&
			! grep -q '^Errors (0)' "$WORK/plan/site-small.txt" &&
			grep -q '^Errors (0)' "$WORK/plan/site-ship.txt" && ! grep -qE 'Site:|site drawn|No site was drawn' "$WORK/plan/site-ship.txt"; then
		pass=$((pass+1))
		echo "  ok    building site: drawn or the closest fit; the parking goes inside it; what is outside stops the build; ships have none"
	else
		fail=$((fail+1))
		echo "  FAIL  building site"
		grep -iE 'site|^Errors' "$WORK/plan/building.txt" "$WORK/plan"/site-*.txt | head -20
	fi
	# Expected stats and materials (stats.cpp), with the game's own report
	# code: a higher quality gives a faster ship; volumes set by hand go in
	# as they are, the structure making up the difference; with no berths
	# the warning the game leaves out is given; a building lists its
	# material.
	python3 - "$WORK/plan/example.json" "$WORK/plan" <<'PY'
import json, sys
p = json.load(open(sys.argv[1]))
h = json.loads(json.dumps(p)); h['handModules'] = {'fuel': 2000, 'hold': 500}
json.dump(h, open(sys.argv[2] + '/hand-volumes.json', 'w'))
b = json.loads(json.dumps(p)); b['autoBerths'] = False; b['berths'] = []
json.dump(b, open(sys.argv[2] + '/no-berths.json', 'w'))
PY
	"$SHIPGEN" build-plan "$WORK/plan/hand-volumes.json" --out "$WORK/plan/hand-volumes.SoH" > "$WORK/plan/hand-volumes.txt" 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/no-berths.json" --out "$WORK/plan/no-berths.SoH" > /dev/null 2>&1
	"$SHIPGEN" stats "$WORK/plan/example.SoH" --q 50 > "$WORK/plan/stats-q50.txt" 2>&1
	"$SHIPGEN" stats "$WORK/plan/example.SoH" --q 200 > "$WORK/plan/stats-q200.txt" 2>&1
	"$SHIPGEN" stats "$WORK/plan/hand-volumes.SoH" > "$WORK/plan/stats-hand.txt" 2>&1
	"$SHIPGEN" stats "$WORK/plan/no-berths.SoH" > "$WORK/plan/stats-no-berths.txt" 2>&1
	"$SHIPGEN" stats "$WORK/plan/building.SoH" > "$WORK/plan/stats-building.txt" 2>&1
	acc50=$(grep -o '^[0-9.,]*m/sec. Acceleration' "$WORK/plan/stats-q50.txt" | head -1 | tr -dc '0-9')
	acc200=$(grep -o '^[0-9.,]*m/sec. Acceleration' "$WORK/plan/stats-q200.txt" | head -1 | tr -dc '0-9')
	if [ -n "$acc50" ] && [ -n "$acc200" ] && [ "$acc200" -gt "$acc50" ] &&
			qgrep '^Expected at Q50' "$WORK/plan/stats-q50.txt" &&
			qgrep -E '^  [0-9.,]+ x Metal$' "$WORK/plan/stats-q50.txt" &&
			qgrep 'enough for the stations' "$WORK/plan/stats-q50.txt" &&
			qgrep 'Only a guide\|only a guide' "$WORK/plan/stats-q50.txt" &&
			qgrep '^Errors (0)' "$WORK/plan/hand-volumes.txt" &&
			qgrep 'Volumes set by hand' "$WORK/plan/hand-volumes.txt" &&
			qgrep -E '2[.,]?000m. Fuel Cell' "$WORK/plan/stats-hand.txt" &&
			qgrep -E '500m. Storage Space' "$WORK/plan/stats-hand.txt" &&
			qgrep 'warning: No berths at all' "$WORK/plan/stats-no-berths.txt" &&
			qgrep -E '^  [0-9.,]+ x [A-Z]' "$WORK/plan/stats-building.txt" &&
			! qgrep 'commodity [0-9]' "$WORK/plan/stats-q50.txt" "$WORK/plan/stats-building.txt"; then
		pass=$((pass+1))
		echo "  ok    expected stats: quality, hand-set volumes, berth warnings and materials"
	else
		fail=$((fail+1))
		echo "  FAIL  expected stats (acceleration Q50 $acc50, Q200 $acc200)"
		grep -E 'Acceleration|Fuel Cell|Storage Space|warning|x |Errors|by hand' "$WORK/plan"/stats-*.txt "$WORK/plan/hand-volumes.txt" | head -20
	fi

	# The simple plan tools an AI uses (plantools.h): a small ship drawn by
	# rooms and doors, with the mistakes an AI makes refused with a reason;
	# then the designer's MCP server on standard input and output, answering
	# in order, keeping its files in its folder.
	AI="$WORK/plan/ai.json"
	AIT="$WORK/plan/ai-tools.txt"
	rm -f "$AI"
	"$SHIPGEN" plan-tool "$AI" new_plan '{"name":"AI","sizeX":30,"sizeY":14,"decks":2}' --new > "$AIT" 2>&1
	while IFS='|' read -r tool json; do
		echo "> $tool" >> "$AIT"
		"$SHIPGEN" plan-tool "$AI" "$tool" "$json" >> "$AIT" 2>&1
	done <<'CALLS'
draw_hull|{"deck":1,"toDeck":2,"x":3,"sizeX":22,"sizeY":10,"centred":true}
add_room|{"type":"Hall","deck":1,"x":3,"sizeX":22,"sizeY":2,"centred":true}
add_room|{"type":"Engineering","deck":1,"x":3,"y":2,"sizeX":8,"sizeY":4}
add_room|{"type":"Crew Cabin","deck":1,"x":12,"y":8,"sizeX":8,"sizeY":4}
add_room|{"type":"Bridge","deck":2,"x":17,"sizeX":8,"sizeY":8,"centred":true}
add_room|{"type":"Hall","label":"Upper Hall","deck":2,"x":3,"sizeX":14,"sizeY":2,"centred":true}
add_room|{"type":"Hold","deck":1,"x":5,"sizeX":3,"sizeY":2,"centred":true}
add_door|{"from":"Hall 1","to":"Engine Room 1"}
add_door|{"from":"Hall 1","to":"Crew Cabin 1"}
add_door|{"from":"Hall 1","to":"outside","side":"aft"}
add_door|{"from":"Crew Cabin 1","to":"outside","side":"aft"}
add_door|{"from":"Upper Hall","to":"Bridge 1"}
connect_decks|{"lower":"Hall 1","upper":"Upper Hall"}
add_station|{"type":"helm","room":"Bridge"}
add_berths|{"kind":"crew","room":"Crew Cabin 1","count":4}
add_window|{"room":"Bridge","side":"fore","length":4}
check_plan|{}
CALLS
	"$SHIPGEN" build-plan "$AI" --out "$WORK/plan/ai.SoH" > "$WORK/plan/ai-build.txt" 2>&1
	# The maneuver drive choice: a rocket drive in the blueprint, its stats
	# and materials, and kept when the blueprint is opened as a plan again.
	cp "$AI" "$WORK/plan/ai-rocket.json"
	"$SHIPGEN" plan-tool "$WORK/plan/ai-rocket.json" set_settings '{"maneuverDrive":"rocket"}' >> "$AIT" 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/ai-rocket.json" --out "$WORK/plan/ai-rocket.SoH" > /dev/null 2>&1
	"$SHIPGEN" stats "$WORK/plan/ai-rocket.SoH" > "$WORK/plan/ai-rocket-stats.txt" 2>&1
	"$SHIPGEN" plan-from-blueprint "$WORK/plan/ai-rocket.SoH" "$WORK/plan/ai-rocket-back.json" > /dev/null 2>&1
	mkdir -p "$WORK/plan/mcp"
	cp "$AI" "$WORK/plan/mcp/ai.json"
	cat > "$WORK/plan/mcp-in.jsonl" <<'MCP'
{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"test","version":"1"}}}
{"jsonrpc":"2.0","method":"notifications/initialized"}
{"jsonrpc":"2.0","id":2,"method":"tools/list"}
{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"open_plan","arguments":{"file":"ai"}}}
{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"add_room","arguments":{"type":"Sick Bay","deck":2,"x":5,"y":2,"sizeX":4,"sizeY":4}}}
{"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"build","arguments":{}}}
{"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"undo","arguments":{}}}
{"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"expected_stats","arguments":{"quality":120}}}
{"jsonrpc":"2.0","id":8,"method":"tools/call","params":{"name":"save_blueprint","arguments":{"file":"ai-mcp"}}}
{"jsonrpc":"2.0","id":9,"method":"tools/call","params":{"name":"save_plan","arguments":{"file":"../outside"}}}
{"jsonrpc":"2.0","id":10,"method":"tools/call","params":{"name":"picture","arguments":{"view":"plan","deck":1}}}
{"jsonrpc":"2.0","id":11,"method":"bogus"}
MCP
	if [ -x "$(dirname "$SHIPGEN")/shipgen-designer" ]; then
		QT_QPA_PLATFORM=offscreen timeout 300 "$(dirname "$SHIPGEN")/shipgen-designer" --mcp --mcp-folder "$WORK/plan/mcp" \
				< "$WORK/plan/mcp-in.jsonl" > "$WORK/plan/mcp-out.jsonl" 2> "$WORK/plan/mcp-err.txt"
	fi
	mcpids=$(grep -o '"id":[0-9]*,"jsonrpc"' "$WORK/plan/mcp-out.jsonl" 2>/dev/null | tr -dc '0-9\n' | tr '\n' ' ')
	if qgrep 'Added Engine Room 1 \[Engine Room\]' "$AIT" &&
			qgrep 'overlap Hall 1' "$AIT" &&
			qgrep 'Put a door between Hall 1 and outside on deck 1, on the aft edge' "$AIT" &&
			qgrep 'No wall of Crew Cabin 1 on its aft side is on the edge of the hull' "$AIT" &&
			qgrep 'Put a ladder from Hall 1 on deck 1 up to Upper Hall' "$AIT" &&
			qgrep 'Placed 1 helm station in Bridge 1' "$AIT" &&
			qgrep 'Placed 4 crew berths in Crew Cabin 1' "$AIT" &&
			qgrep 'Put a window 4 cells long in the fore wall of Bridge 1' "$AIT" &&
			qgrep 'No problems found' "$AIT" &&
			qgrep 'Errors (0)' "$WORK/plan/ai-build.txt" &&
			qgrep 'Maneuver DriveRocket Drive Module' "$WORK/plan/ai-rocket-stats.txt" &&
			qgrep -E '^  [0-9.,]+ x Rocket Drive Module$' "$WORK/plan/ai-rocket-stats.txt" &&
			qgrep '"maneuverDrive": *"rocket"' "$WORK/plan/ai-rocket-back.json" &&
			[ "$mcpids" = "1 2 3 4 5 6 7 8 9 10 11 " ] &&
			qgrep '"protocolVersion":"2025-06-18"' "$WORK/plan/mcp-out.jsonl" &&
			qgrep '"name":"connect_decks"' "$WORK/plan/mcp-out.jsonl" &&
			qgrep 'The engine accepted the blueprint' "$WORK/plan/mcp-out.jsonl" &&
			qgrep 'Undid the last change' "$WORK/plan/mcp-out.jsonl" &&
			qgrep 'Expected at Q120' "$WORK/plan/mcp-out.jsonl" &&
			[ -s "$WORK/plan/mcp/ai-mcp.SoH" ] &&
			qgrep 'only be read and written in the designs folder' "$WORK/plan/mcp-out.jsonl" &&
			[ ! -e "$WORK/plan/outside.json" ] &&
			qgrep '"mimeType":"image/png"' "$WORK/plan/mcp-out.jsonl" &&
			qgrep '"code":-32601' "$WORK/plan/mcp-out.jsonl"; then
		pass=$((pass+1))
		echo "  ok    AI plan tools, the designer's MCP server, and the rocket drive choice"
	else
		fail=$((fail+1))
		echo "  FAIL  AI plan tools or MCP server (reply order: $mcpids)"
		grep -v '^>' "$AIT" | head -30
		grep -E 'Errors|error' "$WORK/plan/ai-build.txt" | head -5
		cut -c1-300 "$WORK/plan/mcp-out.jsonl" | head -12
	fi
	# Apply a style (apply_style, stylepaint.h): the palette alone as before,
	# the whole hull, only what still has the base coat (a hand painted patch
	# stays), and a generated ship that is painted exactly as it was.
	SP="$WORK/plan/style"
	mkdir -p "$SP"
	"$SHIPGEN" plan-tool "$SP/raw.json" new_plan '{"kind":"building","name":"Style","sizeX":30,"sizeY":24,"decks":6,"cellFeet":5,"deckFeet":10}' --new > /dev/null 2>&1
	for d in 1 2 3 4 5 6; do
		"$SHIPGEN" plan-tool "$SP/raw.json" add_room "{\"type\":\"Hall\",\"label\":\"S$d\",\"deck\":$d,\"x\":4,\"y\":4,\"sizeX\":20,\"sizeY\":14}" > /dev/null 2>&1
		[ $d -gt 1 ] && "$SHIPGEN" plan-tool "$SP/raw.json" connect_decks "{\"lower\":\"S$((d-1))\",\"upper\":\"S$d\"}" > /dev/null 2>&1
	done
	"$SHIPGEN" plan-tool "$SP/raw.json" add_door '{"from":"S1","to":"outside","side":"starboard"}' > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$SP/raw.json" set_paint '{"name":"My blue","colour":"#2255cc"}' > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$SP/raw.json" paint_hull '{"paint":"My blue","deck":2,"toDeck":3,"x":4,"y":4,"sizeX":5,"sizeY":14}' > /dev/null 2>&1
	for m in palette all unpainted; do
		cp "$SP/raw.json" "$SP/$m.json"
		"$SHIPGEN" plan-tool "$SP/$m.json" apply_style "{\"style\":\"Cyberpunk_Neon-noir\",\"paint\":\"$m\"}" > "$SP/$m.txt" 2>&1
		"$SHIPGEN" plan-tool "$SP/$m.json" get_plan > "$SP/$m-plan.txt" 2>&1
	done
	"$SHIPGEN" plan-tool "$SP/raw.json" get_plan > "$SP/raw-plan.txt" 2>&1
	blue_raw="$(grep '"My blue"' "$SP/raw-plan.txt" | grep -o 'on [0-9]* hull' )"
	"$SHIPGEN" generate-plan "$SP/ship.json" --kind ship --style cruiser --seed 3 --tries 1 --builds 0 --no-turrets > /dev/null 2>&1
	shipsum="$(sha256sum "$SP/ship.json" | cut -d' ' -f1)"
	# (Changed only on purpose: the ship's paint is the one tried in the game.)
	if [ -n "$blue_raw" ] &&
			qgrep 'Applied the style Cyberpunk_Neon-noir (palette)' "$SP/palette.txt" &&
			! qgrep 'Painted ' "$SP/palette.txt" &&
			[ "$(grep '"My blue"' "$SP/palette-plan.txt" | grep -o 'on [0-9]* hull')" = "$blue_raw" ] &&
			qgrep '"Black plate".* on [0-9]* hull' "$SP/palette-plan.txt" &&
			qgrep 'Painted [0-9]* hull triangle(s):.*windows.*bands.*neon' "$SP/all.txt" &&
			qgrep '"My blue".* on 0 hull' "$SP/all-plan.txt" &&
			qgrep 'Painted [0-9]* hull triangle(s):' "$SP/unpainted.txt" &&
			[ "$(grep '"My blue"' "$SP/unpainted-plan.txt" | grep -o 'on [0-9]* hull')" = "$blue_raw" ] &&
			[ "$shipsum" = "8ab07092a5db3ccbc0cc12e8d7ed0b9f7fd12d9300a5b8539213ef73038e81e4" ]; then
		pass=$((pass+1))
		echo "  ok    apply_style: palette only, all, only the unpainted (hand paint kept), generated ship unchanged"
	else
		fail=$((fail+1))
		echo "  FAIL  apply_style (palette, all, unpainted, or the generated ship changed: $shipsum)"
		head -3 "$SP/palette.txt" "$SP/all.txt" "$SP/unpainted.txt"
		echo "blue before: $blue_raw"
	fi
	# The military bases: the same drawing as a weapons base, with a weapon
	# emitter drawn and a shield station placed by hand, and as a shield
	# base. Each gets its station, the weapons base a fire control station
	# with the emitter and a weapon bay (and battery), and the engine takes
	# them for their industry.
	python3 - "$WORK/plan/building.json" "$WORK/plan" <<'PY'
import json, sys
p = json.load(open(sys.argv[1]))
for k in p['building']['volumes']:
    p['building']['volumes'][k] = 0
w = json.loads(json.dumps(p))
w['name'] = w['building']['name'] = 'Drawn Weapons Base'
w['building']['industry'] = 'military weapons base'
w['emitters'] = [{"deck": 0, "x": p['width'] // 2, "y": p['depth'] // 2, "side": 0, "kind": "weapon"}]
w['stations'] = [{"deck": 0, "x": p['width'] / 2 + 0.5, "y": p['depth'] / 2 + 0.5, "yaw": 0, "type": "shield"}]
w['building']['volumes']['shields'] = 300
json.dump(w, open(sys.argv[2] + '/weapons-base.json', 'w'))
s = json.loads(json.dumps(p))
s['name'] = s['building']['name'] = 'Drawn Shield Base'
s['building']['industry'] = 'military shield base'
s['building']['volumes']['shields'] = 800
json.dump(s, open(sys.argv[2] + '/shield-base.json', 'w'))
PY
	"$SHIPGEN" build-plan "$WORK/plan/weapons-base.json" --out "$WORK/plan/weapons-base.SoH" > "$WORK/plan/weapons-base.txt" 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/shield-base.json" --out "$WORK/plan/shield-base.SoH" > "$WORK/plan/shield-base.txt" 2>&1
	"$SHIPGEN" parts "$WORK/plan/weapons-base.SoH" > "$WORK/plan/weapons-base-parts.txt" 2>&1
	"$SHIPGEN" parts "$WORK/plan/shield-base.SoH" > "$WORK/plan/shield-base-parts.txt" 2>&1
	if grep -q 'Errors (0)' "$WORK/plan/weapons-base.txt" && grep -q 'Errors (0)' "$WORK/plan/shield-base.txt" &&
			grep -q 'Weapon emit  : 1' "$WORK/plan/weapons-base.txt" &&
			grep -q '1 weapon bay(s)' "$WORK/plan/weapons-base.txt" &&
			[ "$(grep -c 'Fire Control Console' "$WORK/plan/weapons-base-parts.txt")" = 1 ] &&
			[ "$(grep -c 'Shield Console' "$WORK/plan/weapons-base-parts.txt")" = 1 ] &&
			grep -q 'Shield Console' "$WORK/plan/shield-base-parts.txt"; then
		pass=$((pass+1))
		echo "  ok    military weapons and shield bases: weapon bay, emitter, fire control and shield stations"
	else
		fail=$((fail+1))
		echo "  FAIL  military weapons and shield bases"
		grep -E 'Error|Warning|Weapon emit|weapon bay' "$WORK/plan/weapons-base.txt" "$WORK/plan/shield-base.txt" | head -10
	fi
	# A canopy over the cockpit and on over the hull ahead of it: the hull
	# over it is one window of the cockpit (this test hull has a few large
	# faces, so it is cut along the outline), nothing reaches out of the
	# hull, the helm sees out ahead and has glass overhead, and the plan
	# keeps the canopy when saved.
	python3 - "$WORK/plan/fighter-cockpit.json" "$WORK/plan/fighter-canopy.json" <<'PY'
import json, sys
p = json.load(open(sys.argv[1])); W, D = p['width'], p['depth']
def dec(s):
    o = []
    for part in s.split(','):
        if part:
            n, v = part.split('*'); o += [int(v)] * int(n)
    return o
st = p['stations'][0]; d = st['deck']; L = p['layers'][d]
r = dec(L['room']); h = dec(L['hull'])
cells = sorted({(i // 4) % W for i in range(len(r)) if r[i] == 0})
rows = sorted({(i // 4) // W for i in range(len(r)) if r[i] == 0})
sky = [{'deck': d, 'x': x, 'y': y, 'shape': 'canopy'} for x in cells for y in rows]
x = max(cells) + 1
if all(h[(y * W + x) * 4 + k] for y in rows for k in range(4)):
    sky += [{'deck': d, 'x': x, 'y': y, 'shape': 'canopy'} for y in rows]
p['skylights'] = sky
json.dump(p, open(sys.argv[2], 'w'))
PY
	# This box of a hull has no bubble: its cockpit is seen out of only with
	# the canopy open all round.
	cp "$WORK/plan/fighter-canopy.json" "$WORK/plan/fighter-closed.json"
	sed -i 's/"canopyInside": *"closed"/"canopyInside": "open"/' "$WORK/plan/fighter-canopy.json"
	"$SHIPGEN" build-plan "$WORK/plan/fighter-canopy.json" --out "$WORK/plan/fighter-canopy.SoH" > "$WORK/plan/fighter-canopy.txt" 2>&1
	"$SHIPGEN" audit "$WORK/plan/fighter-canopy.SoH" > "$WORK/plan/fighter-canopy.audit" 2>&1
	"$SHIPGEN" view-check "$WORK/plan/fighter-canopy.SoH" > "$WORK/plan/fighter-canopy.view" 2>&1; viewOk=$?
	"$SHIPGEN" plan-flip "$WORK/plan/fighter-canopy.json" "$WORK/plan/fighter-canopy-saved.json" --clockwise > /dev/null 2>&1
	if grep -q '^Canopies     : 1$' "$WORK/plan/fighter-canopy.txt" && grep -q 'Errors (0)' "$WORK/plan/fighter-canopy.txt" &&
			grep -q 'sees out ahead 100 %' "$WORK/plan/fighter-canopy.txt" &&
			grep -q '^Parts sticking out of the hull: none$' "$WORK/plan/fighter-canopy.audit" && [ "$viewOk" -eq 0 ] &&
			grep -qE '^  up: .*\(glass [1-9]' "$WORK/plan/fighter-canopy.view" &&
			[ "$(grep -o '"shape": *"canopy"' "$WORK/plan/fighter-canopy-saved.json" | wc -l)" -eq "$(grep -o '"shape": *"canopy"' "$WORK/plan/fighter-canopy.json" | wc -l)" ]; then
		pass=$((pass+1))
		echo "  ok    a fighter's canopy: one window, nothing out of the hull, the helm sees out"
	else
		fail=$((fail+1))
		echo "  FAIL  a fighter's canopy"
		grep -E 'Canop|sees out|reaches|Error|Warning' "$WORK/plan/fighter-canopy.txt"
		sed -n '/Parts sticking/,$p' "$WORK/plan/fighter-canopy.audit"
		cat "$WORK/plan/fighter-canopy.view"
	fi
	# Ceiling windows that follow the hull over a fighter's cockpit are built
	# as a canopy: their frame stood between the pilot and the nose.
	sed 's/"shape": *"canopy"/"shape": "hull"/g' "$WORK/plan/fighter-canopy.json" > "$WORK/plan/fighter-glass.json"
	if "$SHIPGEN" build-plan "$WORK/plan/fighter-glass.json" --out "$WORK/plan/fighter-glass.SoH" > "$WORK/plan/fighter-glass.txt" 2>&1 &&
			grep -q 'were built as a canopy' "$WORK/plan/fighter-glass.txt" && grep -q '^Canopies     : 1$' "$WORK/plan/fighter-glass.txt" &&
			grep -q 'sees out ahead 100 %' "$WORK/plan/fighter-glass.txt" && grep -q 'Errors (0)' "$WORK/plan/fighter-glass.txt"; then
		pass=$((pass+1))
		echo "  ok    a fighter's cockpit under hull glass gets a canopy, and the pilot sees out ahead"
	else
		fail=$((fail+1))
		echo "  FAIL  a fighter's cockpit under hull glass"
		grep -E 'Canop|canopy|sees out|Error' "$WORK/plan/fighter-glass.txt"
	fi
	# A closed cockpit (the default) keeps the room's walls up to just under
	# the pilot's eye, whose height the plan has, and lines the hull's inside.
	sed 's/"pilotEye": *[0-9.]*/"pilotEye": 1.2/' "$WORK/plan/fighter-closed.json" > "$WORK/plan/fighter-short.json"
	for f in fighter-closed fighter-short; do
		"$SHIPGEN" build-plan "$WORK/plan/$f.json" --out "$WORK/plan/$f.SoH" > "$WORK/plan/$f.txt" 2>&1
	done
	roomTop() { "$SHIPGEN" parts "$1" 2>&1 | grep '  Room  ' | head -1 | sed 's/.*\.\.//'; }
	topOpen=$(roomTop "$WORK/plan/fighter-canopy.SoH"); topShort=$(roomTop "$WORK/plan/fighter-short.SoH"); topClosed=$(roomTop "$WORK/plan/fighter-closed.SoH")
	if grep -q 'Errors (0)' "$WORK/plan/fighter-closed.txt" && grep -q 'Errors (0)' "$WORK/plan/fighter-short.txt" &&
			grep -q "Closed cockpit 'Cockpit': .*out to the hull ([1-9].*a bulkhead behind the seat ([1-9]" "$WORK/plan/fighter-closed.txt" &&
			! grep -q "Closed cockpit" "$WORK/plan/fighter-canopy.txt" &&
			grep -q '^Window lining: ' "$WORK/plan/fighter-closed.txt" && ! grep -q '^Window lining: ' "$WORK/plan/fighter-canopy.txt" &&
			awk "BEGIN { exit !($topOpen < $topShort && $topShort < $topClosed) }"; then
		pass=$((pass+1))
		echo "  ok    a closed cockpit keeps its walls up to the pilot's eye ($topOpen open, $topShort short, $topClosed usual)"
	else
		fail=$((fail+1))
		echo "  FAIL  a closed cockpit ($topOpen open, $topShort short, $topClosed usual)"
		grep -E 'Error|Window lining' "$WORK/plan/fighter-closed.txt" "$WORK/plan/fighter-short.txt"
	fi
	# Stations, berths and paths placed by hand (Crew step) are built where
	# they are, and the build adds only the rest; what the Build page leaves
	# out (all windows, one door, one station marked skip) is not built but
	# stays in the plan. With the automatic ones off, only those by hand.
	python3 - "$WORK/plan/example.json" "$WORK/plan/hand.json" "$WORK/plan/handonly.json" <<'PY'
import json, sys
plan = json.load(open(sys.argv[1]))
plan['stations'] = [{'deck': 1, 'x': 18.5, 'y': 8.5, 'yaw': 90, 'type': 'helm', 'seat': 'chair'},
                    {'deck': 1, 'x': 21, 'y': 8, 'yaw': 0, 'type': 'sensor', 'skip': True}]
plan['berths'] = [{'deck': 0, 'x': 14.5, 'y': 3.5, 'yaw': 0, 'kind': 'crew'}]
plan['paths'] = [{'deck': 1, 'from': [19, 4, 0], 'to': [25, 8, 1]}]
plan['buildLeaveOut'] = ['windows']
plan['doors'][0]['skip'] = True
json.dump(plan, open(sys.argv[2], 'w'))
plan['autoStations'] = plan['autoBerths'] = plan['autoPaths'] = False
json.dump(plan, open(sys.argv[3], 'w'))
PY
	"$SHIPGEN" build-plan "$WORK/plan/hand.json" --out "$WORK/plan/hand.SoH" > "$WORK/plan/hand.txt" 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/handonly.json" --out "$WORK/plan/handonly.SoH" > "$WORK/plan/handonly.txt" 2>&1
	"$SHIPGEN" plan-flip "$WORK/plan/hand.json" "$WORK/plan/hand-turned.json" --clockwise > /dev/null 2>&1
	if grep -q '^Stations     : 6 (1 placed by hand)$' "$WORK/plan/hand.txt" &&
			grep -q '^Berths       : 60 (1 placed by hand)$' "$WORK/plan/hand.txt" &&
			grep -q '^Hand paths   : 1$' "$WORK/plan/hand.txt" && grep -q '^Windows      : 0$' "$WORK/plan/hand.txt" &&
			grep -q '^Doors        : 2$' "$WORK/plan/hand.txt" && grep -q 'Errors (0)' "$WORK/plan/hand.txt" &&
			grep -q '^Stations     : 1 (1 placed by hand)$' "$WORK/plan/handonly.txt" &&
			grep -q '^Berths       : 1 (1 placed by hand)$' "$WORK/plan/handonly.txt" &&
			grep -q 'Errors (0)' "$WORK/plan/handonly.txt" &&
			python3 -c "import json,sys; p=json.load(open(sys.argv[1])); sys.exit(0 if len(p['stations'])==2 and len(p['windows'])==29 and p['buildLeaveOut']==['windows'] and p['doors'][0].get('skip') else 1)" "$WORK/plan/hand-turned.json"; then
		pass=$((pass+1))
		echo "  ok    stations, berths and paths placed by hand, and what the Build page leaves out"
	else
		fail=$((fail+1))
		echo "  FAIL  items placed by hand or left out of the build"
		grep -E '^(Doors|Windows|Stations|Berths|Hand|Errors)' "$WORK/plan/hand.txt" "$WORK/plan/handonly.txt"
	fi
	# A zero-G shaft over both decks (written with its old name, "Gravity
	# Well"): the two rooms and the structure between them are zero-G, and
	# the floor between them is opened.
	python3 - "$WORK/plan/example.json" "$WORK/plan/zerog.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1])); W = d['width']
def dec(s):
    out = []
    for p in s.split(','):
        if p:
            n, v = p.split('*'); out += [int(v)] * int(n)
    return out
def enc(a):
    o = []; i = 0
    while i < len(a):
        j = i
        while j < len(a) and a[j] == a[i]: j += 1
        o.append("%d*%d" % (j - i, a[i])); i = j
    return ','.join(o)
d['rooms'].append({'colour': '#40e0d0', 'label': 'Drop Shaft 1', 'type': 'Gravity Well'})
ri = len(d['rooms']) - 1
for L in d['layers']:
    r = dec(L['room']); h = dec(L['hull'])
    for cy in range(6, 9):
        for cx in range(20, 23):
            for k in range(4):
                i = (cy * W + cx) * 4 + k
                if h[i]: r[i] = ri
    L['room'] = enc(r)
d['ladders'] = []
json.dump(d, open(sys.argv[2], 'w'))
PY
	if "$SHIPGEN" build-plan "$WORK/plan/zerog.json" --out "$WORK/plan/zerog.SoH" > "$WORK/plan/zerog.txt" 2>&1 &&
			grep -q '^Zero-G joins : 1 (1 without a ladder)$' "$WORK/plan/zerog.txt" &&
			qgrep "Crew may not manage the zero-G shaft" "$WORK/plan/zerog.txt" &&
			[ "$("$SHIPGEN" parts "$WORK/plan/zerog.SoH" 2>&1 | grep -c 'Room Void .*Drop Shaft.*zero-G')" = 3 ]; then
		pass=$((pass+1))
		echo "  ok    zero-G shafts on two decks are one zero-G space, with a warning that crew may not climb it"
		check "the zero-G shaft plan" "$WORK/plan/zerog.SoH"
	else
		fail=$((fail+1))
		echo "  FAIL  zero-G shafts on two decks were not joined"
		grep -E '^(Zero-G|Rooms)' "$WORK/plan/zerog.txt"
	fi
	# A ladder placed by hand in the shaft: the crew's way up instead of the
	# invisible one, its void zero-G as well, and no warning.
	sed 's/"ladders": \[\]/"ladders": [{"deck": 0, "x": 21, "y": 7}]/' "$WORK/plan/zerog.json" > "$WORK/plan/zerog-ladder.json"
	"$SHIPGEN" build-plan "$WORK/plan/zerog-ladder.json" --out "$WORK/plan/zerog-ladder.SoH" > "$WORK/plan/zerog-ladder.txt" 2>&1
	"$SHIPGEN" parts "$WORK/plan/zerog-ladder.SoH" > "$WORK/plan/zerog-ladder-parts.txt" 2>&1
	if grep -q '^Zero-G joins : 1$' "$WORK/plan/zerog-ladder.txt" && ! grep -q 'Crew may not' "$WORK/plan/zerog-ladder.txt" &&
			[ "$(grep -c 'Ladder Path' "$WORK/plan/zerog-ladder-parts.txt")" = 1 ] &&
			qgrep 'Room Void  \[Ladder .*zero-G' "$WORK/plan/zerog-ladder-parts.txt"; then
		pass=$((pass+1))
		echo "  ok    a ladder placed in a zero-G shaft replaces the invisible one and has no gravity"
		check "the zero-G shaft with a ladder" "$WORK/plan/zerog-ladder.SoH"
	else
		fail=$((fail+1))
		echo "  FAIL  a ladder placed in a zero-G shaft is wrong"
		grep -E '^(Zero-G|Ladders)|Crew may' "$WORK/plan/zerog-ladder.txt"; grep 'Ladder' "$WORK/plan/zerog-ladder-parts.txt"
	fi

	# An L-shaped "Open to Deck Below" room over a room on the deck below: the
	# two are joined by a void with gravity. A second one has nothing under it
	# and is told so.
	python3 - "$WORK/plan/example.json" "$WORK/plan/open.json" "$WORK/plan/open-none.json" <<'PY'
import json, sys
def dec(s):
    out = []
    for p in s.split(','):
        if p:
            n, v = p.split('*'); out += [int(v)] * int(n)
    return out
def enc(a):
    o = []; i = 0
    while i < len(a):
        j = i
        while j < len(a) and a[j] == a[i]: j += 1
        o.append("%d*%d" % (j - i, a[i])); i = j
    return ','.join(o)
def make(out, lowerToo, x0):
    d = json.load(open(sys.argv[1])); W = d['width']
    d['rooms'].append({'colour': '#c080ff', 'label': 'Atrium', 'type': 'Open to Deck Below'})
    up = len(d['rooms']) - 1
    if lowerToo:
        d['rooms'].append({'colour': '#40c0a0', 'label': 'Atrium Floor', 'type': 'Lounge'})
    lo = len(d['rooms']) - 1
    cells = [(x, y) for y in range(6, 9) for x in range(x0, x0 + 4)] + [(x, y) for y in range(9, 11) for x in range(x0, x0 + 2)]
    for di, L in enumerate(d['layers']):
        if di == 0 and not lowerToo:
            continue
        r = dec(L['room']); h = dec(L['hull'])
        for cx, cy in cells:
            for k in range(4):
                i = (cy * W + cx) * 4 + k
                if h[i]: r[i] = lo if di == 0 else up
        L['room'] = enc(r)
    d['ladders'] = []
    json.dump(d, open(out, 'w'))
make(sys.argv[2], True, 20)
make(sys.argv[3], False, 26)
PY
	if "$SHIPGEN" build-plan "$WORK/plan/open.json" --out "$WORK/plan/open.SoH" > "$WORK/plan/open.txt" 2>&1 &&
			grep -q '^Open to below: 1$' "$WORK/plan/open.txt" &&
			[ "$("$SHIPGEN" parts "$WORK/plan/open.SoH" 2>&1 | grep -c 'Room Void .*Atrium Floor to Atrium')" = 1 ] &&
			[ "$("$SHIPGEN" parts "$WORK/plan/open.SoH" 2>&1 | grep -c 'Room Void .*Atrium.*zero-G')" = 0 ]; then
		pass=$((pass+1))
		echo "  ok    an open-to-below room joins the room under it, with gravity"
		check "the open-to-below plan" "$WORK/plan/open.SoH"
	else
		fail=$((fail+1))
		echo "  FAIL  an open-to-below room was not joined to the room under it"
		grep -E '^(Open|Rooms)' "$WORK/plan/open.txt"
	fi
	if "$SHIPGEN" build-plan "$WORK/plan/open-none.json" --out "$WORK/plan/open-none.SoH" > "$WORK/plan/open-none.txt" 2>&1 &&
			grep -q "has no room under it" "$WORK/plan/open-none.txt" &&
			grep -q '^Open to below: 0$' "$WORK/plan/open-none.txt"; then
		pass=$((pass+1))
		echo "  ok    an open-to-below room with nothing under it keeps its floor and says so"
	else
		fail=$((fail+1))
		echo "  FAIL  an open-to-below room with nothing under it was not reported"
		grep -E '^(Open|Warn)|under it' "$WORK/plan/open-none.txt"
	fi

	# A shaft's walls stay whole where it opens into the deck above, and the
	# crew can walk the whole ship.
	gapLine="$("$SHIPGEN" parts "$WORK/plan/zerog.SoH" 2>&1 | grep 'Room Void .*Drop Shaft.* to ' | head -1)"
	wallsOk="$(python3 - "$SHIPGEN" "$WORK/plan/zerog.SoH" "$gapLine" <<'PY'
import re, subprocess, sys
m = re.search(r'x (-?[\d.]+)\.\.(-?[\d.]+)\s+y (-?[\d.]+)\.\.(-?[\d.]+)\s+z (-?[\d.]+)\.\.(-?[\d.]+)', sys.argv[3])
x0, x1, y0, y1, z0, z1 = map(float, m.groups())
ok = True
for z in (z0 + .5, z1 - .5):
    for d, half in (((1, 0, 0), (x1 - x0) / 2), ((-1, 0, 0), (x1 - x0) / 2), ((0, 1, 0), (y1 - y0) / 2), ((0, -1, 0), (y1 - y0) / 2)):
        r = subprocess.run([sys.argv[1], 'sight', sys.argv[2], str((x0 + x1) / 2 + .013), str((y0 + y1) / 2 + .017), str(z)] + [str(v) for v in d],
                           capture_output=True, text=True).stdout.strip()
        if not r.endswith(']') or float(r.split()[0]) > half + .5:
            ok = False
print('yes' if ok else 'no')
PY
)"
	if [ "$wallsOk" = yes ] && ! grep -q 'cannot walk between' "$WORK/plan/open.txt" "$WORK/plan/build.txt"; then
		pass=$((pass+1))
		echo "  ok    a shaft's walls are whole where it joins the deck above; the crew can walk the ship"
	else
		fail=$((fail+1))
		echo "  FAIL  a hole in a shaft's wall ($wallsOk), or rooms the crew cannot walk to"
		echo "$gapLine"; grep -h 'cannot walk' "$WORK/plan/open.txt" "$WORK/plan/build.txt"
	fi

	# Door rows: named from either cell, neighbours still join; a row number
	# keeps them apart. Textures per room and door. A zigzag wall's windows are
	# one flat pane with a clear view, or one per tooth when asked.
	python3 - "$WORK/plan/example.json" "$WORK/plan" <<'PY'
import json, sys
def dec(s):
    out = []
    for p in s.split(','):
        if p:
            n, v = p.split('*'); out += [int(v)] * int(n)
    return out
def enc(a):
    out, i = [], 0
    while i < len(a):
        j = i
        while j < len(a) and a[j] == a[i]:
            j += 1
        out.append('%d*%d' % (j - i, a[i]))
        i = j
    return ','.join(out)
d = json.load(open(sys.argv[1])); W = d['width']; D = d['depth']; out = sys.argv[2]
rooms = [dec(L['room']) for L in d['layers']]
cell = lambda L, x, y: [rooms[L][(y * W + x) * 4 + k] for k in range(4)]
def find(n):
    for L in range(len(rooms)):
        for x in range(W - 1):
            for y in range(D - n):
                here = [cell(L, x, y + i) for i in range(n)]
                if len({r for c in here for r in c}) == 1 and here[0][0] >= 0 and all(max(cell(L, x + 1, y + i)) < 0 for i in range(n)):
                    return L, x, y
    raise SystemExit('no wall')
L, x, y = find(2)
base = list(d['doors'])
d['doors'] = base + [{'deck': L, 'x': x, 'y': y, 'side': 1}, {'deck': L, 'x': x + 1, 'y': y + 1, 'side': 3}]
json.dump(d, open(out + '/row.json', 'w'))
d['doors'] = base + [{'deck': L, 'x': x, 'y': y, 'side': 1, 'row': 1}, {'deck': L, 'x': x + 1, 'y': y + 1, 'side': 3, 'row': 2}]
json.dump(d, open(out + '/apart.json', 'w'))
d['doors'] = base + [{'deck': L, 'x': x, 'y': y, 'side': 1, 'texture': 111}]
d['rooms'][0].update({'wallTexture': 33, 'floorTexture': 58, 'ceilingTexture': 53})
json.dump(d, open(out + '/textures.json', 'w'))
d = json.load(open(sys.argv[1]))
# The port wall of the example's bridge, close to the hull, teeth cut in it.
L, y = 1, 13
for x in (21, 23):
    rooms[L][(y * W + x) * 4 + 2] = -1
d['layers'][L]['room'] = enc(rooms[L])
d['windows'] = [q for q in d['windows'] if not (q['deck'] == L and q['y'] == y and 20 <= q['x'] <= 23)]
for x in (20, 22):
    d['windows'] += [{'deck': L, 'x': x, 'y': y, 'side': 2}]
for x in (21, 23):
    d['windows'] += [{'deck': L, 'x': x, 'y': y, 'side': 1, 'edge': 1}, {'deck': L, 'x': x, 'y': y, 'side': 3, 'edge': 2}]
d['joinWindows'] = True
json.dump(d, open(out + '/zigzag.json', 'w'))
d['flatWindows'] = False
json.dump(d, open(out + '/zigzag-teeth.json', 'w'))
PY
	"$SHIPGEN" build-plan "$WORK/plan/example.json" --out "$WORK/plan/ex.SoH" > "$WORK/plan/ex.txt" 2>&1
	baseDoors="$(sed -n 's/^Doors *: //p' "$WORK/plan/ex.txt")"
	for name in row apart textures zigzag zigzag-teeth; do
		"$SHIPGEN" build-plan "$WORK/plan/$name.json" --out "$WORK/plan/$name.SoH" > "$WORK/plan/$name.txt" 2>&1
	done
	if [ "$(sed -n 's/^Doors *: //p' "$WORK/plan/row.txt")" = "$((baseDoors + 1))" ] &&
			[ "$(sed -n 's/^Doors *: //p' "$WORK/plan/apart.txt")" = "$((baseDoors + 2))" ]; then
		pass=$((pass+1))
		echo "  ok    neighbouring doors are one door from whichever cell they are named; a row number keeps them apart"
	else
		fail=$((fail+1))
		echo "  FAIL  door rows: $baseDoors, then $(grep '^Doors' "$WORK/plan/row.txt"), $(grep '^Doors' "$WORK/plan/apart.txt")"
	fi
	texFaces="$("$SHIPGEN" faces "$WORK/plan/textures.SoH" 2>&1)"
	if echo "$texFaces" | qgrep 'library texture 33' && echo "$texFaces" | qgrep 'library texture 58' &&
			echo "$texFaces" | qgrep 'library texture 111'; then
		pass=$((pass+1))
		echo "  ok    rooms and doors can have textures of their own from the game's library"
	else
		fail=$((fail+1))
		echo "  FAIL  room and door textures"
		echo "$texFaces" | grep 'library texture' | head -20
	fi
	# What a room is for, as the game reads it (its hold access), and the
	# stations a room asks for: a sick bay its medic, a transporter room its
	# transporter and pads, at least 0.5 m apart.
	python3 - "$WORK/plan/example.json" "$WORK/plan/uses.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
for r in d['rooms']:
    if r['type'] == 'Hall':
        r['type'], r['label'] = 'Transporter Room', 'Transporter 1'
    elif r['type'] == 'Crew Quarters':
        r['type'], r['label'] = 'Sick Bay', 'Sick Bay 1'
        r['access'] = ['officers', 'crew']
json.dump(d, open(sys.argv[2], 'w'))
PY
	"$SHIPGEN" build-plan "$WORK/plan/uses.json" --out "$WORK/plan/uses.SoH" > "$WORK/plan/uses.txt" 2>&1
	"$SHIPGEN" parts "$WORK/plan/uses.SoH" > "$WORK/plan/uses.parts" 2>&1
	padsOk="$(python3 - "$WORK/plan/uses.parts" <<'PY'
import math, re, sys
text = open(sys.argv[1]).read()
m = re.search(r'Transporter Console .*pads((?: \([-\d.]+, [-\d.]+, [-\d.]+\))+)', text)
pads = [tuple(map(float, p)) for p in re.findall(r'\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)', m.group(1))] if m else []
apart = all(math.hypot(a[0] - b[0], a[1] - b[1]) >= 4.6 for i, a in enumerate(pads) for b in pads[i + 1:])
print('yes' if len(pads) >= 2 and apart and text.count('Mesh  [Transporter 1]') >= len(pads) else 'no')
PY
)"
	if grep -qE 'Room Void  \[Sick Bay 1\]  hold access: pharmacy  only officers, crew' "$WORK/plan/uses.parts" &&
			! grep -E 'Room Void  \[Engine Room 1\]' "$WORK/plan/uses.parts" | qgrep 'only' &&
			grep -qE 'Room Void  \[Engine Room 1\]  hold access: fuel coupling' "$WORK/plan/uses.parts" &&
			grep -qE 'Room Void  \[Bridge 1\]  hold access: hold' "$WORK/plan/uses.parts" &&
			grep -q 'No room is a hold, so the cargo' "$WORK/plan/uses.txt" &&
			grep -q 'Medic Console' "$WORK/plan/uses.parts" && [ "$padsOk" = yes ] &&
			grep -q '^Errors (0):' "$WORK/plan/uses.txt"; then
		pass=$((pass+1))
		echo "  ok    rooms are what their type says in the game (with no hold, the rooms of no use load the cargo; who may enter); a sick bay gets its medic, a transporter room its pads"
	else
		fail=$((fail+1))
		echo "  FAIL  room uses, the medic or the transporter pads ($padsOk)"
		grep -E 'hold access|Medic|Transporter Console' "$WORK/plan/uses.parts" | head -6
	fi
	# The game's animated surfaces: a paint's effect, and the pads' own, get
	# effect texture coordinates (the game showed one corner pixel of the
	# picture without them), and `shipgen effects` says which the game runs
	# on the design: the power plant's, but not a weapon's that no fire
	# control station picks.
	python3 - "$WORK/plan/example.json" "$WORK/plan/fx.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
d['palette'][0]['effect'] = 7     # Power Plant
d['palette'][1]['effect'] = 22    # Weapon 3
json.dump(d, open(sys.argv[2], 'w'))
PY
	"$SHIPGEN" build-plan "$WORK/plan/fx.json" --out "$WORK/plan/fx.SoH" > "$WORK/plan/fx.txt" 2>&1
	fxList=$("$SHIPGEN" effects "$WORK/plan/fx.SoH" 2>&1)
	fxFaces=$("$SHIPGEN" faces "$WORK/plan/fx.SoH" --where 2>&1)
	padList=$("$SHIPGEN" effects "$WORK/plan/uses.SoH" 2>&1)
	padFaces=$("$SHIPGEN" faces "$WORK/plan/uses.SoH" --where 2>&1)
	if grep -q '^Errors (0):' "$WORK/plan/fx.txt" &&
			echo "$fxList" | qgrep -E 'Power Plant +[0-9]+ faces  runs' &&
			echo "$fxList" | qgrep -E 'Weapon 3 +[0-9]+ faces  never: no fire control station picks effect 3' &&
			echo "$fxFaces" | grep 'effect Power Plant' | qgrep 'effect at s -' &&
			! echo "$fxFaces" | grep 'effect Power Plant' | qgrep 'effect at s 0.00..0.00 t 0.00..0.00' &&
			echo "$padList" | qgrep -E 'Transporter Pad 1 +[0-9]+ faces  runs' &&
			echo "$padFaces" | grep 'effect Transporter Pad 1' | qgrep 'effect at s 0.00..1.00 t 0.00..1.00'; then
		pass=$((pass+1))
		echo "  ok    surface effects get their picture laid on the faces, and the game's conditions for running them are known"
	else
		fail=$((fail+1))
		echo "  FAIL  surface effects"
		echo "$fxList"
		echo "$padList"
		echo "$fxFaces" | grep 'effect at' | head -4
		echo "$padFaces" | grep 'effect at' | head -2
	fi
	# A weapon bay per weapon emitter: its own fire control station running
	# its own module, the emitter on it; kept through the designer.
	python3 - "$WORK/plan/example.json" "$WORK/plan/bays.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
d['leaveOut'] = [x for x in d.get('leaveOut', []) if x != 'firecontrol']
d['emitters'] = [e for e in d.get('emitters', []) if e.get('kind') != 'weapon'] + [
    {'deck': 0, 'x': 30, 'y': 8, 'side': 1, 'kind': 'weapon', 'module': 261},
    {'deck': 0, 'x': 30, 'y': 7, 'side': 1, 'kind': 'weapon', 'module': 254}]
json.dump(d, open(sys.argv[2], 'w'))
PY
	"$SHIPGEN" build-plan "$WORK/plan/bays.json" --out "$WORK/plan/bays.SoH" > "$WORK/plan/bays.txt" 2>&1
	"$SHIPGEN" parts "$WORK/plan/bays.SoH" > "$WORK/plan/bays.parts" 2>&1
	if grep -q 'Fire Control .*module .*261' "$WORK/plan/bays.parts" && grep -q 'Fire Control .*module .*254' "$WORK/plan/bays.parts" &&
			grep -q '^Weapon emit  : 2$' "$WORK/plan/bays.txt" && grep -q '^Errors (0):' "$WORK/plan/bays.txt" &&
			QT_QPA_PLATFORM=offscreen "$(dirname "$SHIPGEN")/shipgen-designer" --open "$WORK/plan/bays.json" --export "$WORK/plan/bays-kept.SoH" > /dev/null 2>&1 &&
			cmp -s "$WORK/plan/bays-kept.SoH" "$WORK/plan/bays.SoH"; then
		pass=$((pass+1))
		echo "  ok    each weapon emitter is a weapon bay with its own fire control station and module"
	else
		fail=$((fail+1))
		echo "  FAIL  weapon bays per emitter"
		grep -E 'Fire Control' "$WORK/plan/bays.parts"; grep -E 'Weapon emit|Errors' "$WORK/plan/bays.txt"
	fi
	# Weapon bays by number (0.3.9): two fire control stations placed by
	# hand, bays 1 and 2, and two emitters, crosswise; each emitter goes to
	# the station of its bay, which keeps its own bay type. A station taken
	# away leaves its emitter firing for none.
	python3 - "$WORK/plan/example.json" "$WORK/plan/baynum.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
d['leaveOut'] = [x for x in d.get('leaveOut', []) if x != 'firecontrol']
d['emitters'] = [e for e in d.get('emitters', []) if e.get('kind') != 'weapon'] + [
    {'deck': 0, 'x': 30, 'y': 8, 'side': 1, 'kind': 'weapon'},
    {'deck': 0, 'x': 30, 'y': 7, 'side': 1, 'kind': 'weapon'}]
json.dump(d, open(sys.argv[2], 'w'))
PY
	"$SHIPGEN" plan-tool "$WORK/plan/baynum.json" add_station '{"type": "firecontrol", "room": "Engine Room 1", "count": 2, "module": 261}' > "$WORK/plan/baynum-st.txt" 2>&1
	python3 - "$WORK/plan/baynum.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
fc = [s for s in d['stations'] if s['type'] == 'firecontrol']
fc[1]['module'] = 254
# Crosswise: the emitter at 30,8 fires for bay 2, the one at 30,7 for bay 1.
w = [e for e in d['emitters'] if e.get('kind') == 'weapon']
w[0]['bay'] = 2
w[1]['bay'] = 1
json.dump(d, open(sys.argv[1], 'w'))
PY
	"$SHIPGEN" build-plan "$WORK/plan/baynum.json" --out "$WORK/plan/baynum.SoH" > "$WORK/plan/baynum.txt" 2>&1
	"$SHIPGEN" parts "$WORK/plan/baynum.SoH" > "$WORK/plan/baynum.parts" 2>&1
	# The emitter of bay 2 (cell 30,8) is on the port side of the middle,
	# bay 1's (30,7) on the starboard side: port is the game's -X. Bay 2's
	# station runs module 254. Without the bays, the first station would get
	# the first emitter.
	b1=$(grep 'Fire Control.*module .*261' "$WORK/plan/baynum.parts" | sed -n 's/.*fires from \([-0-9.]*\) .*/\1/p' | head -1)
	b2=$(grep 'Fire Control.*module .*254' "$WORK/plan/baynum.parts" | sed -n 's/.*fires from \([-0-9.]*\) .*/\1/p' | head -1)
	cp "$WORK/plan/baynum.json" "$WORK/plan/baynum-gone.json"
	"$SHIPGEN" plan-tool "$WORK/plan/baynum-gone.json" remove_items '{"what": "stations"}' > /dev/null 2>&1
	if grep -q 'weapon bay 1' "$WORK/plan/baynum-st.txt" && grep -q 'weapon bay 2' "$WORK/plan/baynum-st.txt" &&
			grep -q '^Weapon emit  : 2$' "$WORK/plan/baynum.txt" && grep -q '^Errors (0):' "$WORK/plan/baynum.txt" &&
			[ -n "$b1" ] && [ -n "$b2" ] && awk -v a="$b2" -v b="$b1" 'BEGIN{ exit (a < b) ? 0 : 1 }' &&
			! grep -q '"bay"' "$WORK/plan/baynum-gone.json"; then
		pass=$((pass+1))
		echo "  ok    a weapon emitter fires for the fire control station of its bay number"
	else
		fail=$((fail+1))
		echo "  FAIL  weapon bay numbers"
		cat "$WORK/plan/baynum-st.txt"; grep -E 'Fire Control' "$WORK/plan/baynum.parts"; grep -E 'Weapon emit|Errors' "$WORK/plan/baynum.txt"
	fi
	# Volumes for each weapon bay and FTL drive (0.4.1): weapon bay 1 its own
	# 500 m3, bay 2 the 300 m3 for each; an engineer placed by hand with
	# 1000 m3 for its FTL drive. Kept in the plan, in the blueprint as set.
	cp "$WORK/plan/baynum.json" "$WORK/plan/modvol.json"
	"$SHIPGEN" plan-tool "$WORK/plan/modvol.json" add_station '{"type": "engineer", "room": "Engine Room 1", "volume": 1000}' > /dev/null 2>&1
	python3 - "$WORK/plan/modvol.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
[s for s in d['stations'] if s['type'] == 'firecontrol'][0]['volume'] = 500
d.setdefault('handModules', {})['weaponBay'] = 300
json.dump(d, open(sys.argv[1], 'w'))
PY
	"$SHIPGEN" build-plan "$WORK/plan/modvol.json" --out "$WORK/plan/modvol.SoH" > "$WORK/plan/modvol.txt" 2>&1
	"$SHIPGEN" stats "$WORK/plan/modvol.SoH" > "$WORK/plan/modvol.stats" 2>&1
	if grep -q '^Errors (0):' "$WORK/plan/modvol.txt" &&
			grep -qE 'Bay [0-9]+, 500m' "$WORK/plan/modvol.stats" && grep -qE 'Bay [0-9]+, 300m' "$WORK/plan/modvol.stats" &&
			grep -qE '^1[.,]?000m.*FTL Drive' "$WORK/plan/modvol.stats" &&
			python3 -c "import json,sys; d=json.load(open(sys.argv[1])); sys.exit(0 if sorted(s.get('volume',0) for s in d['stations'] if s['type'] in ('firecontrol','engineer')) == [0, 500, 1000] else 1)" "$WORK/plan/modvol.json"; then
		pass=$((pass+1))
		echo "  ok    each weapon bay and FTL drive takes the volume set for it, or the one for each"
	else
		fail=$((fail+1))
		echo "  FAIL  volumes for each weapon bay and FTL drive"
		grep -E 'Bay |FTL Drive' "$WORK/plan/modvol.stats"; grep -E 'Errors|volume' "$WORK/plan/modvol.txt"
	fi
	# Openings with no door, shields, shield doors and screens (the user,
	# 2026-12-13): a 3-cell opening between two rooms, a shield door, a shield
	# in the hull door and every window a screen. Kept in the plan;
	# built with no errors, the doors taken away where there is none, the
	# panes added, and the hull whole behind the screens (no window parts).
	python3 - "$WORK/plan/example.json" "$WORK/plan/shield.json" <<'PY'
import json, sys
p = json.load(open(sys.argv[1]))
d = p['doors']
d[0]['kind'] = 'open'; d[0]['row'] = 1
for y in (6, 8):
    d.append({'deck': 0, 'side': 1, 'x': 7, 'y': y, 'kind': 'open', 'row': 1})
d[1]['kind'] = 'shieldDoor'
d[2]['kind'] = 'shield'
for w in p['windows']:
    w['style'] = 'screen'
p['labels'] = [{'deck': 0, 'x': 6, 'y': 7, 'text': 'TEST: OPENING|walk through'}]
json.dump(p, open(sys.argv[2], 'w'))
PY
	"$SHIPGEN" plan-tool "$WORK/plan/shield.json" add_label '{"text": "TEST: SCREENS", "room": "Bridge 1"}' > /dev/null 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/shield.json" --out "$WORK/plan/shield.SoH" > "$WORK/plan/shield.txt" 2>&1
	"$SHIPGEN" inspect "$WORK/plan/shield.SoH" > "$WORK/plan/shield.parts" 2>&1
	"$SHIPGEN" parts "$WORK/plan/shield.SoH" > "$WORK/plan/shield.list" 2>&1
	# The shield's pane covers its doorway in the wall and no more (the
	# door's empty open state once stretched it to the ship's origin: the
	# user's Morrigan, 2026-12-14): flat across the wall, a door wide and high.
	if grep -q '^Errors (0):' "$WORK/plan/shield.txt" &&
			python3 -c "
import re, sys
r = [l for l in open(sys.argv[1]) if 'Decal' in l and '[Shield]' in l]
b = [tuple(map(float, re.search(k + r' (-?[0-9.]+)\.\.(-?[0-9.]+)', r[0]).groups())) for k in 'xyz'] if len(r) == 1 else []
s = sorted(hi - lo for lo, hi in b)
sys.exit(0 if b and s[0] < .01 and s[1] <= 12 and s[2] <= 12 else 1)" "$WORK/plan/shield.list" &&
			grep -qE '^Openings *: 2 \(1 with a shield\), shield doors 1' "$WORK/plan/shield.txt" &&
			grep -qE '^Screens *: [1-9]' "$WORK/plan/shield.txt" && grep -q ' 2 sign(s) of the plan.s own' "$WORK/plan/shield.txt" &&
			grep -qE '^  Automatic Door: 1 ' "$WORK/plan/shield.parts" && ! grep -qE '^  Window: ' "$WORK/plan/shield.parts" &&
			python3 -c "import json,sys; d=json.load(open(sys.argv[1])); sys.exit(0 if sorted(x.get('kind','') for x in d['doors']) == ['open']*3 + ['shield', 'shieldDoor'] and any(w.get('style') == 'screen' for w in d['windows']) else 1)" "$WORK/plan/shield.json"; then
		pass=$((pass+1))
		echo "  ok    openings with no door, shields, shield doors and screens; signs of the plan's own"
	else
		fail=$((fail+1))
		echo "  FAIL  openings, shields, shield doors and screens"
		grep -E 'Errors|Warning|Openings|Screens' "$WORK/plan/shield.txt"; grep -E '^  (Automatic Door|Door|Window):' "$WORK/plan/shield.parts"; grep 'Shield\]' "$WORK/plan/shield.list"
	fi
	# Building pieces (#24): domes, spires, crystals, columns, arches, roofs,
	# a vault and a strip, all hull parts; saved and loaded in the plan; the
	# build says so and keeps them inside the face budget.
	PC="$WORK/plan/pieces.json"
	"$SHIPGEN" plan-tool "$PC" new_plan '{"kind":"building","sizeX":40,"sizeY":30,"decks":2,"cellFeet":5,"deckFeet":10}' --new > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$PC" add_room '{"type":"Hall","label":"Hall","deck":1,"x":4,"y":18,"sizeX":12,"sizeY":8}' > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$PC" add_door '{"from":"Hall","to":"outside","side":"starboard"}' > /dev/null 2>&1
	for piece in '{"kind":"dome","deck":1,"x":8,"y":8,"size":4,"style":"lattice"}' \
			'{"kind":"spire","deck":1,"x":20,"y":6}' '{"kind":"crystal","deck":1,"x":26,"y":8,"shape":"floating"}' \
			'{"kind":"colonnade","deck":1,"x":4,"y":14,"x2":16,"y2":14}' '{"kind":"arch","deck":1,"x":20,"y":14,"x2":24,"y2":14,"style":"pointed"}' \
			'{"kind":"roof","deck":2,"x":4,"y":18,"x2":16,"y2":26,"shape":"mansard"}' '{"kind":"frame","deck":1,"x":26,"y":16,"x2":38,"y2":26}' \
			'{"kind":"strip","deck":1,"x":4,"y":2,"x2":30,"y2":2}'; do
		"$SHIPGEN" plan-tool "$PC" add_piece "$piece" >> "$WORK/plan/pieces-add.txt" 2>&1
	done
	"$SHIPGEN" plan-tool "$PC" add_piece '{"kind":"arch","deck":1,"x":2,"y":2,"x2":2,"y2":2}' > "$WORK/plan/pieces-bad.txt" 2>&1
	"$SHIPGEN" build-plan "$PC" --out "$WORK/plan/pieces.SoH" > "$WORK/plan/pieces.txt" 2>&1
	"$SHIPGEN" facing-check "$WORK/plan/pieces.SoH" > "$WORK/plan/pieces.facing" 2>&1
	if grep -q '^Errors (0):' "$WORK/plan/pieces.txt" && grep -qE '^Pieces *: 8 ' "$WORK/plan/pieces.txt" &&
			grep -q 'Building pieces (experimental): .*1 dome' "$WORK/plan/pieces.txt" && grep -q 'needs a line' "$WORK/plan/pieces-bad.txt" &&
			[ "$(grep -c 'signed volume.*(negative' "$WORK/plan/pieces.facing")" -ge 9 ] && ! grep -q 'signed volume.*(positive' "$WORK/plan/pieces.facing" &&
			! grep -qE 'wound the wrong way [1-9]' "$WORK/plan/pieces.facing" &&
			python3 -c "import json,sys; d=json.load(open(sys.argv[1])); sys.exit(0 if sorted(x['kind'] for x in d['pieces']) == ['arch','colonnade','crystal','dome','frame','roof','spire','strip'] and d['pieces'][0]['style'] == 'lattice' else 1)" "$WORK/plan/pieces.json"; then
		pass=$((pass+1))
		echo "  ok    building pieces: domes, spires, crystals, colonnades, arches, roofs, vaults and strips as hull parts"
	else
		fail=$((fail+1))
		echo "  FAIL  building pieces"
		grep -E 'Errors|Warning|Pieces|piece' "$WORK/plan/pieces.txt"; cat "$WORK/plan/pieces-bad.txt"
		grep -E 'positive|wrong way [1-9]' "$WORK/plan/pieces.facing" | head -5
	fi
	# The parts (#11, #12; pieceparts.h): every kind and shape is a hull part
	# wound the game's way, keeps its lift, lean, base and second paint in the
	# plan, and stands on a roof or at a deck's level.
	PP="$WORK/plan/parts.json"
	"$SHIPGEN" plan-tool "$PP" new_plan '{"kind":"ship","sizeX":60,"sizeY":40,"decks":1}' --new > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$PP" draw_hull '{"deck":1,"x":2,"y":2,"sizeX":56,"sizeY":36}' > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$PP" add_piece '{"kind":"fin","deck":1,"x":20,"y":30,"x2":12,"y2":30,"height":30,"size":3,"lean":-90,"lift":5,"base":"deck","trim":0,"style":"tipped"}' > "$WORK/plan/parts-add.txt" 2>&1
	"$SHIPGEN" plan-tool "$PP" add_piece '{"kind":"turret","deck":1,"x":5,"y":5,"base":"nowhere"}' > "$WORK/plan/parts-bad.txt" 2>&1
	python3 - "$PP" <<'PARTS'
import json, sys
p = json.load(open(sys.argv[1]))
kinds = {"engine": "pod nozzle block warp", "turret": "single twin triple pdc missile", "fin": "", "vane": "swept square",
	"block": "plain wedge stepped bridge", "mast": "mast dish radome array", "detail": "machinery plates vents",
	"stack": "chimney cooling silo tank drum reactor dome needle ogive", "rotor": "", "panel": "", "tube": "pipe barrel truss",
	"hoop": "round flat", "flank": "ribs plates trench windows cornice", "merlons": "square swallow"}
i = 0
for kind, shapes in kinds.items():
	for shape in shapes.split() or [""]:
		x, y = 5 + i % 9 * 6, 5 + i // 9 * 7
		o = {"deck": 0, "kind": kind, "x": x, "y": y, "base": "roof", "size": 1, "lift": .5}
		if shape:
			o["shape"] = shape
		if kind not in ("turret", "mast", "stack", "rotor", "panel", "hoop"):
			o.update(x2=x + 3, y2=y if kind in ("engine", "fin", "vane", "tube", "flank", "merlons") else y + 2)
		p["pieces"].append(o)
		i += 1
p["maxFaces"] = 60000
json.dump(p, open(sys.argv[1], "w"))
PARTS
	"$SHIPGEN" build-plan "$PP" --out "$WORK/plan/parts.SoH" > "$WORK/plan/parts.txt" 2>&1
	"$SHIPGEN" facing-check "$WORK/plan/parts.SoH" > "$WORK/plan/parts.facing" 2>&1
	if grep -qE '^Pieces *: 47 ' "$WORK/plan/parts.txt" && ! grep -q 'left out:' "$WORK/plan/parts.txt" &&
			grep -q 'base is stand, roof or deck' "$WORK/plan/parts-bad.txt" &&
			[ "$(grep -c 'signed volume.*(negative' "$WORK/plan/parts.facing")" -ge 47 ] && ! grep -q 'signed volume.*(positive' "$WORK/plan/parts.facing" &&
			! grep -qE 'wound the wrong way [1-9]' "$WORK/plan/parts.facing" &&
			python3 -c "import json,sys; q=json.load(open(sys.argv[1]))['pieces'][0]; sys.exit(0 if (q['lean'], q['lift'], q['base'], q['trim']) == (-90, 5, 'deck', 0) else 1)" "$PP"; then
		pass=$((pass+1))
		echo "  ok    parts: engines, turrets, fins, blocks, masts, stacks, rings and wall detail as hull parts"
	else
		fail=$((fail+1))
		echo "  FAIL  parts (engines, turrets, fins, masts, stacks ...)"
		grep -E 'Errors|left out|Pieces' "$WORK/plan/parts.txt"; cat "$WORK/plan/parts-bad.txt"
		grep -E 'positive|wrong way [1-9]' "$WORK/plan/parts.facing" | head -5
	fi
	# The generator fits its designs with them: the same ones for a seed, the
	# same on both sides of a ship, none refused, no error.
	partsok=1
	for style in cruiser saucer lance spaceplane; do
		"$SHIPGEN" generate-plan "$WORK/plan/fit-$style.json" --kind ship --style $style --seed 2 --tries 1 --builds 0 > /dev/null 2>&1
		"$SHIPGEN" build-plan "$WORK/plan/fit-$style.json" --out "$WORK/plan/fit-$style.SoH" > "$WORK/plan/fit-$style.txt" 2>&1
		grep -q '^Errors (0):' "$WORK/plan/fit-$style.txt" && ! grep -q 'left out:' "$WORK/plan/fit-$style.txt" &&
			python3 -c "
import json, sys
q = json.load(open(sys.argv[1]))['pieces']
kinds = {x['kind'] for x in q}
e = [x for x in q if x['kind'] == 'engine']
ys = [x['y'] for x in e]
mid = (min(ys) + max(ys)) / 2
sys.exit(0 if 'engine' in kinds and len(q) > 8 and all(any(abs(2 * mid - y - z) < .01 for z in ys) for y in ys) else 1)" "$WORK/plan/fit-$style.json" ||
			{ partsok=0; echo "        $style"; }
	done
	"$SHIPGEN" generate-plan "$WORK/plan/fit-again.json" --kind ship --style cruiser --seed 2 --tries 1 --builds 0 > /dev/null 2>&1
	python3 -c "import json,sys; a,b=[json.load(open(f))['pieces'] for f in sys.argv[1:]]; sys.exit(0 if a==b else 1)" "$WORK/plan/fit-cruiser.json" "$WORK/plan/fit-again.json" || partsok=0
	if [ "$partsok" = 1 ]; then
		pass=$((pass+1))
		echo "  ok    generated ships are fitted with parts: the same for a seed, engines alike on both sides"
	else
		fail=$((fail+1))
		echo "  FAIL  generated ships' parts"
	fi
	# Mirrored, a leaning fin still leans away from the ship and wall detail
	# still stands out of its wall: each part of the mirrored plan is where
	# the mirror image of the first one's is.
	PM="$WORK/plan/mirror"
	"$SHIPGEN" plan-tool "$PM.json" new_plan '{"kind":"ship","sizeX":60,"sizeY":40,"decks":1}' --new > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$PM.json" draw_hull '{"deck":1,"x":10,"y":10,"sizeX":40,"sizeY":20}' > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$PM.json" add_piece '{"kind":"fin","deck":1,"x":30,"y":30,"x2":20,"y2":30,"height":30,"size":3,"lean":-70,"lift":5,"base":"deck"}' > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$PM.json" add_piece '{"kind":"flank","shape":"ribs","deck":1,"x":45,"y":30,"x2":35,"y2":30,"base":"deck"}' > /dev/null 2>&1
	"$SHIPGEN" build-plan "$PM.json" --out "$PM.SoH" > /dev/null 2>&1
	mirrored=1
	for way in mirror fore-aft; do
		"$SHIPGEN" plan-flip "$PM.json" "$PM-$way.json" --$way > /dev/null 2>&1
		"$SHIPGEN" build-plan "$PM-$way.json" --out "$PM-$way.SoH" > /dev/null 2>&1
		python3 - "$way" <("$SHIPGEN" parts "$PM.SoH" 2>/dev/null) <("$SHIPGEN" parts "$PM-$way.SoH" 2>/dev/null) <<'MIRROR' || mirrored=0
import re, sys
def boxes(f):
    r = []
    for l in open(f):
        m = re.search(r' Hull .*\[Piece\].* x (-?[\d.]+)\.\.(-?[\d.]+)  y (-?[\d.]+)\.\.(-?[\d.]+)', l)
        if m:
            r.append([float(v) for v in m.groups()])
    return r
way, a, b = sys.argv[1], boxes(sys.argv[2]), boxes(sys.argv[3])
i = 0 if way == 'mirror' else 2		# The game's x is across, y along.
for q in a:
    q[i], q[i + 1] = -q[i + 1], -q[i]
assert len(a) == len(b) >= 2, (len(a), len(b))
for q in a:
    assert any(all(abs(u - v) < .35 for u, v in zip(q, w)) for w in b), (q, b)
MIRROR
	done
	if [ $mirrored = 1 ]; then
		pass=$((pass+1))
		echo "  ok    parts of a mirrored plan are the mirror image: fins lean out, wall detail stands out"
	else
		fail=$((fail+1))
		echo "  FAIL  parts of a mirrored plan"
	fi
	# The Generate window's simplified preview (sketch.h): the hull, parts and
	# paint without the rooms, the same size and main colour as the whole
	# plan's; quick for a very big design; and the window itself opens.
	SK="$WORK/plan/sketch"
	mkdir -p "$SK"
	sketched=1
	for what in ship:cruiser ship:saucer building:modern; do
		kind="${what%:*}"; style="${what#*:}"
		"$SHIPGEN" generate-plan --sketch "$SK/$style.png" --kind $kind --style $style --seed 2 > "$SK/$style.txt" 2>&1 || sketched=0
		"$SHIPGEN" generate-plan "$SK/$style.json" --kind $kind --style $style --seed 2 --tries 1 --builds 0 > /dev/null 2>&1
		"$SHIPGEN" plan-sketch "$SK/$style.json" "$SK/$style-plan.png" > "$SK/$style-plan.txt" 2>&1 || sketched=0
		# (A turret more or less by where the bridge is: its share may differ a little.)
		[ -s "$SK/$style.png" ] && python3 - "$SK/$style.txt" "$SK/$style-plan.txt" <<'PY' || sketched=0
import re, sys
a, b = [re.search(r': (.+), \d+ faces\n\s*(#\w+)\s+(\d+) % (.*)', open(f).read()).groups() for f in sys.argv[1:]]
assert a[:2] == b[:2] and a[3] == b[3] and abs(int(a[2]) - int(b[2])) <= 2, (a, b)
PY
	done
	timeout 60 "$SHIPGEN" generate-plan --sketch "$SK/big.png" --kind building --style modern --length 3000 > /dev/null 2>&1 || sketched=0
	"$SHIPGEN" generate-plan --sketch "$SK/none.png" --kind ship --style nosuch > /dev/null 2>&1 && sketched=0
	if [ -x "$SHIPGEN_DESIGNER" ]; then
		QT_QPA_PLATFORM=offscreen timeout 60 "$SHIPGEN_DESIGNER" --tool generate --glass ship,saucer,3 --screenshot "$SK/window.png" > /dev/null 2>&1
		[ -s "$SK/window.png" ] || sketched=0
	fi
	if [ $sketched = 1 ]; then
		pass=$((pass+1))
		echo "  ok    the Generate window's simplified preview has the size and colours of the plan it stands for"
	else
		fail=$((fail+1))
		echo "  FAIL  the simplified preview of a generated design"
		head -3 "$SK"/*.txt
	fi
	# An arch snapped to a door (#24): it spans the doorway, wide doors too, the
	# plan keeps what it needs; no door near means no arch; a split piece has a
	# hull part for each solid; a sign on a post outdoors (a hull part, wound as
	# the game wants).
	PA="$WORK/plan/archdoor.json"
	"$SHIPGEN" plan-tool "$PA" new_plan '{"kind":"building","sizeX":40,"sizeY":30,"decks":2,"cellFeet":5,"deckFeet":10}' --new > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$PA" add_room '{"type":"Hall","label":"Hall","deck":1,"x":4,"y":18,"sizeX":12,"sizeY":8}' > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$PA" add_door '{"from":"Hall","to":"outside","side":"starboard","width":2}' > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$PA" add_piece '{"kind":"arch","deck":1,"x":9,"y":17,"door":"nearest"}' > "$WORK/plan/archdoor-a.txt" 2>&1
	"$SHIPGEN" plan-tool "$PA" add_piece '{"kind":"arch","deck":1,"x":0,"y":0,"door":0,"style":"pointed","split":true}' > "$WORK/plan/archdoor-b.txt" 2>&1
	"$SHIPGEN" plan-tool "$PA" add_piece '{"kind":"arch","deck":1,"x":30,"y":5,"door":"nearest"}' > "$WORK/plan/archdoor-bad.txt" 2>&1
	"$SHIPGEN" plan-tool "$PA" add_piece '{"kind":"dome","deck":1,"x":30,"y":5,"door":"nearest"}' > "$WORK/plan/archdoor-bad2.txt" 2>&1
	"$SHIPGEN" plan-tool "$PA" add_piece '{"kind":"arch","deck":1,"x":24,"y":5,"x2":27,"y2":5,"split":true}' > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$PA" add_label '{"text":"CHECK 1|SIGN ON A POST","deck":1,"x":22,"y":12,"face":"E"}' > "$WORK/plan/archdoor-label.txt" 2>&1
	"$SHIPGEN" build-plan "$PA" --out "$WORK/plan/archdoor.SoH" > "$WORK/plan/archdoor.txt" 2>&1
	"$SHIPGEN" parts "$WORK/plan/archdoor.SoH" > "$WORK/plan/archdoor.parts" 2>&1
	"$SHIPGEN" facing-check "$WORK/plan/archdoor.SoH" > "$WORK/plan/archdoor.facing" 2>&1
	if grep -q '^Errors (0):' "$WORK/plan/archdoor.txt" && grep -q 'no door near' "$WORK/plan/archdoor-bad.txt" &&
			grep -q 'snaps to a door' "$WORK/plan/archdoor-bad2.txt" && grep -qE '^Pieces *: 3 ' "$WORK/plan/archdoor.txt" &&
			grep -q ' 1 sign(s) of the plan.s own' "$WORK/plan/archdoor.txt" &&
			[ "$(grep -c '\[Sign Post\]' "$WORK/plan/archdoor.parts")" = 2 ] &&
			! grep -qE 'wound the wrong way [1-9]|signed volume.*\(positive' "$WORK/plan/archdoor.facing" &&
			python3 - "$PA" "$WORK/plan/archdoor.parts" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
ps = d['pieces']
# The door is two cells wide, from x 9 to 11 on the wall line y 18: both arches span it with
# their piers just outside (a cell is 5 feet: the opening is 9 feet, the piers 0.9).
for p in ps[:2]:
    assert p['kind'] == 'arch' and p['shape'] == 'single' and p['y'] == 18 and p['y2'] == 18, p
    assert p['x'] < 9.0 and p['x2'] > 11.0 and p['x2'] - p['x'] < 2.6, p
    assert p['height'] > 9.5, p
assert ps[0]['x'] == ps[0]['x'] and abs((ps[0]['x'] + ps[0]['x2']) / 2 - 10.0) < 0.01, ps[0]
assert ps[1]['style'] == 'pointed' and ps[1]['split'] and ps[1]['height'] > ps[0]['height'], ps[1]
assert d['labels'][0]['face'] == 1
# split: the second piece's solids are separate hull parts (an arch of a band and two piers).
pieces = [l for l in open(sys.argv[2]) if '[Piece]' in l]
assert len(pieces) >= 1 + 3 + 3 - 1, len(pieces)
PY
			then
		pass=$((pass+1))
		echo "  ok    an arch snaps to a door; split pieces; a sign on a post outdoors"
	else
		fail=$((fail+1))
		echo "  FAIL  arch snapped to a door / split / sign post"
		grep -E 'Errors|Warning|Pieces|sign' "$WORK/plan/archdoor.txt"; cat "$WORK/plan/archdoor-a.txt" "$WORK/plan/archdoor-b.txt" "$WORK/plan/archdoor-bad.txt" "$WORK/plan/archdoor-bad2.txt" "$WORK/plan/archdoor-label.txt"
		grep -E 'Piece|Sign' "$WORK/plan/archdoor.parts" | head; grep -E 'positive|wrong way [1-9]' "$WORK/plan/archdoor.facing" | head -5
	fi
	# Textures for the whole ship: every room and door without its own.
	python3 - "$WORK/plan/example.json" "$WORK/plan/shiptex.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
d['wallTexture'], d['floorTexture'], d['ceilingTexture'], d['doorTexture'] = 33, 58, 44, 111
for r in d['rooms']:
    for k in ('wallTexture', 'floorTexture', 'ceilingTexture'):
        r.pop(k, None)
for door in d['doors']:
    door.pop('texture', None)
json.dump(d, open(sys.argv[2], 'w'))
PY
	"$SHIPGEN" build-plan "$WORK/plan/shiptex.json" --out "$WORK/plan/shiptex.SoH" > "$WORK/plan/shiptex.txt" 2>&1
	shipTex="$("$SHIPGEN" faces "$WORK/plan/shiptex.SoH" 2>&1)"
	if qgrep 'library texture 33' <<< "$shipTex" && qgrep 'library texture 58' <<< "$shipTex" &&
			qgrep 'library texture 44' <<< "$shipTex" && qgrep 'library texture 111' <<< "$shipTex" &&
			QT_QPA_PLATFORM=offscreen "$(dirname "$SHIPGEN")/shipgen-designer" --open "$WORK/plan/shiptex.json" --export "$WORK/plan/shiptex-kept.SoH" > /dev/null 2>&1 &&
			cmp -s "$WORK/plan/shiptex-kept.SoH" "$WORK/plan/shiptex.SoH"; then
		pass=$((pass+1))
		echo "  ok    textures for the whole ship go on every room and door without its own"
	else
		fail=$((fail+1))
		echo "  FAIL  textures for the whole ship"
	fi
	zigParts="$("$SHIPGEN" parts "$WORK/plan/zigzag.SoH" 2>&1 | grep ' Window ' | grep ' 4 tris')"
	flatCount="$(sed -n 's/^Windows *: //p' "$WORK/plan/zigzag.txt")"
	teethParts="$(sed -n 's/^Windows *: //p' "$WORK/plan/zigzag-teeth.txt")"
	# (Not inside the $( ): the Mac's bash 3.2 loses its place at the quotes.)
	cat > "$WORK/plan/zigview.py" <<'PY'
import re, subprocess, sys
m = re.search(r'x (-?[\d.]+)\.\.(-?[\d.]+)\s+y (-?[\d.]+)\.\.(-?[\d.]+)\s+z (-?[\d.]+)\.\.(-?[\d.]+)', sys.argv[3])
x0, x1, y0, y1, z0, z1 = map(float, m.groups())
# The pane is thin one way, wide the other. From the room's side, at both ends
# and the middle, the pane is the first thing seen: no frame in the way.
ok = True
for f in (.2, .5, .8):
    hits = []
    for s in (1, -1):
        if x1 - x0 < y1 - y0:
            eye = [(x0 + x1) / 2 + s * 4, y0 + (y1 - y0) * f, (z0 + z1) / 2]; d = [-s, 0, 0]
        else:
            eye = [x0 + (x1 - x0) * f, (y0 + y1) / 2 + s * 4, (z0 + z1) / 2]; d = [0, -s, 0]
        hits.append(subprocess.run([sys.argv[1], 'sight', sys.argv[2]] + [str(v + .013) for v in eye] + [str(v) for v in d], capture_output=True, text=True).stdout)
    if not any('Window' in h for h in hits):
        ok = False
print('yes' if ok else 'no')
PY
	zigView="$(python3 "$WORK/plan/zigview.py" "$SHIPGEN" "$WORK/plan/zigzag.SoH" "$zigParts")"
	if [ "$(echo "$zigParts" | wc -l)" = 1 ] && [ "$teethParts" -gt "$flatCount" ] && [ "$zigView" = yes ] &&
			! grep -q 'could not be cut' "$WORK/plan/zigzag.txt"; then
		pass=$((pass+1))
		echo "  ok    windows along a zigzag wall are one flat pane with a clear view, or one per tooth when asked"
		check "the zigzag window plan" "$WORK/plan/zigzag.SoH"
	else
		fail=$((fail+1))
		echo "  FAIL  the flat window: panes '$zigParts', $flatCount windows, per tooth $teethParts, view $zigView"
		grep -E 'indow' "$WORK/plan/zigzag.txt" | head -5
	fi

	# People can get about: routes followed the way the game's crew follow them,
	# doorways keep the rooms' gravity, screens read the right way round. And the
	# space out to a flat pane can be walked into.
	crewReport="$("$SHIPGEN" crew-check "$WORK/plan/ex.SoH" 2>&1)"
	crewRoutes="$(echo "$crewReport" | sed -n 's/^Crew routes *: \([0-9]*\) of \([0-9]*\).*/\1 \2/p')"
	set -- $crewRoutes
	if [ "${2:-0}" -gt 0 ] && [ "$1" = "$2" ] && echo "$crewReport" | qgrep '^Natural doorways: 0$' &&
			echo "$crewReport" | qgrep '^Mirrored screens: 0$'; then
		pass=$((pass+1))
		echo "  ok    the crew can follow every route; doorways keep the rooms' gravity; screens are not mirrored"
	else
		fail=$((fail+1))
		echo "  FAIL  crew check"
		echo "$crewReport" | head -12
	fi
	zigVoids="$("$SHIPGEN" parts "$WORK/plan/zigzag.SoH" 2>&1 | grep -c 'Room Void')"
	teethVoids="$("$SHIPGEN" parts "$WORK/plan/zigzag-teeth.SoH" 2>&1 | grep -c 'Room Void')"
	if [ "$zigVoids" = "$((teethVoids + 1))" ]; then
		pass=$((pass+1))
		echo "  ok    the space out to a flat window is open, not a wall nobody can see"
	else
		fail=$((fail+1))
		echo "  FAIL  voids with a flat window: $zigVoids, per tooth: $teethVoids"
	fi

	# Ceiling windows: two neighbouring cells of the top deck's room, which join
	# into one pane when asked; a third under a room is dropped on opening.
	# Desks: the same plan with integrated stations.
	python3 - "$WORK/plan/example.json" "$WORK/plan" <<'PY'
import json, sys
def dec(s):
    out = []
    for p in s.split(','):
        if p:
            n, v = p.split('*'); out += [int(v)] * int(n)
    return out
d = json.load(open(sys.argv[1])); W = d['width']; out = sys.argv[2]
decks = [dec(L['room']) for L in d['layers']]
whole = lambda deck, x, y: all(decks[deck][(y * W + x) * 4 + k] >= 0 for k in range(4))
pair = next((x, y) for y in range(len(decks[-1]) // W // 4) for x in range(W - 1) if whole(-1, x, y) and whole(-1, x + 1, y))
below = next((x, y) for y in range(len(decks[0]) // W // 4) for x in range(W) if whole(0, x, y) and whole(1, x, y))
top = len(decks) - 1
sky = [{'deck': top, 'x': pair[0], 'y': pair[1]}, {'deck': top, 'x': pair[0] + 1, 'y': pair[1]}]
d['skylights'] = sky
json.dump(d, open(out + '/sky.json', 'w'))
d['joinWindows'] = True
json.dump(d, open(out + '/sky-joined.json', 'w'))
d['joinWindows'] = False
d['skylights'] = sky + [{'deck': 0, 'x': below[0], 'y': below[1]}]
json.dump(d, open(out + '/sky-under.json', 'w'))
del d['skylights']
d['bridgeStyle'] = 'desks'
json.dump(d, open(out + '/desks.json', 'w'))
d['deskHeight'] = 3.5
json.dump(d, open(out + '/desks-high.json', 'w'))
del d['deskHeight']
d['deskStanding'] = True
json.dump(d, open(out + '/desks-standing.json', 'w'))
del d['deskStanding']
d['leaveOut'] = [k for k in d.get('leaveOut', []) if k != 'firecontrol']
d['fireControlModule'] = 261
json.dump(d, open(out + '/fire-ballistic.json', 'w'))
d['fireControlModule'] = 1
json.dump(d, open(out + '/fire-bad.json', 'w'))
del d['fireControlModule']
json.dump(d, open(out + '/fire-default.json', 'w'))
PY
	"$SHIPGEN" build-plan "$WORK/plan/sky.json" --out "$WORK/plan/sky.SoH" > "$WORK/plan/sky.txt" 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/sky-joined.json" --out "$WORK/plan/sky-joined.SoH" > "$WORK/plan/sky-joined.txt" 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/sky-under.json" --out "$WORK/plan/sky-under.SoH" > "$WORK/plan/sky-under.txt" 2>&1
	if grep -q '^Ceiling wind.: 2$' "$WORK/plan/sky.txt" &&
			grep -q '^Ceiling wind.: 1$' "$WORK/plan/sky-joined.txt" &&
			grep -q '^Ceiling wind.: 2$' "$WORK/plan/sky-under.txt"; then
		pass=$((pass+1))
		echo "  ok    ceiling windows are cut, join, and are refused under a room"
		check "the ceiling window plan" "$WORK/plan/sky.SoH"
	else
		fail=$((fail+1))
		echo "  FAIL  ceiling windows"
		grep -E 'Ceiling|eiling window' "$WORK/plan/sky.txt" "$WORK/plan/sky-joined.txt" "$WORK/plan/sky-under.txt"
	fi
	"$SHIPGEN" plan-flip "$WORK/plan/sky.json" "$WORK/plan/once.json" --upside-down > /dev/null 2>&1
	"$SHIPGEN" plan-flip "$WORK/plan/once.json" "$WORK/plan/twice.json" --upside-down > /dev/null 2>&1
	if grep -q '"floor": true' "$WORK/plan/once.json" && ! grep -q '"floor": true' "$WORK/plan/twice.json" && grep -q '"skylights"' "$WORK/plan/twice.json"; then
		pass=$((pass+1))
		echo "  ok    a ceiling window turned upside down is a floor window, and back"
	else
		fail=$((fail+1))
		echo "  FAIL  a ceiling window did not survive being turned upside down"
	fi
	"$SHIPGEN" build-plan "$WORK/plan/desks.json" --out "$WORK/plan/desks.SoH" > "$WORK/plan/desks.txt" 2>&1
	# The fire control station runs the module chosen; anything else is refused.
	for name in fire-ballistic fire-bad fire-default; do
		"$SHIPGEN" build-plan "$WORK/plan/$name.json" --out "$WORK/plan/$name.SoH" > "$WORK/plan/$name.txt" 2>&1
	done
	fireModule() { "$SHIPGEN" parts "$1" 2>&1 | grep 'Fire Control' | sed -n 's/.*module \([^ ]*\).*/\1/p' | head -1; }
	if [ "$(fireModule "$WORK/plan/fire-ballistic.SoH")" = "Unknown:261" ] && [ "$(fireModule "$WORK/plan/fire-default.SoH")" = "Unknown:252" ] &&
			[ "$(fireModule "$WORK/plan/fire-bad.SoH")" = "Unknown:252" ] && grep -q 'Fire control module 1 is not' "$WORK/plan/fire-bad.txt"; then
		pass=$((pass+1))
		echo "  ok    the fire control station runs the module chosen"
		check "the ballistic fire control plan" "$WORK/plan/fire-ballistic.SoH"
	else
		fail=$((fail+1))
		echo "  FAIL  fire control modules: $(fireModule "$WORK/plan/fire-ballistic.SoH"), $(fireModule "$WORK/plan/fire-default.SoH"), $(fireModule "$WORK/plan/fire-bad.SoH")"
		grep -E 'Fire control|fire control' "$WORK/plan/fire-bad.txt" "$WORK/plan/fire-ballistic.txt"
	fi

	# Desks at another height, and for standing: the screen goes with the desk, a
	# standing desk has no stool.
	"$SHIPGEN" build-plan "$WORK/plan/desks-high.json" --out "$WORK/plan/desks-high.SoH" > "$WORK/plan/desks-high.txt" 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/desks-standing.json" --out "$WORK/plan/desks-standing.SoH" > "$WORK/plan/desks-standing.txt" 2>&1
	helmTop() { "$SHIPGEN" parts "$1" 2>&1 | sed -n 's/.*Helm Station .* z [0-9.-]*\.\.\([0-9.-]*\).*/\1/p' | head -1; }
	stoolFaces() { "$SHIPGEN" parts "$1" 2>&1 | grep -E 'Mesh  \[' | sed -E 's/.*\] +([0-9]+) tris.*/\1/' | awk '{ n += $1 } END { print n + 0 }'; }
	topSit="$(helmTop "$WORK/plan/desks.SoH")"; topHigh="$(helmTop "$WORK/plan/desks-high.SoH")"; topStand="$(helmTop "$WORK/plan/desks-standing.SoH")"
	if [ -n "$topSit" ] && python3 -c "import sys; a,b,c=map(float,sys.argv[1:]); sys.exit(0 if abs(b-a-.5)<.11 and abs(c-a-1.2)<.11 else 1)" "$topSit" "$topHigh" "$topStand" &&
			[ "$(stoolFaces "$WORK/plan/desks-standing.SoH")" -lt "$(stoolFaces "$WORK/plan/desks.SoH")" ] &&
			"$SHIPGEN" crew-check "$WORK/plan/desks-standing.SoH" | qgrep '^Mirrored screens: 0$'; then
		pass=$((pass+1))
		echo "  ok    desks can be higher, or for standing with no stool; the screen goes with the desk"
		check "the standing desk plan" "$WORK/plan/desks-standing.SoH"
		check "the high desk plan" "$WORK/plan/desks-high.SoH"
	else
		fail=$((fail+1))
		echo "  FAIL  desk height and standing: tops $topSit, $topHigh, $topStand; mesh faces $(stoolFaces "$WORK/plan/desks.SoH"), $(stoolFaces "$WORK/plan/desks-standing.SoH")"
	fi
	deskParts="$("$SHIPGEN" parts "$WORK/plan/desks.SoH" 2>&1)"
	chairParts="$("$SHIPGEN" parts "$WORK/plan/example.SoH" 2>&1)"
	if [ "$(echo "$deskParts" | grep -c 'Command Station')" = 1 ] &&
			[ "$(echo "$deskParts" | grep -c 'Helm Station')" = 1 ] &&
			[ "$(echo "$deskParts" | grep -c 'Helm Console')" = 0 ] &&
			[ "$(echo "$chairParts" | grep -c ' Station ')" = 0 ] &&
			[ "$(echo "$chairParts" | grep -c 'Helm Console')" = 1 ]; then
		pass=$((pass+1))
		echo "  ok    the desk style makes integrated stations; the default stays swivel chairs"
		check "the desk bridge plan" "$WORK/plan/desks.SoH"
	else
		fail=$((fail+1))
		echo "  FAIL  the desk style"
		grep -E 'Stations|desk' "$WORK/plan/desks.txt"
	fi
	# Console styles (#10): each desk shows its style's controls from one image in
	# one slot of its own, the screens stay the right way round, and the bridge
	# gets the game's status displays, framed, unless the plan turns them off.
	python3 - "$WORK/plan/desks.json" "$WORK/plan" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
for style in ('curved', 'angular', 'slab', 'upright'):
    d['bridgeStyle'] = style
    json.dump(d, open(sys.argv[2] + '/console-' + style + '.json', 'w'))
d['statusDisplays'] = False
json.dump(d, open(sys.argv[2] + '/console-nostatus.json', 'w'))
PY
	consoleOk=ok
	for style in curved angular slab upright nostatus; do
		"$SHIPGEN" build-plan "$WORK/plan/console-$style.json" --out "$WORK/plan/console-$style.SoH" > "$WORK/plan/console-$style.txt" 2>&1 || consoleOk="$style did not build"
	done
	statusCount() { "$SHIPGEN" parts "$1" 2>&1 | grep -cE ' (Alert Status|Mission Status|World Map|Room Life Support Status) '; }
	doorSlot="$(sed -n 's/^Note: Door pictures (texture slot \([0-9]*\)).*/\1/p' "$WORK/plan/console-curved.txt")"
	consoleSlot="$(sed -n 's/^Note: Console pictures (texture slot \([0-9]*\)): \([0-9]*\) desk.*/\1 \2/p' "$WORK/plan/console-curved.txt")"
	for style in curved angular slab upright; do
		grep -q '^Note: Console pictures (texture slot [0-9]*): [1-9][0-9]* desk' "$WORK/plan/console-$style.txt" || consoleOk="no console pictures in $style"
		grep -q '^Errors (0)' "$WORK/plan/console-$style.txt" || consoleOk="engine errors in $style"
		"$SHIPGEN" crew-check "$WORK/plan/console-$style.SoH" | qgrep '^Mirrored screens: 0$' || consoleOk="mirrored screens in $style"
	done
	if [ "$consoleOk" = ok ] && [ -n "$consoleSlot" ] && [ "${consoleSlot%% *}" != "$doorSlot" ] &&
			[ "$(statusCount "$WORK/plan/console-curved.SoH")" = 4 ] &&
			[ "$(statusCount "$WORK/plan/console-nostatus.SoH")" = 0 ] &&
			! grep -q 'Console pictures' "$WORK/plan/desks.txt"; then
		pass=$((pass+1))
		echo "  ok    console styles show their controls round the screen; status displays on the bridge"
		check "the curved console plan" "$WORK/plan/console-curved.SoH"
		check "the upright console plan" "$WORK/plan/console-upright.SoH"
	else
		fail=$((fail+1))
		echo "  FAIL  console styles: $consoleOk; slots: console $consoleSlot, doors $doorSlot; status displays $(statusCount "$WORK/plan/console-curved.SoH"), off $(statusCount "$WORK/plan/console-nostatus.SoH")"
	fi

	if [ "$twice" = ok ]; then
		pass=$((pass+1))
		echo "  ok    a plan turned, mirrored or turned upside down twice is the same plan"
	else
		fail=$((fail+1))
		echo "  FAIL  $twice"
	fi
	# An empty deck under the ship and a diagonal corner on the top deck
	# (testdata/hull_edge_cases.py): the design is moved so its origin is in
	# the hull (else "CG outside design extents", and the game hung on it),
	# the corner is filled in, and the engine takes it.
	if command -v python3 > /dev/null 2>&1; then
		if python3 "$HERE/testdata/hull_edge_cases.py" "$WORK/plan/example.json" "$WORK/plan/edges.json" > /dev/null 2>&1 &&
				"$SHIPGEN" build-plan "$WORK/plan/edges.json" --out "$WORK/plan/edges.SoH" > "$WORK/plan/edges.txt" 2>&1 &&
				grep -q 'was moved .* origin is inside the hull' "$WORK/plan/edges.txt" &&
				grep -q 'triangle(s) were added to the hull' "$WORK/plan/edges.txt" &&
				grep -q '^Errors (0)' "$WORK/plan/edges.txt"; then
			pass=$((pass+1))
			echo "  ok    a plan with an empty bottom deck and a diagonal corner is moved, mended and accepted"
		else
			fail=$((fail+1))
			echo "  FAIL  a plan with an empty bottom deck and a diagonal corner"
			grep -E 'moved|added|Error' "$WORK/plan/edges.txt" | head -5
		fi
	fi
	# What the game wants (learned from blueprints that work in it): hulls
	# wound with a negative signed volume, rooms positive, fore along +Y,
	# one engineer running the FTL drive.
	"$SHIPGEN" parts "$WORK/plan/example.SoH" > "$WORK/plan/parts.txt" 2>&1
	if grep -E '  Hull  .*signed volume -' "$WORK/plan/parts.txt" > /dev/null &&
			! grep -E '  Room  .*signed volume -' "$WORK/plan/parts.txt" > /dev/null &&
			! grep -E '  Hull  .*signed volume [0-9]' "$WORK/plan/parts.txt" > /dev/null; then
		pass=$((pass+1))
		echo "  ok    the hull and rooms are wound the way the game wants"
	else
		fail=$((fail+1))
		echo "  FAIL  the hull or a room is wound the wrong way"
		grep -E '  (Hull|Room)  ' "$WORK/plan/parts.txt" | head -5
	fi
	if awk '/  Hull  /{ for(i=1;i<=NF;i++){ if($i=="x"){split($(i+1),a,"\\.\\.")} if($i=="y"){split($(i+1),b,"\\.\\.")} } if(b[2]-b[1] > a[2]-a[1]) ok=1 } END{ exit ok?0:1 }' "$WORK/plan/parts.txt"; then
		pass=$((pass+1))
		echo "  ok    the ship is longest fore to aft (+Y)"
	else
		fail=$((fail+1))
		echo "  FAIL  the ship lies sideways"
	fi
	if [ "$(grep -c 'Engineer Console' "$WORK/plan/parts.txt")" = "1" ] && grep -q '^FTL drive: part' "$WORK/plan/parts.txt"; then
		pass=$((pass+1))
		echo "  ok    one engineer station runs the FTL drive"
	else
		fail=$((fail+1))
		echo "  FAIL  the engineer stations are wrong"
		grep -E 'Engineer|FTL' "$WORK/plan/parts.txt"
	fi
	# Consoles are the game's swivel chairs: flat on the floor (one z), like
	# the working designs. Walk paths run at the height of someone standing on
	# the floor (3.25 ft up), and the hull door,
	# 3.4 ft above the ground, has a ramp down to below the hull (a Barrier
	# to walk on and a walk path down it, as at the user's aircraft factory),
	# with only the ladder between the decks (and the level piece from its top to
	# over the floor beside the hole); with --no-ramps it has a
	# ladder instead.
	if awk '/ Console  /{ for(i=1;i<=NF;i++) if($i=="z"){ split($(i+1),c,"\\.\\."); if(c[1]!=c[2]) bad=1 } n++ } END{ exit (n>0 && !bad)?0:1 }' "$WORK/plan/parts.txt"; then
		pass=$((pass+1))
		echo "  ok    the console chairs stand on the floor"
	else
		fail=$((fail+1))
		echo "  FAIL  a console chair is not flat on the floor"
		grep ' Console  ' "$WORK/plan/parts.txt" | head -3
	fi
	if [ "$(grep -c 'Ladder Path' "$WORK/plan/parts.txt")" = "1" ] && grep -q '^Ramps        : 1$' "$WORK/plan/build.txt" &&
			grep -q 'Barrier  \[Hull Door\]' "$WORK/plan/parts.txt" &&
			[ "$(grep -E 'Walk Path .* z [0-9.-]+\.\.' "$WORK/plan/parts.txt" | grep -vcE ' z (3\.8\.\.3\.8|13\.8\.\.13\.8)$')" = "1" ] &&
			grep -E 'Walk Path .* z -2\.4\.\.3\.8$' "$WORK/plan/parts.txt" > /dev/null; then
		pass=$((pass+1))
		echo "  ok    the walk paths run at standing height over the floors and a ramp leads down from the hull door"
	else
		fail=$((fail+1))
		echo "  FAIL  the walk paths are off the floors, or the hull door has no ramp"
		grep -E 'Ladder Path|Walk Path|Barrier' "$WORK/plan/parts.txt" | grep -vE ' z (3\.8\.\.3\.8|13\.8\.\.13\.8)$' | head -5
	fi
	"$SHIPGEN" build-plan "$WORK/plan/example.json" --no-ramps --out "$WORK/plan/noramp.SoH" > "$WORK/plan/noramp.txt" 2>&1
	if grep -q '^Ramps        : 0$' "$WORK/plan/noramp.txt" &&
			[ "$("$SHIPGEN" parts "$WORK/plan/noramp.SoH" | grep -c 'Ladder Path')" = "2" ]; then
		pass=$((pass+1))
		echo "  ok    without ramps, a ladder leads down from the hull door"
	else
		fail=$((fail+1))
		echo "  FAIL  --no-ramps does not give the hull door a ladder"
	fi
	faces=$(sed -n 's/^Shaped hull  : \([0-9]*\) faces.*/\1/p' "$WORK/plan/build.txt")
	if [ -n "$faces" ] && [ "$faces" -le 5000 ]; then
		pass=$((pass+1))
		echo "  ok    the drawn hull keeps to the face budget ($faces faces)"
	else
		fail=$((fail+1))
		echo "  FAIL  the drawn hull is over the face budget ($faces faces)"
	fi
	# A hull door's own way down: instead of the ship's, and tied to the door.
	python3 - "$WORK/plan/example.json" "$WORK/plan" <<'PY'
import json, sys
for name, change, ship in (('exit-ladder', {'exit': 'ladder'}, None), ('exit-none', {'exit': 'none'}, None),
		('exit-ramp', {'exit': 'ramp'}, 'none'), ('exit-ladder-open', {'exit': 'ladder', 'exitOpenOnly': True}, None),
		('exit-ramp-long', {'exit': 'ramp', 'rampRun': 4}, None)):
	plan = json.load(open(sys.argv[1]))
	door = [d for d in plan['doors'] if d['y'] == 15]
	assert len(door) == 1
	door[0].update(change)
	if ship:
		plan['hullDoorExit'] = ship
	json.dump(plan, open('%s/%s.json' % (sys.argv[2], name), 'w'))
PY
	for name in exit-ladder exit-none exit-ramp exit-ladder-open exit-ramp-long; do
		"$SHIPGEN" build-plan "$WORK/plan/$name.json" --out "$WORK/plan/$name.SoH" > "$WORK/plan/$name.txt" 2>&1
		"$SHIPGEN" door-check "$WORK/plan/$name.SoH" > "$WORK/plan/$name.doors" 2>&1
	done
	ladders() { "$SHIPGEN" parts "$WORK/plan/$1.SoH" | grep -c 'Ladder Path'; }
	if grep -q '^Ramps        : 0$' "$WORK/plan/exit-ladder.txt" && [ "$(ladders exit-ladder)" = "2" ] &&
			grep -q '^Ramps        : 0$' "$WORK/plan/exit-none.txt" && [ "$(ladders exit-none)" = "1" ] &&
			grep -q '^Ramps        : 1$' "$WORK/plan/exit-ramp.txt" && [ "$(ladders exit-ramp)" = "1" ]; then
		pass=$((pass+1))
		echo "  ok    a hull door's own way down overrides the ship's"
	else
		fail=$((fail+1))
		echo "  FAIL  a hull door's own way down is not what it asks for"
	fi
	# "Only while the door is open" did nothing in the game and is retired:
	# an old plan that asks for it builds the same as one that does not.
	if cmp -s "$WORK/plan/exit-ladder-open.SoH" "$WORK/plan/exit-ladder.SoH"; then
		pass=$((pass+1))
		echo "  ok    an old plan's \"only while the door is open\" is ignored"
	else
		fail=$((fail+1))
		echo "  FAIL  an old plan's \"only while the door is open\" still changes the build"
	fi
	# From 15 ft out, people walk in to an open hull door, and the ladder is
	# climbed up and in (the game's zone round the hull stopped them 1 to 2 m
	# out beside the arness, 2026-11-07).
	if grep -q '^hull door [0-9]*: walk in from 15 ft out clear' "$WORK/plan/exit-ladder.doors" &&
			! grep '^hull door' "$WORK/plan/exit-ladder.doors" "$WORK/plan/exit-ramp.doors" | qgrep 'stopped' &&
			grep -qE '^ladder .*climb closed .*, open clear$' "$WORK/plan/exit-ladder.doors"; then
		pass=$((pass+1))
		echo "  ok    an open hull door can be walked into from outside, and its ladder climbed up and in"
	else
		fail=$((fail+1))
		echo "  FAIL  an open hull door cannot be reached from outside"
		grep -E '^hull door|^ladder' "$WORK/plan/exit-ladder.doors" "$WORK/plan/exit-ramp.doors" | head -6
	fi
	# The ladder from a hull door can be taken hold of from the ground, with
	# the door shut or open (the user could not, 2026-11-06: the game keeps
	# everyone 2 ft off the hull).
	if grep -qE '^ladder [0-9]+ always.*from the ground closed [3-5] of 5, open [3-5] of 5' "$WORK/plan/exit-ladder.doors" &&
			! grep -E '^ladder [0-9]+ ' "$WORK/plan/exit-ladder.doors" | qgrep -vE 'from the ground closed [3-5] of 5, open [3-5] of 5'; then
		pass=$((pass+1))
		echo "  ok    a hull door's ladder can be taken hold of from the ground"
	else
		fail=$((fail+1))
		echo "  FAIL  a hull door's ladder cannot be taken hold of from the ground"
		grep -E '^ladder ' "$WORK/plan/exit-ladder.doors" | head -4
	fi
	# Walked up from the ground, a ramp has no step higher than its own slope
	# gives between looks (the game misses thin bits of it): a strip of the
	# hull's no-go zone stood 2.5 ft high past the foot (2026-11-07).
	steps="$(cat "$WORK/plan/exit-ramp.doors" "$WORK/plan/exit-ramp-long.doors" | sed -n 's/^ramp .*biggest step up from the ground \([0-9.]*\) ft$/\1/p')"
	if [ -n "$steps" ] && awk '{ if ($1 > .6) bad = 1 } END { exit bad ? 1 : 0 }' <<< "$steps"; then
		pass=$((pass+1))
		echo "  ok    a ramp can be walked up from the ground with no step (biggest $(sort -n <<< "$steps" | tail -1) ft)"
	else
		fail=$((fail+1))
		echo "  FAIL  a ramp has a step on the way up from the ground: $(tr '\n' ' ' <<< "$steps")"
	fi
	if "$SHIPGEN" crew-check "$WORK/plan/exit-ladder.SoH" > /dev/null 2>&1; then
		pass=$((pass+1))
		echo "  ok    the crew can still get around with a ladder at a hull door"
	else
		fail=$((fail+1))
		echo "  FAIL  crew routes break with a ladder at a hull door"
	fi
	rampLength() { sed -n 's/^ramp [0-9]* always, \([0-9.]*\) x \([0-9.]*\) ft.*/\1 \2/p' "$WORK/plan/$1.doors" | awk '{ print ($1 > $2) ? $1 : $2 }'; }
	if awk -v a="$(rampLength exit-ramp)" -v b="$(rampLength exit-ramp-long)" 'BEGIN { exit (a > 0 && b > a * 1.5) ? 0 : 1 }'; then
		pass=$((pass+1))
		echo "  ok    a door's ramp can be made longer and gentler ($(rampLength exit-ramp) ft to $(rampLength exit-ramp-long) ft)"
	else
		fail=$((fail+1))
		echo "  FAIL  a door's ramp length is not followed"
	fi
	if QT_QPA_PLATFORM=offscreen "$(dirname "$SHIPGEN")/shipgen-designer" --open "$WORK/plan/exit-ramp-long.json" --export "$WORK/plan/exit-kept.SoH" > /dev/null 2>&1 &&
			cmp -s "$WORK/plan/exit-kept.SoH" "$WORK/plan/exit-ramp-long.SoH" &&
			"$SHIPGEN" plan-flip "$WORK/plan/exit-ladder.json" "$WORK/plan/exit-flipped.json" --turn > /dev/null 2>&1 &&
			python3 - "$WORK/plan/exit-flipped.json" <<'PY'
import json, sys
sys.exit(0 if [d for d in json.load(open(sys.argv[1]))['doors'] if d.get('exit') == 'ladder'] else 1)
PY
	then
		pass=$((pass+1))
		echo "  ok    a door's way down goes through the designer and through a flip"
	else
		fail=$((fail+1))
		echo "  FAIL  a door's way down is lost in the designer or a flip"
	fi
	# The same plan always gives the same hull.
	"$SHIPGEN" build-plan "$WORK/plan/example.json" --out "$WORK/plan/again.SoH" > "$WORK/plan/again.txt" 2>&1
	if [ "$(sed -n 2p "$WORK/plan/build.txt")" = "$(sed -n 2p "$WORK/plan/again.txt")" ]; then
		pass=$((pass+1))
		echo "  ok    the drawn hull comes out the same every time"
	else
		fail=$((fail+1))
		echo "  FAIL  the drawn hull differs between runs"
	fi
	# A plan whose hull is filled in from a model: the test box, 120 ft long
	# (30 x 100 x 25 units, so 36 ft wide and 30 ft high): three decks of a
	# 24 x 8 cell block, nearly every triangle hull.
	if "$SHIPGEN" plan-from-model "$HERE/testdata/testhull.stl" "$WORK/plan/frommodel.json" --length 120 > "$WORK/plan/frommodel.txt" 2>&1 &&
			grep -q '3 decks' "$WORK/plan/frommodel.txt" &&
			hulltris=$(sed -n 's/.*; \([0-9]*\) hull triangles.*/\1/p' "$WORK/plan/frommodel.txt") &&
			[ "$hulltris" -ge 2000 ] && [ "$hulltris" -le 2304 ]; then
		pass=$((pass+1))
		echo "  ok    a plan's hull is filled in from a model ($hulltris triangles)"
	else
		fail=$((fail+1))
		echo "  FAIL  the plan from a model is wrong"
		cat "$WORK/plan/frommodel.txt" | head -5
	fi
	# The importer says how much of the model came through and recommends a
	# length that keeps more: the test box 60 ft long is 15 ft high, a deck
	# and a half, and keeps about 63%; at 90 ft it fills three decks.
	"$SHIPGEN" plan-from-model "$HERE/testdata/testhull.stl" "$WORK/plan/short.json" --length 60 > "$WORK/plan/short.txt" 2>&1
	if grep -q 'holding about 6[0-9]% of the model' "$WORK/plan/short.txt" &&
			grep -q '^Recommended: about 90 ft long holds about' "$WORK/plan/short.txt"; then
		pass=$((pass+1))
		echo "  ok    the importer recommends a length that keeps more of the model"
	else
		fail=$((fail+1))
		echo "  FAIL  the importer's recommendation is wrong"
		grep -E 'holding|Recommended' "$WORK/plan/short.txt"
	fi
	# Slicing: the test box made the way models from the internet are, five
	# separate panels with gaps between them and no top, comes out as full
	# as the closed box; the closed-pieces method keeps next to nothing.
	"$SHIPGEN" plan-from-model "$HERE/testdata/openpanels.obj" "$WORK/plan/open.json" --length 120 > "$WORK/plan/open.txt" 2>&1
	"$SHIPGEN" plan-from-model "$HERE/testdata/openpanels.obj" "$WORK/plan/open-solid.json" --length 120 --method solid > "$WORK/plan/open-solid.txt" 2>&1
	opentris=$(sed -n 's/.*; \([0-9]*\) hull triangles.*/\1/p' "$WORK/plan/open.txt")
	solidtris=$(sed -n 's/.*; \([0-9]*\) hull triangles.*/\1/p' "$WORK/plan/open-solid.txt")
	if [ -n "$opentris" ] && [ "$opentris" -ge 2000 ] && [ "$opentris" -le 2304 ] && [ "${solidtris:-0}" -lt 500 ]; then
		pass=$((pass+1))
		echo "  ok    an open model is filled in slice by slice ($opentris triangles; ${solidtris:-0} from closed pieces only)"
	else
		fail=$((fail+1))
		echo "  FAIL  the open model is not filled in by slicing"
		grep -E 'hull triangles' "$WORK/plan/open.txt" "$WORK/plan/open-solid.txt"
	fi
	# A model in pieces that touch, with holes (as models of real craft come,
	# the user's ISS): two boxes standing edge to edge, and a tube with open
	# ends. Lids go over the ends, the boxes are pulled apart at the edge
	# they share (each its own corners, held there), and the model's own
	# faces are the hull, in two parts, every one a closed solid.
	python3 - "$WORK/plan/touching.stl" <<'PYEOF'
import struct, sys
tris = []
def box(x0, y0, z0, x1, y1, z1, caps=True):
	p = [(x, y, z) for z in (z0, z1) for y in (y0, y1) for x in (x0, x1)]
	quads = [(0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4), (2, 6, 7, 3)]
	if caps:
		quads += [(0, 4, 6, 2), (1, 3, 7, 5)]
	for a, b, c, d in quads:
		tris.append((p[a], p[b], p[c]))
		tris.append((p[a], p[c], p[d]))
box(0, 0, 0, 40, 40, 30)
box(40, 40, 0, 80, 80, 30)				# Touches the first along the edge x 40, y 40.
box(-60, 0, 5, -10, 20, 25, caps=False)	# A tube along x, open at both ends.
with open(sys.argv[1], "wb") as f:
	f.write(b"\0" * 80 + struct.pack("<I", len(tris)))
	for t in tris:
		f.write(struct.pack("<3f", 0, 0, 0))
		for v in t:
			f.write(struct.pack("<3f", *v))
		f.write(b"\0\0")
PYEOF
	"$SHIPGEN" plan-from-model "$WORK/plan/touching.stl" "$WORK/plan/touching.json" --length 140 > /dev/null 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/touching.json" --out "$WORK/plan/touching.SoH" --no-furnish > "$WORK/plan/touching.txt" 2>&1
	touchParts=$("$SHIPGEN" audit "$WORK/plan/touching.SoH" 2>/dev/null | sed -n '/^Hull solidity/,/^$/p' | grep -c 'closed solid$')
	touchAll=$("$SHIPGEN" audit "$WORK/plan/touching.SoH" 2>/dev/null | sed -n '/^Hull solidity/,/^$/p' | grep -c '^  part ')
	if grep -q 'its own faces' "$WORK/plan/touching.txt" && grep -q 'lids were put over them' "$WORK/plan/touching.txt" &&
			grep -q 'touch along edges in 2 places: the hull is 2 parts' "$WORK/plan/touching.txt" &&
			[ "$touchAll" -ge 2 ] && [ "$touchParts" = "$touchAll" ]; then
		pass=$((pass+1))
		echo "  ok    a model in pieces that touch, with holes, is its own hull: lids on the holes, $touchAll closed parts"
	else
		fail=$((fail+1))
		echo "  FAIL  a model in touching pieces with holes ($touchParts of $touchAll parts closed)"
		grep -E 'Note: The (model|hull)|pieces|lids' "$WORK/plan/touching.txt" | head -4
	fi
	# A model made for printing (the user, 2026-12-14): pieces pushed into
	# each other, one with two faces turned the wrong way round and one a
	# tube with open ends. Each piece is closed (faces turned, lids on), and
	# with the Manifold library they are joined into one surface: the model's
	# own faces, one closed part, every face facing out.
	python3 - "$WORK/plan/kit.stl" <<'PYEOF'
import struct, sys
tris = []
def box(x0, y0, z0, x1, y1, z1, caps=True, turn=()):
	p = [(x, y, z) for z in (z0, z1) for y in (y0, y1) for x in (x0, x1)]
	quads = [(0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4), (2, 6, 7, 3)]
	if caps:
		quads += [(0, 4, 6, 2), (1, 3, 7, 5)]
	for i, (a, b, c, d) in enumerate(quads):
		if i in turn:
			a, b, c, d = d, c, b, a
		tris.append((p[a], p[b], p[c]))
		tris.append((p[a], p[c], p[d]))
box(0, 0, 0, 80, 40, 30)
box(60, 10, 5, 120, 30, 25, turn=(0, 2))		# Pushed into the first, two faces the wrong way round.
box(-40, 5, 10, 10, 35, 20, caps=False)		# A tube with open ends, pushed in from the other side.
with open(sys.argv[1], "wb") as f:
	f.write(b"\0" * 80 + struct.pack("<I", len(tris)))
	for t in tris:
		f.write(struct.pack("<3f", 0, 0, 0))
		for v in t:
			f.write(struct.pack("<3f", *v))
		f.write(b"\0\0")
PYEOF
	"$SHIPGEN" plan-from-model "$WORK/plan/kit.stl" "$WORK/plan/kit.json" --length 160 > /dev/null 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/kit.json" --out "$WORK/plan/kit.SoH" --no-furnish > "$WORK/plan/kit.txt" 2>&1
	kitFacing=$("$SHIPGEN" facing-check "$WORK/plan/kit.SoH" 2>&1)
	if grep -q 'pushed into each other' "$WORK/plan/kit.txt" && grep -q 'its own faces' "$WORK/plan/kit.txt" &&
			echo "$kitFacing" | grep -q '^[0-9]* hull triangles, 0 facing into the solid' &&
			[ "$(echo "$kitFacing" | grep -c '^part ')" = 1 ] &&
			"$SHIPGEN" inspect "$WORK/plan/kit.SoH" 2>&1 | qgrep 'closed solid'; then
		pass=$((pass+1))
		echo "  ok    a model of pieces pushed into each other is joined into one closed surface, facing out"
	else
		fail=$((fail+1))
		echo "  FAIL  a model of pieces pushed into each other is not one closed surface facing out"
		grep -E 'Note: The (model|hull)|pieces' "$WORK/plan/kit.txt" | head -4
		echo "$kitFacing" | tail -2
	fi
	# Bands with no thickness, and hollow models (the user, 2026-12-14). A model
	# made for printing with a ring of a hundredth of a foot (no solid, which
	# the join leaves out): its faces are kept as a plain part seen from both
	# sides ("Model Sheets"), the hull stays one closed surface facing out. A
	# hollow print shell (four walls round an empty middle, open top and
	# bottom, pushed into each other at the corners): the grid by default
	# (the walls hold a third of what the slices do), and with "fill hollow
	# models" its inside is filled and the model's own faces are the hull.
	cat > "$WORK/plan/printgen.py" <<'PYEOF'
import struct, sys, math
tris = []
def box(x0, y0, z0, x1, y1, z1, caps=True):
	p = [(x, y, z) for z in (z0, z1) for y in (y0, y1) for x in (x0, x1)]
	quads = [(0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4), (2, 6, 7, 3)]
	if caps:
		quads += [(0, 4, 6, 2), (1, 3, 7, 5)]
	for a, b, c, d in quads:
		tris.append((p[a], p[b], p[c]))
		tris.append((p[a], p[c], p[d]))
def band(cx, cy, r, z0, z1, n=16, t=0.01):
	# A closed ring of a hundredth of a foot (a band with no thickness to speak of).
	def P(rr, a, z):
		return (cx + rr * math.cos(a), cy + rr * math.sin(a), z)
	for i in range(n):
		a0 = 2 * math.pi * i / n; a1 = 2 * math.pi * (i + 1) / n
		ro, ri = r + t, r
		# outer wall, outward
		tris.append((P(ro, a0, z0), P(ro, a1, z0), P(ro, a1, z1))); tris.append((P(ro, a0, z0), P(ro, a1, z1), P(ro, a0, z1)))
		# inner wall, inward
		tris.append((P(ri, a0, z0), P(ri, a1, z1), P(ri, a1, z0))); tris.append((P(ri, a0, z0), P(ri, a0, z1), P(ri, a1, z1)))
		# top annulus, up
		tris.append((P(ri, a0, z1), P(ri, a1, z1), P(ro, a1, z1))); tris.append((P(ri, a0, z1), P(ro, a1, z1), P(ro, a0, z1)))
		# bottom annulus, down
		tris.append((P(ri, a0, z0), P(ro, a1, z0), P(ri, a1, z0))); tris.append((P(ri, a0, z0), P(ro, a0, z0), P(ro, a1, z0)))
which = sys.argv[2]
if which == "bands":
	box(0, 0, 0, 80, 40, 30)
	box(60, 10, 5, 120, 30, 25)
	box(-40, 5, 10, 10, 35, 20, caps=False)
	band(40, 20, 12, 30, 48)
else:
	# A ring of four walls round an empty middle, open top and bottom (a
	# hollow print shell), the walls pushed into each other at the corners,
	# and a tube with open ends beside it.
	box(0, 0, 0, 100, 8, 40)
	box(0, 92, 0, 100, 100, 40)
	box(0, 4, 0, 8, 96, 40)
	box(92, 4, 0, 100, 96, 40)
	box(-60, 40, 15, -10, 60, 25, caps=False)
with open(sys.argv[1], "wb") as f:
	f.write(b"\0" * 80 + struct.pack("<I", len(tris)))
	for t in tris:
		f.write(struct.pack("<3f", 0, 0, 0))
		for v in t:
			f.write(struct.pack("<3f", *v))
		f.write(b"\0\0")
PYEOF
	python3 "$WORK/plan/printgen.py" "$WORK/plan/bands.stl" bands
	python3 "$WORK/plan/printgen.py" "$WORK/plan/hollow.stl" hollow
	"$SHIPGEN" plan-from-model "$WORK/plan/bands.stl" "$WORK/plan/bands.json" --length 160 > /dev/null 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/bands.json" --out "$WORK/plan/bands.SoH" --no-furnish > "$WORK/plan/bands.txt" 2>&1
	bandsFacing=$("$SHIPGEN" facing-check "$WORK/plan/bands.SoH" 2>&1)
	bandsSheet=$("$SHIPGEN" parts "$WORK/plan/bands.SoH" 2>&1 | sed -n 's/.*Model Sheets\]  \([0-9]*\) tris.*/\1/p')
	if grep -q 'band(s) of a single surface with no thickness (128 triangle(s)) are no solid: they were kept as a plain part' "$WORK/plan/bands.txt" &&
			grep -q 'its own faces' "$WORK/plan/bands.txt" && [ "${bandsSheet:-0}" -eq 256 ] &&
			echo "$bandsFacing" | grep -q '^[0-9]* hull triangles, 0 facing into the solid' &&
			echo "$bandsFacing" | grep -q '^Other meshes and decals: 0 triangle(s) seen from the back' &&
			"$SHIPGEN" inspect "$WORK/plan/bands.SoH" 2>&1 | qgrep 'closed solid'; then
		pass=$((pass+1))
		echo "  ok    bands with no thickness are kept as a plain part seen from both sides, not lost ($bandsSheet triangles)"
	else
		fail=$((fail+1))
		echo "  FAIL  bands with no thickness are not kept as a plain part"
		grep -E 'Note: The (model|hull)' "$WORK/plan/bands.txt" | head -4
		echo "$bandsFacing" | tail -2
	fi
	"$SHIPGEN" plan-from-model "$WORK/plan/hollow.stl" "$WORK/plan/hollow.json" --length 160 > /dev/null 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/hollow.json" --out "$WORK/plan/hollow.SoH" --no-furnish > "$WORK/plan/hollow.txt" 2>&1
	cp "$WORK/plan/hollow.json" "$WORK/plan/hollow-fill.json"
	"$SHIPGEN" plan-tool "$WORK/plan/hollow-fill.json" set_settings '{"modelFillHollow":true}' > /dev/null 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/hollow-fill.json" --out "$WORK/plan/hollow-fill.SoH" --no-furnish > "$WORK/plan/hollow-fill.txt" 2>&1
	hollowFacing=$("$SHIPGEN" facing-check "$WORK/plan/hollow-fill.SoH" 2>&1)
	if grep -q 'open panels round its inside' "$WORK/plan/hollow.txt" && ! grep -q 'Fill hollow models' "$WORK/plan/hollow.txt" &&
			! grep -q 'fillHollow' "$WORK/plan/hollow.json" && grep -q '"fillHollow": true' "$WORK/plan/hollow-fill.json" &&
			grep -q 'Fill hollow models: the inside of the model was filled solid' "$WORK/plan/hollow-fill.txt" &&
			grep -q 'its own faces' "$WORK/plan/hollow-fill.txt" && ! grep -q 'open panels round its inside' "$WORK/plan/hollow-fill.txt" &&
			echo "$hollowFacing" | grep -q '^[0-9]* hull triangles, 0 facing into the solid' &&
			"$SHIPGEN" inspect "$WORK/plan/hollow-fill.SoH" 2>&1 | qgrep 'closed solid'; then
		pass=$((pass+1))
		echo "  ok    a hollow model uses the grid, and its own faces with 'fill hollow models'"
	else
		fail=$((fail+1))
		echo "  FAIL  fill hollow models"
		grep -hE 'Note: The (model|hull)|Fill hollow' "$WORK/plan/hollow.txt" "$WORK/plan/hollow-fill.txt" | head -6
		echo "$hollowFacing" | tail -2
	fi
	# A model of very many faces is thinned as it is read (the bound is
	# SHIPGEN_THIN_ABOVE here, a million faces otherwise), with a note; a
	# model under the bound is read as it was, with no note.
	SHIPGEN_THIN_ABOVE=6 SHIPGEN_THIN_TO=100 "$SHIPGEN" build-plan "$WORK/plan/frommodel.json" --out "$WORK/plan/thin.SoH" --no-furnish > "$WORK/plan/thin.txt" 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/frommodel.json" --out "$WORK/plan/thin-not.SoH" --no-furnish > "$WORK/plan/thin-not.txt" 2>&1
	if grep -q 'has 12 faces, more than 6: it was simplified to' "$WORK/plan/thin.txt" && grep -q '^Hull ' "$WORK/plan/thin.txt" &&
			"$SHIPGEN" inspect "$WORK/plan/thin.SoH" 2>&1 | qgrep 'closed solid' &&
			! grep -q 'it was simplified to' "$WORK/plan/thin-not.txt"; then
		pass=$((pass+1))
		echo "  ok    a model of too many faces is thinned as it is read, with a note"
	else
		fail=$((fail+1))
		echo "  FAIL  a huge model is not thinned"
		grep -hE 'simplified|^Hull ' "$WORK/plan/thin.txt" "$WORK/plan/thin-not.txt" | head -4
	fi
	# The model as the hull: the open test box's plan remembers the model,
	# and the hull is built from the model's sliced solid, closed.
	"$SHIPGEN" build-plan "$WORK/plan/open.json" --out "$WORK/plan/open-model.SoH" --no-furnish > "$WORK/plan/open-model.txt" 2>&1
	if grep -q '"asHull": true' "$WORK/plan/open.json" && grep -q 'The hull is the model openpanels.obj' "$WORK/plan/open-model.txt" &&
			"$SHIPGEN" inspect "$WORK/plan/open-model.SoH" 2>&1 | qgrep 'closed solid'; then
		pass=$((pass+1))
		echo "  ok    the hull of a plan from a model is the model itself, closed"
	else
		fail=$((fail+1))
		echo "  FAIL  the model is not the hull"
		grep -E '^Hull|model' "$WORK/plan/open-model.txt" | head -5
	fi
	# The model hull's shape is the user's choice: new plans are sharp (the
	# model's own edges and faces), and a plan set to smooth builds too; both
	# closed.
	sed 's/"sharp": true/"sharp": false/' "$WORK/plan/open.json" > "$WORK/plan/open-smooth.json"
	"$SHIPGEN" build-plan "$WORK/plan/open-smooth.json" --out "$WORK/plan/open-smooth.SoH" --no-furnish > "$WORK/plan/open-smooth.txt" 2>&1
	if grep -q '"sharp": true' "$WORK/plan/open.json" && ! grep -q '"sharp": true' "$WORK/plan/open-smooth.json" &&
			"$SHIPGEN" inspect "$WORK/plan/open-smooth.SoH" 2>&1 | qgrep 'closed solid' &&
			! cmp -s "$WORK/plan/open-model.SoH" "$WORK/plan/open-smooth.SoH"; then
		pass=$((pass+1))
		echo "  ok    the model hull can be sharp or smooth, as chosen"
	else
		fail=$((fail+1))
		echo "  FAIL  the model hull's shape is not the chosen one"
		grep -E '^Hull' "$WORK/plan/open-smooth.txt" | head -3
	fi
	# What a sharp model hull is built from (#15). The closed test box is used
	# with its own faces ("fit", the default): far fewer faces than the grid
	# route. With hull drawn by hand on a deck above it, "fit" goes back to
	# the grid and says why; "parts" keeps the box's own faces and builds the
	# drawn deck as a hull part of its own; "grid" always uses the grid.
	"$SHIPGEN" build-plan "$WORK/plan/frommodel.json" --out "$WORK/plan/own.SoH" --no-furnish > "$WORK/plan/own.txt" 2>&1
	cp "$WORK/plan/frommodel.json" "$WORK/plan/over.json"
	"$SHIPGEN" plan-tool "$WORK/plan/over.json" add_deck '{}' > /dev/null 2>&1
	overdeck=$(python3 -c "import json,sys; print(json.load(open(sys.argv[1]))['decks'])" "$WORK/plan/over.json")
	"$SHIPGEN" plan-tool "$WORK/plan/over.json" draw_hull "{\"deck\":$overdeck,\"x\":8,\"y\":2,\"sizeX\":8,\"sizeY\":4}" > /dev/null 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/over.json" --out "$WORK/plan/over-fit.SoH" --no-furnish > "$WORK/plan/over-fit.txt" 2>&1
	"$SHIPGEN" plan-tool "$WORK/plan/over.json" set_settings '{"modelHullFrom":"parts"}' > /dev/null 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/over.json" --out "$WORK/plan/over-parts.SoH" --no-furnish > "$WORK/plan/over-parts.txt" 2>&1
	# Joined (the Manifold library): what stands out is one closed surface with the model.
	"$SHIPGEN" plan-tool "$WORK/plan/over.json" set_settings '{"modelHullFrom":"joined"}' > /dev/null 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/over.json" --out "$WORK/plan/over-joined.SoH" --no-furnish > "$WORK/plan/over-joined.txt" 2>&1
	joinedHulls=$("$SHIPGEN" parts "$WORK/plan/over-joined.SoH" 2>&1 | grep -cE '^ +[0-9]+  Hull  [0-9]+ tris')
	"$SHIPGEN" plan-tool "$WORK/plan/over.json" set_settings '{"modelHullFrom":"parts"}' > /dev/null 2>&1
	sed 's/"sharp": true/"sharp": true, "hullFrom": "grid"/' "$WORK/plan/frommodel.json" > "$WORK/plan/grid.json"
	"$SHIPGEN" build-plan "$WORK/plan/grid.json" --out "$WORK/plan/grid.SoH" --no-furnish > "$WORK/plan/grid.txt" 2>&1
	if grep -q 'its own faces' "$WORK/plan/own.txt" && "$SHIPGEN" inspect "$WORK/plan/own.SoH" 2>&1 | qgrep 'closed solid' &&
			grep -q 'could not be the hull (hull is drawn outside the model' "$WORK/plan/over-fit.txt" &&
			grep -q 'built as hull parts of their own' "$WORK/plan/over-parts.txt" &&
			grep -q 'The hull is 2 parts' "$WORK/plan/over-parts.txt" &&
			! grep -q 'not inside the shaped hull' "$WORK/plan/over-parts.txt" &&
			grep -q '"hullFrom": "parts"' "$WORK/plan/over.json" &&
			grep -q 'faces before shaping' "$WORK/plan/grid.txt" && ! grep -q 'its own faces' "$WORK/plan/grid.txt" &&
			grep -q 'joined to it in one surface' "$WORK/plan/over-joined.txt" && [ "$joinedHulls" -eq 1 ] &&
			"$SHIPGEN" inspect "$WORK/plan/over-joined.SoH" 2>&1 | qgrep 'closed solid' &&
			! grep -q 'not inside the shaped hull' "$WORK/plan/over-joined.txt"; then
		pass=$((pass+1))
		echo "  ok    a sharp model hull from its own faces, with extra parts, joined, or from the grid, as chosen"
	else
		fail=$((fail+1))
		echo "  FAIL  the model hull is not built from what was chosen"
		grep -hE '^Hull|own faces|could not be|parts|not inside|before shaping' "$WORK/plan/own.txt" "$WORK/plan/over-fit.txt" \
				"$WORK/plan/over-parts.txt" "$WORK/plan/grid.txt" | head -12
	fi
	# The number of decks (slices) asked for sets the length: the box is a
	# quarter as high as it is long, so 6 decks make it 240 ft long.
	if "$SHIPGEN" plan-from-model "$HERE/testdata/testhull.stl" "$WORK/plan/decks.json" --decks 6 > "$WORK/plan/decks.txt" 2>&1 &&
			grep -q ', 6 decks;' "$WORK/plan/decks.txt" && grep -q 'the model is 240 ft long' "$WORK/plan/decks.txt"; then
		pass=$((pass+1))
		echo "  ok    the decks asked for set the length"
	else
		fail=$((fail+1))
		echo "  FAIL  the decks asked for do not set the length"
		grep -E 'decks' "$WORK/plan/decks.txt"
	fi
	# Fitted to the grid: the test box becomes a drawn plan
	# with an angular hull and no model hull, which with a few rooms builds
	# with no errors and few faces; the ellipsoid, 300 ft long, gets straight
	# lines on its decks and a closed hull under the face budget without
	# simplifying.
	"$SHIPGEN" plan-from-model "$HERE/testdata/testhull.stl" "$WORK/plan/gridfit.json" --length 120 --grid-fit > "$WORK/plan/gridfit.txt" 2>&1
	while IFS='|' read -r tool json; do
		"$SHIPGEN" plan-tool "$WORK/plan/gridfit.json" "$tool" "$json" >> "$WORK/plan/gridfit.txt" 2>&1
	done <<'CALLS'
add_room|{"type":"Hall","deck":2,"x":3,"sizeX":20,"sizeY":2,"centred":true}
add_room|{"type":"Engineering","deck":2,"x":3,"y":2,"sizeX":8,"sizeY":2}
add_room|{"type":"Crew Cabin","deck":2,"x":12,"y":6,"sizeX":8,"sizeY":2}
add_room|{"type":"Bridge","deck":2,"x":17,"y":2,"sizeX":6,"sizeY":2}
add_door|{"from":"Hall 1","to":"Engine Room 1"}
add_door|{"from":"Hall 1","to":"Crew Cabin 1"}
add_door|{"from":"Hall 1","to":"Bridge 1"}
add_station|{"type":"helm","room":"Bridge"}
CALLS
	"$SHIPGEN" build-plan "$WORK/plan/gridfit.json" --out "$WORK/plan/gridfit.SoH" > "$WORK/plan/gridfit-build.txt" 2>&1
	gffaces=$(sed -n 's/^Hull *: \([0-9]*\) faces.*/\1/p' "$WORK/plan/gridfit-build.txt")
	"$SHIPGEN" plan-from-model "$HERE/testdata/ellipsoid.obj" "$WORK/plan/gridfit-ell.json" --length 300 --grid-fit > "$WORK/plan/gridfit-ell.txt" 2>&1
	gflines=$(python3 -c "import json,sys; print(len(json.load(open(sys.argv[1])).get('lines', [])))" "$WORK/plan/gridfit-ell.json" 2>/dev/null)
	"$SHIPGEN" build-plan "$WORK/plan/gridfit-ell.json" --out "$WORK/plan/gridfit-ell.SoH" --no-furnish > "$WORK/plan/gridfit-ell-build.txt" 2>&1
	gfell=$(sed -n 's/^Hull *: \([0-9]*\) faces.*/\1/p' "$WORK/plan/gridfit-ell-build.txt")
	if grep -q 'Fitted to the grid:' "$WORK/plan/gridfit.txt" && grep -q '"hullStyle": "angular"' "$WORK/plan/gridfit.json" &&
			grep -q '"asHull": false' "$WORK/plan/gridfit.json" && grep -q 'Errors (0)' "$WORK/plan/gridfit-build.txt" &&
			[ -n "$gffaces" ] && [ "$gffaces" -le 200 ] &&
			"$SHIPGEN" inspect "$WORK/plan/gridfit.SoH" 2>&1 | qgrep 'closed solid' &&
			[ "${gflines:-0}" -gt 0 ] && [ -n "$gfell" ] && [ "$gfell" -le 5000 ] &&
			! grep -q 'simplified to' "$WORK/plan/gridfit-ell-build.txt" &&
			"$SHIPGEN" inspect "$WORK/plan/gridfit-ell.SoH" 2>&1 | qgrep 'closed solid'; then
		pass=$((pass+1))
		echo "  ok    a model fitted to the grid: $gffaces faces for the box, $gflines lines and $gfell faces for the ellipsoid"
	else
		fail=$((fail+1))
		echo "  FAIL  a model fitted to the grid"
		grep -hE 'Fitted|^Hull |Errors|simplified' "$WORK/plan/gridfit.txt" "$WORK/plan/gridfit-build.txt" \
				"$WORK/plan/gridfit-ell.txt" "$WORK/plan/gridfit-ell-build.txt" | head -10
	fi
	# The hull simplifier: an ellipsoid 300 ft long, rebuilt on the grid of
	# cubes, has more faces than the budget after the flat areas are merged
	# (9,144); it comes down to the budget of 5,000, closed, and rooms filling two decks right up to
	# the hull stay inside it. (Its own faces, the default since #15, are
	# under the budget already.)
	if command -v python3 >/dev/null 2>&1; then
		"$SHIPGEN" plan-from-model "$HERE/testdata/ellipsoid.obj" "$WORK/plan/ellipsoid.json" --length 300 > /dev/null 2>&1
		python3 "$HERE/testdata/add_rooms.py" "$WORK/plan/ellipsoid.json" "$WORK/plan/ellipsoid-rooms.json" > /dev/null
		"$SHIPGEN" plan-tool "$WORK/plan/ellipsoid-rooms.json" set_settings '{"modelHullFrom":"grid"}' > /dev/null 2>&1
		"$SHIPGEN" build-plan "$WORK/plan/ellipsoid-rooms.json" --out "$WORK/plan/ellipsoid.SoH" --no-furnish --faces 5000 > "$WORK/plan/ellipsoid.txt" 2>&1
		faces=$(sed -n 's/^Hull *: \([0-9]*\) faces.*/\1/p' "$WORK/plan/ellipsoid.txt")
		if grep -q 'simplified to' "$WORK/plan/ellipsoid.txt" && [ -n "$faces" ] && [ "$faces" -le 5000 ] &&
				"$SHIPGEN" inspect "$WORK/plan/ellipsoid.SoH" 2>&1 | qgrep 'closed solid' &&
				"$SHIPGEN" audit "$WORK/plan/ellipsoid.SoH" > "$WORK/plan/ellipsoid-audit.txt" 2>&1 &&
				grep -q 'Rooms outside the hull: none' "$WORK/plan/ellipsoid-audit.txt"; then
			pass=$((pass+1))
			echo "  ok    a hull over the budget is simplified to $faces faces, closed, with its rooms inside"
		else
			fail=$((fail+1))
			echo "  FAIL  the hull simplifier"
			grep -E '^Hull|simplified|still' "$WORK/plan/ellipsoid.txt"
			grep -E 'outside' "$WORK/plan/ellipsoid-audit.txt" | head -5
		fi
	else
		echo "  skip  the hull simplifier (needs python3)"
	fi
	# Windows that follow the hull: on the ellipsoid, a lounge's twenty
	# windows each take the hull's own triangles in front of them as glass,
	# cut to the window's outline, with a lining back to the room's wall.
	if command -v python3 >/dev/null 2>&1 && [ -f "$WORK/plan/ellipsoid.json" ]; then
		python3 "$HERE/testdata/add_windows.py" "$WORK/plan/ellipsoid.json" "$WORK/plan/hullwin.json" hull
		"$SHIPGEN" build-plan "$WORK/plan/hullwin.json" --out "$WORK/plan/hullwin.SoH" > "$WORK/plan/hullwin.txt" 2>&1
		"$SHIPGEN" parts "$WORK/plan/hullwin.SoH" > "$WORK/plan/hullwin-parts.txt" 2>&1
		if grep -q '^Hull windows : 20$' "$WORK/plan/hullwin.txt" && grep -q 'Errors (0)' "$WORK/plan/hullwin.txt" &&
				[ "$(grep -c '  Window  \[Lounge 1\]' "$WORK/plan/hullwin-parts.txt")" -eq 20 ] &&
				"$SHIPGEN" inspect "$WORK/plan/hullwin.SoH" 2>&1 | qgrep 'closed solid' &&
				"$SHIPGEN" audit "$WORK/plan/hullwin.SoH" 2>&1 | qgrep 'Rooms outside the hull: none'; then
			pass=$((pass+1))
			echo "  ok    windows on a model hull take the hull's own triangles as glass"
		else
			fail=$((fail+1))
			echo "  FAIL  windows following the hull"
			grep -E '^Hull windows|^Windows|Error' "$WORK/plan/hullwin.txt"
		fi
		# Merging the hull's cuts again turned its shading inwards: the game
		# lit such a ship from below.
		if "$SHIPGEN" facing-check "$WORK/plan/hullwin.SoH" 2>&1 | qgrep '^Hull shading: 0 triangle(s) lit from the inside'; then
			pass=$((pass+1))
			echo "  ok    a hull with windows set into it is lit from outside"
		else
			fail=$((fail+1))
			echo "  FAIL  a hull with windows set into it is lit from the inside"
		fi
		# Windows dragged out together (one row) are one window even without
		# joinWindows; a window of no row stays on its own.
		python3 - "$WORK/plan/hullwin.json" "$WORK/plan/winrow.json" <<'PY'
import json, sys
plan = json.load(open(sys.argv[1]))
plan.pop('windowStyle', None)
plan['joinWindows'] = False
for w in plan['windows']:
    w['row'] = 1 if w['y'] == 3 else 2
plan['windows'][-1].pop('row')
json.dump(plan, open(sys.argv[2], 'w'))
PY
		"$SHIPGEN" build-plan "$WORK/plan/winrow.json" --out "$WORK/plan/winrow.SoH" > "$WORK/plan/winrow.txt" 2>&1
		if grep -q '^Windows      : 3$' "$WORK/plan/winrow.txt" && grep -q 'Errors (0)' "$WORK/plan/winrow.txt"; then
			pass=$((pass+1))
			echo "  ok    windows dragged out together are one window"
		else
			fail=$((fail+1))
			echo "  FAIL  windows dragged out together"
			grep -E '^Windows|Error' "$WORK/plan/winrow.txt"
		fi
		# Each window can say how it is made: with the ship set to framed
		# windows, the ten marked "hull" follow the hull, the rest are framed.
		python3 - "$WORK/plan/hullwin.json" "$WORK/plan/winstyle.json" <<'PY'
import json, sys
plan = json.load(open(sys.argv[1]))
plan.pop('windowStyle', None)
for i, w in enumerate(plan['windows']):
    w['style'] = 'hull' if i < 10 else 'frame'
json.dump(plan, open(sys.argv[2], 'w'))
PY
		"$SHIPGEN" build-plan "$WORK/plan/winstyle.json" --out "$WORK/plan/winstyle.SoH" > "$WORK/plan/winstyle.txt" 2>&1
		if grep -q '^Hull windows : 10$' "$WORK/plan/winstyle.txt" && grep -q 'Errors (0)' "$WORK/plan/winstyle.txt" &&
				"$SHIPGEN" plan-flip "$WORK/plan/winstyle.json" "$WORK/plan/winstyle-turned.json" --clockwise >/dev/null 2>&1 &&
				[ "$(grep -o '"style": *"hull"' "$WORK/plan/winstyle-turned.json" | wc -l)" -eq 10 ]; then
			pass=$((pass+1))
			echo "  ok    each window follows the hull or has a frame, as set"
		else
			fail=$((fail+1))
			echo "  FAIL  window style per window"
			grep -E '^Hull windows|^Windows|Error' "$WORK/plan/winstyle.txt"
		fi
		# A livery colour on a model hull: a band six cells wide, painted red
		# and marked as a livery, comes out exactly as wide as drawn (30 ft,
		# y -15..15 in the game's axes) even when the hull is thinned to a
		# tight budget; the hull is cut along its edges.
		python3 - "$WORK/plan/ellipsoid.json" "$WORK/plan/livery.json" <<'PY'
import json, sys
def unrle(s):
    out = []
    for part in s.split(','):
        n, v = part.split('*'); out += [int(v)] * int(n)
    return out
def rle(a):
    parts = []; i = 0
    while i < len(a):
        j = i
        while j < len(a) and a[j] == a[i]: j += 1
        parts.append(f"{j-i}*{a[i]}"); i = j
    return ",".join(parts)
plan = json.load(open(sys.argv[1])); W = plan['width']
plan['palette'].append({"colour": "#c02020", "name": "Stripe", "theme": -1, "livery": True})
plan['maxFaces'] = 2000
for l in plan['layers']:
    p = unrle(l['paint'])
    for cy in range(plan['depth']):
        for cx in range(28, 34):
            for k in range(4): p[(cy * W + cx) * 4 + k] = 1
    l['paint'] = rle(p)
json.dump(plan, open(sys.argv[2], 'w'))
PY
		"$SHIPGEN" build-plan "$WORK/plan/livery.json" --out "$WORK/plan/livery.SoH" --no-furnish > "$WORK/plan/livery.txt" 2>&1
		liveryBox="$("$SHIPGEN" faces "$WORK/plan/livery.SoH" 1 --where 2>&1 | grep 'paint #ffc02020')"
		if grep -q 'Livery colours: the hull was cut' "$WORK/plan/livery.txt" && [ "$(sed -n 's/^Hull *: \([0-9]*\) faces.*/\1/p' "$WORK/plan/livery.txt")" -le 2000 ] &&
				grep -q ' y -15.00..15.00 ' <<< "$liveryBox"; then
			pass=$((pass+1))
			echo "  ok    a livery colour keeps its drawn edges on a thinned model hull"
		else
			fail=$((fail+1))
			echo "  FAIL  a livery colour on a model hull"
			grep -E '^Hull|Livery' "$WORK/plan/livery.txt"
			echo "$liveryBox"
		fi
		# A colour's finish (transparency, self-lit, polish, glow, effect)
		# goes onto every hull face painted in it, and survives a save.
		python3 - "$WORK/plan/livery.json" "$WORK/plan/finish.json" <<'PY'
import json, sys
plan = json.load(open(sys.argv[1]))
plan['palette'][0].update(shine=100, reflect=0.6)
plan['palette'][1].update(livery=False, opacity=0.4, selfLit=0.3, glow="#0055ff", effect=9)
json.dump(plan, open(sys.argv[2], 'w'))
PY
		"$SHIPGEN" build-plan "$WORK/plan/finish.json" --out "$WORK/plan/finish.SoH" --no-furnish > "$WORK/plan/finish.txt" 2>&1
		"$SHIPGEN" plan-flip "$WORK/plan/finish.json" "$WORK/plan/finish-saved.json" --clockwise > /dev/null 2>&1
		finishFaces="$("$SHIPGEN" faces "$WORK/plan/finish.SoH" 1 2>&1)"
		if grep -q 'shine 100  reflect 0.60  effect No Effect$' <<< "$finishFaces" &&
				grep -q 'opacity 0.40  self-lit 0.30  shine 0  reflect 0.00  effect Shield  glow #0055ff$' <<< "$finishFaces" &&
				python3 -c 'import json,sys; p=json.load(open(sys.argv[1]))["palette"]; sys.exit(0 if p[1].get("opacity")==0.4 and p[1].get("glow")=="#0055ff" and p[1].get("effect")==9 and p[0].get("reflect")==0.6 else 1)' "$WORK/plan/finish-saved.json"; then
			pass=$((pass+1))
			echo "  ok    a colour's finish (transparency, polish, glow, effect) is on its hull faces and saved"
		else
			fail=$((fail+1))
			echo "  FAIL  a colour's finish"
			echo "$finishFaces" | head -5
		fi
		# Ceiling windows by the triangle: following the hull, four cells and
		# two triangles make one outline whose glass is the hull's own; flat,
		# a whole cell, a half cell and one triangle are each cut. Looking up
		# the shaft to the hull's glass at a slant meets its walls (they were
		# missing, and the hull was seen through, 2026-11-07), straight up
		# the sky.
		python3 "$HERE/testdata/add_windows.py" "$WORK/plan/ellipsoid.json" "$WORK/plan/hullsky.json" "" skylights
		"$SHIPGEN" build-plan "$WORK/plan/hullsky.json" --out "$WORK/plan/hullsky.SoH" > "$WORK/plan/hullsky.txt" 2>&1
		"$SHIPGEN" parts "$WORK/plan/hullsky.SoH" > "$WORK/plan/hullsky-parts.txt" 2>&1
		if grep -q '^Ceiling wind.: 4 (1 following the hull)$' "$WORK/plan/hullsky.txt" && grep -q 'Errors (0)' "$WORK/plan/hullsky.txt" &&
				[ "$(grep -c '  Window  \[Lounge 1\]' "$WORK/plan/hullsky-parts.txt")" -eq 4 ] &&
				"$SHIPGEN" audit "$WORK/plan/hullsky.SoH" 2>&1 | qgrep 'Rooms outside the hull: none' &&
				"$SHIPGEN" sight "$WORK/plan/hullsky.SoH" 10.3 -7.3 33 0.25 0 1 | qgrep 'Hull \[Frame\]' &&
				"$SHIPGEN" sight "$WORK/plan/hullsky.SoH" 10.3 -7.3 33 0 0.3 1 | qgrep 'Hull \[Frame\]' &&
				"$SHIPGEN" sight "$WORK/plan/hullsky.SoH" 10.3 -7.3 33 0 0 1 | qgrep '^nothing'; then
			pass=$((pass+1))
			echo "  ok    ceiling windows by the triangle, following the hull or flat; the shaft up to the hull is walled"
		else
			fail=$((fail+1))
			echo "  FAIL  ceiling windows by the triangle"
			grep -E '^Ceiling|Error|ceiling window' "$WORK/plan/hullsky.txt"
		fi
	fi
	# A vehicle bay: five door edges side by side on the engine room's
	# starboard wall make one wide bay door, and a ground vehicle parking
	# spot goes on its floor.
	sed -e 's|^    "doors": \[$|    "doors": [ {"deck": 0, "side": 0, "x": 2, "y": 2}, {"deck": 0, "side": 0, "x": 3, "y": 2}, {"deck": 0, "side": 0, "x": 4, "y": 2}, {"deck": 0, "side": 0, "x": 5, "y": 2}, {"deck": 0, "side": 0, "x": 6, "y": 2},|' \
		-e 's|^    "parking": \[$|    "parking": [ {"deck": 0, "x": 4, "y": 8, "kind": "ground", "across": true}|' \
		"$WORK/plan/example.json" > "$WORK/plan/bay.json"
	"$SHIPGEN" build-plan "$WORK/plan/bay.json" --out "$WORK/plan/bay.SoH" > "$WORK/plan/bay.txt" 2>&1
	"$SHIPGEN" parts "$WORK/plan/bay.SoH" > "$WORK/plan/bay-parts.txt" 2>&1
	if grep -q '^Doors        : 4$' "$WORK/plan/bay.txt" && grep -q '^Parking      : 1$' "$WORK/plan/bay.txt" &&
			grep -q 'Errors (0)' "$WORK/plan/bay.txt" &&
			awk '/Hull Void  \[Hull Door\]  tied/{ for(i=1;i<=NF;i++) if($i=="y"){ split($(i+1),b,"\\.\\."); if(b[2]-b[1] > 20) wide=1 } } END{ exit wide?0:1 }' "$WORK/plan/bay-parts.txt"; then
		pass=$((pass+1))
		echo "  ok    neighbouring door edges make one wide bay door, with a vehicle parking spot"
	else
		fail=$((fail+1))
		echo "  FAIL  the bay door or the parking spot is wrong"
		grep -E '^(Doors|Parking)|Errors|Warning' "$WORK/plan/bay.txt" | head -5
	fi
	# A generic vehicle spot (the game's Vehicle Spot, part type 93, which
	# the engine here does not know): built as a ground spot and saved as
	# type 93 with the vehicle's commodity; an unknown vehicle is left out
	# with a warning.
	sed -e 's|^    "parking": \[$|    "parking": [ {"deck": 0, "x": 4, "y": 8, "kind": "vehicle", "vehicle": "DirtBike", "across": true}|' \
		"$WORK/plan/example.json" > "$WORK/plan/vehicle.json"
	sed -e 's|^    "parking": \[$|    "parking": [ {"deck": 0, "x": 4, "y": 8, "kind": "vehicle", "vehicle": "Hovercar", "across": true}|' \
		"$WORK/plan/example.json" > "$WORK/plan/vehicle-bad.json"
	"$SHIPGEN" build-plan "$WORK/plan/vehicle.json" --out "$WORK/plan/vehicle.SoH" > "$WORK/plan/vehicle.txt" 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/vehicle-bad.json" --out "$WORK/plan/vehicle-bad.SoH" > "$WORK/plan/vehicle-bad.txt" 2>&1
	"$SHIPGEN" parts "$WORK/plan/vehicle.SoH" > "$WORK/plan/vehicle-parts.txt" 2>&1
	if grep -q '^Vehicle spots: 1' "$WORK/plan/vehicle.txt" && grep -q 'Errors (0)' "$WORK/plan/vehicle.txt" &&
			grep -q 'vehicle spot (type 93)' "$WORK/plan/vehicle-parts.txt" &&
			! grep -q 'Ground Vehicle Parking Spot' "$WORK/plan/vehicle-parts.txt" &&
			grep -q 'Hovercar.*left out' "$WORK/plan/vehicle-bad.txt" && grep -q '^Parking      : 0$' "$WORK/plan/vehicle-bad.txt"; then
		pass=$((pass+1))
		echo "  ok    a generic vehicle spot is saved as part type 93; an unknown vehicle is left out"
	else
		fail=$((fail+1))
		echo "  FAIL  generic vehicle spot"
		grep -E '^(Parking|Vehicle)|Errors|Warning' "$WORK/plan/vehicle.txt" "$WORK/plan/vehicle-bad.txt" | head -5
	fi
	# Which way a parked vehicle faces (0.3.9): fore is stored as the game's
	# own Vehicle Spot tool stores it (turned 0), starboard a quarter turn the
	# other way.
	for f in fore starboard; do
		sed -e 's|^    "parking": \[$|    "parking": [ {"deck": 0, "x": 4, "y": 8, "kind": "vehicle", "vehicle": "DirtBike", "facing": "'$f'"}|' \
			"$WORK/plan/example.json" > "$WORK/plan/facing-$f.json"
		"$SHIPGEN" build-plan "$WORK/plan/facing-$f.json" --out "$WORK/plan/facing-$f.SoH" > /dev/null 2>&1
		"$SHIPGEN" parts "$WORK/plan/facing-$f.SoH" > "$WORK/plan/facing-$f.parts" 2>&1
	done
	if grep -q 'vehicle spot (type 93) for .* (commodity [0-9]*), turned 0 degrees' "$WORK/plan/facing-fore.parts" &&
			grep -q 'vehicle spot (type 93) for .* (commodity [0-9]*), turned -90 degrees' "$WORK/plan/facing-starboard.parts"; then
		pass=$((pass+1))
		echo "  ok    a vehicle spot faces the way picked, stored as the game's own tool stores it"
	else
		fail=$((fail+1))
		echo "  FAIL  vehicle spot facing"
		grep 'vehicle spot' "$WORK/plan/facing-fore.parts" "$WORK/plan/facing-starboard.parts" | head -3
	fi
	# A spacecraft landing spot: a 238 ft square that need not lie in a room;
	# a second one overlapping it is dropped, and the build warns that it
	# reaches past the small example's hull.
	sed -e 's|^    "parking": \[$|    "parking": [ {"deck": 0, "x": 4, "y": 4, "kind": "spacecraft"}, {"deck": 0, "x": 6, "y": 4, "kind": "spacecraft"}|' \
		"$WORK/plan/example.json" > "$WORK/plan/landing.json"
	"$SHIPGEN" build-plan "$WORK/plan/landing.json" --out "$WORK/plan/landing.SoH" > "$WORK/plan/landing.txt" 2>&1
	"$SHIPGEN" parts "$WORK/plan/landing.SoH" > "$WORK/plan/landing-parts.txt" 2>&1
	if grep -q '^Parking      : 1$' "$WORK/plan/landing.txt" && grep -q 'Errors (0)' "$WORK/plan/landing.txt" &&
			qgrep 'landing spot on deck 1 (238 ft square) reaches past' "$WORK/plan/landing.txt" &&
			[ "$(grep -c 'Spacecraft Parking Spot' "$WORK/plan/landing-parts.txt")" = 1 ]; then
		pass=$((pass+1))
		echo "  ok    a spacecraft landing spot, kept clear of another one"
	else
		fail=$((fail+1))
		echo "  FAIL  the spacecraft landing spot is wrong"
		grep -E '^Parking|Errors|landing|Spacecraft' "$WORK/plan/landing.txt" "$WORK/plan/landing-parts.txt" | head -5
	fi
	# A space vehicle launcher launches the way it faces, through a bay door
	# (its exit just past the hull there; without the door the build warns),
	# and a recovery runway runs 500 m out the way it faces (0.3.9).
	P="$WORK/plan/launch.json"
	"$SHIPGEN" plan-tool "$P" new_plan '{"sizeX":40,"sizeY":30,"decks":1,"cellFeet":5,"deckFeet":12}' --new > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$P" add_room '{"type":"Vehicle Bay","label":"Bay","deck":1,"x":4,"y":4,"sizeX":24,"sizeY":22}' > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$P" add_parking '{"kind":"launcher","room":"Bay","deck":1,"facing":"aft"}' > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$P" add_parking '{"kind":"space_vehicle","room":"Bay","deck":1}' > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$P" add_parking '{"kind":"recovery","room":"Bay","deck":1,"facing":"aft"}' > /dev/null 2>&1
	"$SHIPGEN" build-plan "$P" --out "$WORK/plan/launch-nodoor.SoH" > "$WORK/plan/launch-nodoor.txt" 2>&1
	"$SHIPGEN" plan-tool "$P" add_door '{"from":"Bay","to":"outside","side":"aft","width":10}' > /dev/null 2>&1
	"$SHIPGEN" build-plan "$P" --out "$WORK/plan/launch.SoH" > "$WORK/plan/launch.txt" 2>&1
	"$SHIPGEN" parts "$WORK/plan/launch.SoH" > "$WORK/plan/launch-parts.txt" 2>&1
	if qgrep 'launcher on deck 1 launches aft, but its room has no door' "$WORK/plan/launch-nodoor.txt" &&
			! grep -q 'launcher on deck 1' "$WORK/plan/launch.txt" && grep -q '^Launchers    : 1$' "$WORK/plan/launch.txt" &&
			grep -q '^Recovery     : 1$' "$WORK/plan/launch.txt" && grep -q 'Errors (0)' "$WORK/plan/launch.txt" &&
			grep -q 'Space Vehicle Launcher .*launches toward -0.0 -9[0-9]\.[0-9] ' "$WORK/plan/launch-parts.txt" &&
			grep -q '\(Space Vehicle Recovery System\|Runway\) .* y -16[0-9][0-9]\.[0-9]\.\.' "$WORK/plan/launch-parts.txt"; then
		pass=$((pass+1))
		echo "  ok    a launcher launches out through its bay door; a recovery runway runs 500 m out"
	else
		fail=$((fail+1))
		echo "  FAIL  launcher or recovery runway"
		grep -E '^(Launchers|Recovery)|launcher|Errors' "$WORK/plan/launch-nodoor.txt" "$WORK/plan/launch.txt" | head -5
		grep -E 'Launcher|Recovery' "$WORK/plan/launch-parts.txt" | head -3
	fi
	# The owner's flag and the empire's name on the hull: upright screens on
	# the side walls (they stand vertical: no extent in x on the sides).
	python3 - "$WORK/plan/example.json" "$WORK/plan/flag.json" <<'PYEOF' 2>/dev/null
import json, sys
d = json.load(open(sys.argv[1]))
d['emitters'] = [{"deck": 0, "x": 10, "y": 2, "side": 0, "kind": "flag", "size": 10},
                 {"deck": 0, "x": 10, "y": 13, "side": 2, "kind": "name", "size": 16}]
json.dump(d, open(sys.argv[2], 'w'), indent=1)
PYEOF
	if [ -f "$WORK/plan/flag.json" ]; then
		"$SHIPGEN" build-plan "$WORK/plan/flag.json" --out "$WORK/plan/flag.SoH" > "$WORK/plan/flag.txt" 2>&1
		"$SHIPGEN" parts "$WORK/plan/flag.SoH" > "$WORK/plan/flag-parts.txt" 2>&1
		if grep -q '^Markings     : 2$' "$WORK/plan/flag.txt" && grep -q 'Errors (0)' "$WORK/plan/flag.txt" &&
				awk '/Empire (Flag|Name)/{ for(i=1;i<=NF;i++){ if($i=="x"){ split($(i+1),b,"\\.\\."); if(b[2]-b[1] > 1) bad=1 } if($i=="z"){ split($(i+1),c,"\\.\\."); if(c[2]-c[1] < 3) bad=1 } } n++ } END{ exit (n==2 && !bad)?0:1 }' "$WORK/plan/flag-parts.txt"; then
			pass=$((pass+1))
			echo "  ok    an empire flag and name stand upright on the hull's sides"
		else
			fail=$((fail+1))
			echo "  FAIL  the empire flag or name is wrong"
			grep -E 'Markings|Errors' "$WORK/plan/flag.txt"; grep Empire "$WORK/plan/flag-parts.txt"
		fi
	else
		echo "  skip  empire flags (needs python3)"
	fi
	# Markings placed as decals are: the captain's name aimed at the starboard
	# side with a copy on port, and the flag aimed down onto the roof, flat on
	# it; and the ship's name from the decal command.
	python3 - "$WORK/plan/example.json" "$WORK/plan/mark.json" <<'PYEOF' 2>/dev/null
import json, sys
d = json.load(open(sys.argv[1]))
d['decals'] = [{"marking": "captain-name", "from": [1, 0, 0], "aim": [40, 0, 10], "width": 20, "sides": "both"},
               {"marking": "empire-flag", "from": [0, 0, 1], "aim": [0, 30, 0], "width": 10}]
json.dump(d, open(sys.argv[2], 'w'), indent=1)
PYEOF
	if [ -f "$WORK/plan/mark.json" ]; then
		"$SHIPGEN" build-plan "$WORK/plan/mark.json" --out "$WORK/plan/mark.SoH" > "$WORK/plan/mark.txt" 2>&1
		"$SHIPGEN" parts "$WORK/plan/mark.SoH" > "$WORK/plan/mark-parts.txt" 2>&1
		"$SHIPGEN" decal "$WORK/plan/mark.SoH" "$WORK/plan/mark2.SoH" ship-name --from port > "$WORK/plan/mark2.txt" 2>&1
		if grep -q '^Decals       : 3 ' "$WORK/plan/mark.txt" && grep -q 'Errors (0)' "$WORK/plan/mark.txt" &&
				[ "$(grep -c "Captain's Name  \[Decal Captain's name\]  .* x -" "$WORK/plan/mark-parts.txt")" -eq 1 ] &&
				[ "$(grep -c "Captain's Name  \[Decal Captain's name\]  .* x [0-9]" "$WORK/plan/mark-parts.txt")" -eq 1 ] &&
				awk '/Empire Flag  \[Decal/{ for(i=1;i<=NF;i++) if($i=="z"){ split($(i+1),c,"\\.\\."); if(c[2]-c[1] > .2) bad=1 } n++ } END{ exit (n==1 && !bad)?0:1 }' "$WORK/plan/mark-parts.txt" &&
				"$SHIPGEN" parts "$WORK/plan/mark2.SoH" 2>&1 | qgrep 'Spacecraft Name  \[Decal Ship name\]  .* x -'; then
			pass=$((pass+1))
			echo "  ok    flags and names placed as decals: aimed, on both sides, flat on a roof"
			check "markings placed as decals" "$WORK/plan/mark2.SoH"
		else
			fail=$((fail+1))
			echo "  FAIL  flags and names placed as decals"
			grep -E 'Decal|Errors' "$WORK/plan/mark.txt"; grep -E 'Decal' "$WORK/plan/mark-parts.txt"; cat "$WORK/plan/mark2.txt"
		fi
	fi
	# Effect density (#17): the game stores it as the effect intensity of
	# every vertex. A base coat with Life Support at density 0.5 gives 0.5 at
	# every vertex of every face with the effect, and a name the game does not
	# have is refused.
	cp "$WORK/plan/example.json" "$WORK/plan/density.json"
	"$SHIPGEN" plan-tool "$WORK/plan/density.json" set_paint '{"index":0,"effect":"Life Support","effectDensity":0.5}' > "$WORK/plan/density-tool.txt" 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/density.json" --out "$WORK/plan/density.SoH" > "$WORK/plan/density.txt" 2>&1
	"$SHIPGEN" faces "$WORK/plan/density.SoH" --where > "$WORK/plan/density-faces.txt" 2>&1
	if grep -q 'at density 0.5' "$WORK/plan/density-tool.txt" && grep -q '"effectDensity": 0.5' "$WORK/plan/density.json" &&
			grep -q 'effect Life Support .* intensity 0.50..0.50' "$WORK/plan/density-faces.txt" &&
			! grep 'effect Life Support' "$WORK/plan/density-faces.txt" | grep -v -q 'intensity 0.50..0.50' &&
			! "$SHIPGEN" plan-tool "$WORK/plan/density.json" set_paint '{"index":0,"effect":"Warp Core"}' > /dev/null 2>&1; then
		pass=$((pass+1))
		echo "  ok    effect density 0.5 on every vertex of the effect's faces"
		check "effect density" "$WORK/plan/density.SoH"
	else
		fail=$((fail+1))
		echo "  FAIL  effect density"
		cat "$WORK/plan/density-tool.txt"; grep -i 'effect' "$WORK/plan/density-faces.txt" | head
	fi
	# A turbolift: a "Turbo Lift" room on the same 2 by 2 cells of both decks,
	# with a wide door into the hall on deck 1 and a door into the bridge on
	# deck 2, is one lift car with a stop and a lift door on each deck. A car
	# 14 ft high pokes out of the top of the hull at its top stop: a warning.
	python3 - "$WORK/plan/example.json" "$WORK/plan/lift.json" "$WORK/plan/lift14.json" <<'PYEOF' 2>/dev/null
import json, sys
def dec(sv):
    out = []
    for tok in sv.split(','):
        n, v = tok.split('*'); out += [int(v)] * int(n)
    return out
def enc(a):
    out = []; i = 0
    while i < len(a):
        j = i
        while j < len(a) and a[j] == a[i]: j += 1
        out.append('%d*%d' % (j - i, a[i])); i = j
    return ','.join(out)
for target, car in ((sys.argv[2], 0), (sys.argv[3], 14)):
    d = json.load(open(sys.argv[1])); W = d['width']
    d['rooms'].append({"type": "Turbo Lift", "label": "Lift 1", "colour": "#808080"})
    if car: d['rooms'][-1]['carHeight'] = car
    li = len(d['rooms']) - 1
    for deck in (0, 1):
        r = dec(d['layers'][deck]['room'])
        for cx in (16, 17):
            for cy in (10, 11):
                for k in range(4): r[(cy * W + cx) * 4 + k] = li
        d['layers'][deck]['room'] = enc(r)
    d['doors'] += [{"deck": 0, "side": 0, "x": 16, "y": 10}, {"deck": 0, "side": 0, "x": 17, "y": 10},
                   {"deck": 1, "side": 1, "x": 17, "y": 10}]
    json.dump(d, open(target, 'w'), indent=1)
PYEOF
	if [ -f "$WORK/plan/lift.json" ]; then
		"$SHIPGEN" build-plan "$WORK/plan/lift.json" --out "$WORK/plan/lift.SoH" > "$WORK/plan/lift.txt" 2>&1
		"$SHIPGEN" parts "$WORK/plan/lift.SoH" > "$WORK/plan/lift-parts.txt" 2>&1
		"$SHIPGEN" crew-check "$WORK/plan/lift.SoH" > "$WORK/plan/lift-crew.txt" 2>&1
		"$SHIPGEN" build-plan "$WORK/plan/lift14.json" --out "$WORK/plan/lift14.SoH" > "$WORK/plan/lift14.txt" 2>&1
		if grep -q '^Lifts        : 1 (2 stops)$' "$WORK/plan/lift.txt" && grep -q 'Errors (0)' "$WORK/plan/lift.txt" &&
				grep -q 'Warnings (0)' "$WORK/plan/lift.txt" &&
				[ "$(grep -c '  Turbo Lift  \[Lift 1\]' "$WORK/plan/lift-parts.txt")" = 1 ] &&
				[ "$(grep -c 'Turbo Lift Door' "$WORK/plan/lift-parts.txt")" = 2 ] &&
				qgrep -E 'Crew routes +: ([0-9]+) of \1 ' "$WORK/plan/lift-crew.txt" &&
				grep -q 'Errors (0)' "$WORK/plan/lift14.txt" &&
				qgrep "car of turbolift 'Lift 1' (14.0 ft high) leaves the hull" "$WORK/plan/lift14.txt"; then
			pass=$((pass+1))
			echo "  ok    a turbolift: one car, a stop and a lift door on each deck"
		else
			fail=$((fail+1))
			echo "  FAIL  the turbolift is wrong"
			grep -E 'Lifts|Errors|Warning|lift' "$WORK/plan/lift.txt" "$WORK/plan/lift14.txt" | head -8
			grep -E 'Turbo' "$WORK/plan/lift-parts.txt" | head -4; grep 'Crew routes' "$WORK/plan/lift-crew.txt"
		fi
		# Tall doors (decksUp): "Open to Deck Below" rooms on deck 2 over the
		# hall's hull door and over both sides of the engine room door make
		# them two decks high; the third door has nothing open above it, so
		# asking it for a deck more is a warning and it stays one deck.
		python3 - "$WORK/plan/example.json" "$WORK/plan/tall.json" <<'PYEOF' 2>/dev/null
import json, sys
def dec(sv):
    out = []
    for tok in sv.split(','):
        n, v = tok.split('*'); out += [int(v)] * int(n)
    return out
def enc(a):
    out = []; i = 0
    while i < len(a):
        j = i
        while j < len(a) and a[j] == a[i]: j += 1
        out.append('%d*%d' % (j - i, a[i])); i = j
    return ','.join(out)
d = json.load(open(sys.argv[1])); W = d['width']
for label in ("Shaft 1", "Open A", "Open B"):
    d['rooms'].append({"type": "Open to Deck Below", "label": label, "colour": "#a0a0a0"})
s1, oa, ob = len(d['rooms']) - 3, len(d['rooms']) - 2, len(d['rooms']) - 1
r1 = dec(d['layers'][1]['room']); h1 = dec(d['layers'][1]['hull'])
for cx in (10, 11):
    for cy in (13, 14, 15):
        for k in range(4): r1[(cy * W + cx) * 4 + k] = s1; h1[(cy * W + cx) * 4 + k] = 1
for cy in (6, 7, 8):
    for k in range(4): r1[(cy * W + 7) * 4 + k] = oa; r1[(cy * W + 8) * 4 + k] = ob
d['layers'][1]['room'] = enc(r1); d['layers'][1]['hull'] = enc(h1)
for door in d['doors']: door['decksUp'] = 1
d['doors'].append({"deck": 0, "side": 2, "x": 11, "y": 15, "decksUp": 1})
json.dump(d, open(sys.argv[2], 'w'), indent=1)
PYEOF
		if [ -f "$WORK/plan/tall.json" ]; then
			"$SHIPGEN" build-plan "$WORK/plan/tall.json" --out "$WORK/plan/tall.SoH" > "$WORK/plan/tall.txt" 2>&1
			"$SHIPGEN" parts "$WORK/plan/tall.SoH" > "$WORK/plan/tall-parts.txt" 2>&1
			"$SHIPGEN" crew-check "$WORK/plan/tall.SoH" > "$WORK/plan/tall-crew.txt" 2>&1
			if grep -q 'Errors (0)' "$WORK/plan/tall.txt" &&
					[ "$(grep -c 'reaches up 0 decks, not 1' "$WORK/plan/tall.txt")" = 1 ] &&
					qgrep -E 'Hull Void +\[Hull Door\] +tied to .* z 0\.5\.\.20\.5' "$WORK/plan/tall-parts.txt" &&
					qgrep -E 'Room Void +\[Engine Room 1\] +tied to .* z 0\.5\.\.19\.0' "$WORK/plan/tall-parts.txt" &&
					qgrep -E 'Crew routes +: ([0-9]+) of \1 ' "$WORK/plan/tall-crew.txt"; then
				pass=$((pass+1))
				echo "  ok    tall doors reach up through decks open to the deck below, and only those"
			else
				fail=$((fail+1))
				echo "  FAIL  the tall doors are wrong"
				grep -E 'Errors|reaches up|Doors' "$WORK/plan/tall.txt" | head -5
				grep -E 'Door\]|Engine Room 1\] +tied' "$WORK/plan/tall-parts.txt" | head -6
			fi
		fi
		# A turbolift only works on one vertical axis: its stop on deck 2 moved
		# one cell over is a warning that says so.
		python3 - "$WORK/plan/lift.json" "$WORK/plan/lift-off.json" <<'PYEOF' 2>/dev/null
import json, sys
def dec(sv):
    out = []
    for tok in sv.split(','):
        n, v = tok.split('*'); out += [int(v)] * int(n)
    return out
def enc(a):
    out = []; i = 0
    while i < len(a):
        j = i
        while j < len(a) and a[j] == a[i]: j += 1
        out.append('%d*%d' % (j - i, a[i])); i = j
    return ','.join(out)
d = json.load(open(sys.argv[1])); W = d['width']; li = len(d['rooms']) - 1
r = dec(d['layers'][1]['room']); r0 = dec(d['layers'][0]['room'])
for cy in (10, 11):
    for k in range(4):
        r[(cy * W + 16) * 4 + k] = r0[(cy * W + 15) * 4 + k] if r0[(cy * W + 15) * 4 + k] != li else -1
        r[(cy * W + 18) * 4 + k] = li
d['layers'][1]['room'] = enc(r)
json.dump(d, open(sys.argv[2], 'w'), indent=1)
PYEOF
		"$SHIPGEN" build-plan "$WORK/plan/lift-off.json" --out "$WORK/plan/lift-off.SoH" > "$WORK/plan/lift-off.txt" 2>&1
		if qgrep "turbolift 'Lift 1' is drawn on other cells on deck 2 than on deck 1. A turbolift only works on one vertical axis" "$WORK/plan/lift-off.txt" &&
				! qgrep "only works on one vertical axis" "$WORK/plan/lift.txt"; then
			pass=$((pass+1))
			echo "  ok    a turbolift's stops off one vertical axis are a warning"
		else
			fail=$((fail+1))
			echo "  FAIL  turbolift axis check"
			grep -E 'lift|Lift' "$WORK/plan/lift-off.txt" | head -4
		fi
		# Back into a plan: the lift and the ladder come with it, and the ship
		# builds again with every crew route open.
		"$SHIPGEN" plan-from-blueprint "$WORK/plan/lift.SoH" "$WORK/plan/lift-back.json" > "$WORK/plan/lift-back.txt" 2>&1
		"$SHIPGEN" build-plan "$WORK/plan/lift-back.json" --out "$WORK/plan/lift-back.SoH" > "$WORK/plan/lift-back-build.txt" 2>&1
		"$SHIPGEN" crew-check "$WORK/plan/lift-back.SoH" > "$WORK/plan/lift-back-crew.txt" 2>&1
		if qgrep -E '[0-9]+ doors, 1 ladders, 1 lifts' "$WORK/plan/lift-back.txt" &&
				grep -q '^Lifts        : 1 (2 stops)$' "$WORK/plan/lift-back-build.txt" &&
				grep -q 'Errors (0)' "$WORK/plan/lift-back-build.txt" &&
				qgrep -E 'Crew routes +: ([0-9]+) of \1 ' "$WORK/plan/lift-back-crew.txt"; then
			pass=$((pass+1))
			echo "  ok    a blueprint with a turbolift and a ladder becomes a plan with both, and builds again"
		else
			fail=$((fail+1))
			echo "  FAIL  the turbolift or the ladder did not come back from the blueprint"
			grep -E 'From the blueprint|Lifts|Errors' "$WORK/plan/lift-back.txt" "$WORK/plan/lift-back-build.txt" | head -4
			grep 'Crew routes' "$WORK/plan/lift-back-crew.txt"
		fi
	else
		echo "  skip  turbolifts (needs python3)"
	fi
	# Doors in floors and ceilings: one over the example's ladder (the ladder's
	# path is then tied to it and no shaft is cut), and a 2 by 2 drag in the
	# crew quarters' ceiling that builds as one door and starts open, as does
	# the first wall door (both become standard doors, left open).
	python3 - "$WORK/plan/example.json" "$WORK/plan/hatch.json" <<'PYEOF' 2>/dev/null
import json, sys
d = json.load(open(sys.argv[1]))
d["hatches"] = [{"deck": 0, "x": 21, "y": 7, "row": 1}] + \
	[{"deck": 0, "x": x, "y": y, "row": 2, "open": True} for x in (18, 19) for y in (3, 4)]
d["doors"][0]["open"] = True
json.dump(d, open(sys.argv[2], "w"))
PYEOF
	if [ -f "$WORK/plan/hatch.json" ]; then
		"$SHIPGEN" build-plan "$WORK/plan/hatch.json" --out "$WORK/plan/hatch.SoH" > "$WORK/plan/hatch.txt" 2>&1
		"$SHIPGEN" parts "$WORK/plan/hatch.SoH" > "$WORK/plan/hatch-parts.txt" 2>&1
		"$SHIPGEN" inspect "$WORK/plan/hatch.SoH" > "$WORK/plan/hatch-inspect.txt" 2>&1
		"$SHIPGEN" crew-check "$WORK/plan/hatch.SoH" > "$WORK/plan/hatch-crew.txt" 2>&1
		if grep -q '^Floor doors  : 2$' "$WORK/plan/hatch.txt" && grep -q 'Errors (0)' "$WORK/plan/hatch.txt" &&
				qgrep -E 'Ladder Path +tied to [0-9]+ state 10' "$WORK/plan/hatch-parts.txt" &&
				[ "$(grep -c ' standard  states' "$WORK/plan/hatch-inspect.txt")" = 2 ] &&
				! qgrep 'only there while a door is open' "$WORK/plan/hatch-inspect.txt" &&
				qgrep -E 'Crew routes +: ([0-9]+) of \1 ' "$WORK/plan/hatch-crew.txt"; then
			pass=$((pass+1))
			echo "  ok    doors in floors and ceilings join per drag, tie a ladder under them, and doors can start open"
		else
			fail=$((fail+1))
			echo "  FAIL  doors in floors and ceilings"
			grep -E 'Floor doors|Errors|Error:' "$WORK/plan/hatch.txt" | head -4
			grep -E 'standard|only there' "$WORK/plan/hatch-inspect.txt" | head -4
			grep 'Crew routes' "$WORK/plan/hatch-crew.txt"
		fi
	else
		echo "  skip  doors in floors and ceilings (needs python3)"
	fi
	# Textured paint: the base coat a game texture (wrapped per face), the
	# stripe an image of one's own (from the side, a little colour over it).
	# Each gets a palette slot of its own and the faces painted with it are
	# in that slot; the image is made 256 pixels at most; it reads back.
	python3 - "$WORK/plan/example.json" "$WORK/plan/texpaint.json" "$WORK/plan/texpaint.png" <<'PYEOF' 2>/dev/null
import json, sys, zlib, struct
d = json.load(open(sys.argv[1]))
# A 300x300 PNG chequer without any library.
w = h = 300
raw = b''.join(b'\x00' + bytes((255 if ((x // 30 + y // 30) % 2) else 40) for x in range(w) for _ in range(3)) for y in range(h))
def chunk(t, data):
    return struct.pack('>I', len(data)) + t + data + struct.pack('>I', zlib.crc32(t + data) & 0xffffffff)
open(sys.argv[3], 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
                              chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))
d['palette'][0].update({'texture': 60, 'wrap': 'face', 'textureFeet': 10})
d['palette'][1].update({'textureFile': sys.argv[3], 'wrap': 'side', 'textureFeet': 30, 'tint': 0.2})
json.dump(d, open(sys.argv[2], 'w'), indent=1)
PYEOF
	if [ -f "$WORK/plan/texpaint.json" ]; then
		"$SHIPGEN" build-plan "$WORK/plan/texpaint.json" --out "$WORK/plan/texpaint.SoH" > "$WORK/plan/texpaint.txt" 2>&1
		"$SHIPGEN" faces "$WORK/plan/texpaint.SoH" > "$WORK/plan/texpaint-faces.txt" 2>&1
		"$SHIPGEN" plan-flip "$WORK/plan/texpaint.json" "$WORK/plan/texpaint-back.json" --turn > /dev/null 2>&1
		if grep -q 'Errors (0)' "$WORK/plan/texpaint.txt" && grep -q 'Textured paint: .* in 2 texture' "$WORK/plan/texpaint.txt" &&
				grep -q 'made smaller, to 256 by 256' "$WORK/plan/texpaint.txt" &&
				qgrep -E '^  slot 14: library texture 60$' "$WORK/plan/texpaint-faces.txt" &&
				qgrep -E '^  slot 13: .*image 256x256 texpaint.png' "$WORK/plan/texpaint-faces.txt" &&
				qgrep -E '^ +[0-9]+ x  slot 14 .*paint none' "$WORK/plan/texpaint-faces.txt" &&
				qgrep -E '^ +[0-9]+ x  slot 13 .*paint #33aa2828' "$WORK/plan/texpaint-faces.txt" &&
				python3 -c "import json,sys; p=json.load(open(sys.argv[1]))['palette']; sys.exit(0 if p[0]['texture']==60 and p[1]['wrap']=='side' and p[1]['tint']==0.2 and p[1]['textureFile'].endswith('texpaint.png') else 1)" "$WORK/plan/texpaint-back.json"; then
			pass=$((pass+1))
			echo "  ok    a colour painted with a game texture or an image of one's own, wrapped as chosen"
		else
			fail=$((fail+1))
			echo "  FAIL  textured paint"
			grep -E 'Textured|smaller|Errors|Error:|Warning' "$WORK/plan/texpaint.txt" | head -5
			grep -E 'slot 1[34]' "$WORK/plan/texpaint-faces.txt" | head -5
		fi
	else
		echo "  skip  textured paint (needs python3)"
	fi
	# A texture's repeat: once up the faces of its colour (a neon strip once
	# along the ship), moved up 3 ft: v spans exactly one repeat, from -3 ft
	# over the band's height. A height of its own and an offset along: v
	# spans the band's height over 20 ft, u moved 2 ft of 8. Both read back.
	python3 - "$WORK/plan/example.json" "$WORK/plan/texonce.json" "$WORK/plan/texheight.json" <<'PYEOF' 2>/dev/null
import json, sys
d = json.load(open(sys.argv[1]))
d['palette'][1].update({'textureFile': 'proc:neon_strip', 'wrap': 'side', 'textureFeet': 8, 'textureOnce': True,
                        'textureOffsetY': 3})
json.dump(d, open(sys.argv[2], 'w'), indent=1)
d['palette'][1].update({'textureOnce': False, 'textureHeightFeet': 20, 'textureOffsetX': 2})
json.dump(d, open(sys.argv[3], 'w'), indent=1)
PYEOF
	if [ -f "$WORK/plan/texonce.json" ]; then
		for t in texonce texheight; do
			"$SHIPGEN" build-plan "$WORK/plan/$t.json" --out "$WORK/plan/$t.SoH" > "$WORK/plan/$t.txt" 2>&1
			"$SHIPGEN" tris "$WORK/plan/$t.SoH" 1 --uv > "$WORK/plan/$t-tris.txt" 2>&1
			"$SHIPGEN" plan-flip "$WORK/plan/$t.json" "$WORK/plan/$t-back.json" --turn > /dev/null 2>&1
		done
		# The two builds have the same faces: v spans one repeat, from -3 ft;
		# then the band's height over 20 ft, and u is 2 ft of 8 less.
		spans() {
			python3 -c "
import re, sys
def read(name):
    z = []; u = []; v = []
    for l in open(name):
        if not l.startswith('slot 14'): continue
        for x, y, zz, uu, vv in re.findall(r'\(([-\d.]+) ([-\d.]+) ([-\d.]+) \| ([-\d.]+) ([-\d.]+)\)', l):
            z.append(float(zz)); u.append(float(uu)); v.append(float(vv))
    return z, u, v
z, u1, v1 = read(sys.argv[1])
_, u2, v2 = read(sys.argv[2])
h = max(z) - min(z)
ok = len(u1) == len(u2) > 0 and abs(max(v1) - min(v1) - 1) < .01 and abs(min(v1) + 3 / h) < .01
ok = ok and abs(max(v2) - min(v2) - h / 20) < .01 and all(abs(a - b - .25) < .002 for a, b in zip(u1, u2))
sys.exit(0 if ok else 1)" "$1" "$2"
		}
		if grep -q 'Errors (0)' "$WORK/plan/texonce.txt" && grep -q "Stripe' shows once up its faces" "$WORK/plan/texonce.txt" &&
				grep -q 'Errors (0)' "$WORK/plan/texheight.txt" && ! grep -q 'shows once' "$WORK/plan/texheight.txt" &&
				spans "$WORK/plan/texonce-tris.txt" "$WORK/plan/texheight-tris.txt" &&
				python3 -c "import json,sys; a=json.load(open(sys.argv[1]))['palette'][1]; b=json.load(open(sys.argv[2]))['palette'][1]; sys.exit(0 if a.get('textureOnce') is True and a.get('textureOffsetY')==3 and b.get('textureHeightFeet')==20 and b.get('textureOffsetX')==2 and 'textureOnce' not in b else 1)" "$WORK/plan/texonce-back.json" "$WORK/plan/texheight-back.json"; then
			pass=$((pass+1))
			echo "  ok    a texture repeats once up its colour's faces, or as high as asked, and moves by the offset"
		else
			fail=$((fail+1))
			echo "  FAIL  texture repeat height, offset and once"
			grep -E 'Textured|Errors|Error:' "$WORK/plan/texonce.txt" "$WORK/plan/texheight.txt" | head -6
		fi
	else
		echo "  skip  texture repeat height and once (needs python3)"
	fi
	# Camouflage: a procedural kind of its own, seamless like the rest.
	"$SHIPGEN" proctex camo "$WORK/plan/camo.png" > "$WORK/plan/camo.txt" 2>&1
	sed -e 's|"textureFile": "proc:neon_strip"|"textureFile": "proc:camo"|' "$WORK/plan/texheight.json" > "$WORK/plan/camo.json" 2>/dev/null
	"$SHIPGEN" build-plan "$WORK/plan/camo.json" --out "$WORK/plan/camo.SoH" > "$WORK/plan/camo-build.txt" 2>&1
	"$SHIPGEN" faces "$WORK/plan/camo.SoH" > "$WORK/plan/camo-faces.txt" 2>&1
	if [ -s "$WORK/plan/camo.png" ] && grep -q '^proc:camo;' "$WORK/plan/camo.txt" &&
			grep -q 'Errors (0)' "$WORK/plan/camo-build.txt" && qgrep -E '^  slot 14: .*image 256x256 camo-1.png' "$WORK/plan/camo-faces.txt"; then
		pass=$((pass+1))
		echo "  ok    camouflage is a procedural texture"
	else
		fail=$((fail+1))
		echo "  FAIL  camouflage procedural texture"
		cat "$WORK/plan/camo.txt" | head -3; grep -E 'slot 14|Errors' "$WORK/plan/camo-faces.txt" "$WORK/plan/camo-build.txt" | head -3
	fi
	# Texture compression (#26): a colour's image stored as 256 colours, the
	# plan's other images as two colours; read back from the blueprint in
	# those formats. The CLI says what the game reads back.
	"$SHIPGEN" texcompress proc:camo 256 "$WORK/plan/tc-256.png" > "$WORK/plan/tc-256.txt" 2>&1
	"$SHIPGEN" texcompress proc:camo 2-flat "$WORK/plan/tc-2.png" > "$WORK/plan/tc-2.txt" 2>&1
	sed -e 's|"textureFile": "proc:camo"|"textureFile": "proc:camo", "textureCompression": "256"|' "$WORK/plan/camo.json" > "$WORK/plan/tc.json" 2>/dev/null
	"$SHIPGEN" build-plan "$WORK/plan/tc.json" --out "$WORK/plan/tc.SoH" > "$WORK/plan/tc-build.txt" 2>&1
	"$SHIPGEN" faces "$WORK/plan/tc.SoH" > "$WORK/plan/tc-faces.txt" 2>&1
	if grep -q 'stored:   256 x 256, palette of .* 8 bits a pixel, 64 KB' "$WORK/plan/tc-256.txt" &&
			grep -q 'stored:   256 x 256, 2 colours, 1 bit a pixel, 8.0 KB' "$WORK/plan/tc-2.txt" &&
			! grep -q 'format changed' "$WORK/plan/tc-256.txt" "$WORK/plan/tc-2.txt" &&
			grep -q 'Errors (0)' "$WORK/plan/tc-build.txt" && grep -q 'Textures stored compressed: 64 KB instead of 256 KB' "$WORK/plan/tc-build.txt" &&
			qgrep -E '^  slot 14: .*image 256x256 camo-1.png \(8-bit, [0-9]+ colours\)' "$WORK/plan/tc-faces.txt" &&
			qgrep -E '^  slot 14: .*image 256x256 camo-1.png$' "$WORK/plan/camo-faces.txt"; then
		pass=$((pass+1))
		echo "  ok    texture compression: 256 colours and 2 colours stored and read back so"
	else
		fail=$((fail+1))
		echo "  FAIL  texture compression"
		cat "$WORK/plan/tc-256.txt" "$WORK/plan/tc-2.txt" | head -8; grep -E 'slot 14|Errors|Textures stored' "$WORK/plan/tc-faces.txt" "$WORK/plan/tc-build.txt" | head -4
	fi
	# Images past the game designer's 256 px (the game keeps them in a loaded
	# blueprint): a 512 px image kept at 512 with textureMaxSide, made 256
	# without it, and stored as 256 colours.
	"$SHIPGEN" proctex panels "$WORK/plan/big.png" --tiled > /dev/null 2>&1
	sed -e "s|\"textureFile\": \"proc:camo\"|\"textureFile\": \"$WORK/plan/big.png\", \"textureMaxSide\": 1024, \"textureCompression\": \"256\"|" "$WORK/plan/camo.json" > "$WORK/plan/big.json" 2>/dev/null
	sed -e "s|\"textureFile\": \"proc:camo\"|\"textureFile\": \"$WORK/plan/big.png\"|" "$WORK/plan/camo.json" > "$WORK/plan/small.json" 2>/dev/null
	"$SHIPGEN" build-plan "$WORK/plan/big.json" --out "$WORK/plan/big.SoH" > "$WORK/plan/big-build.txt" 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/small.json" --out "$WORK/plan/small.SoH" > "$WORK/plan/small-build.txt" 2>&1
	"$SHIPGEN" faces "$WORK/plan/big.SoH" > "$WORK/plan/big-faces.txt" 2>&1
	"$SHIPGEN" faces "$WORK/plan/small.SoH" > "$WORK/plan/small-faces.txt" 2>&1
	if qgrep -E '^  slot 14: .*image 512x512 big.png \(8-bit' "$WORK/plan/big-faces.txt" &&
			qgrep -E '^  slot 14: .*image 256x256 big.png$' "$WORK/plan/small-faces.txt" &&
			grep -q "makes it 256 pixels at most when it loads" "$WORK/plan/big-build.txt" &&
			grep -q 'Errors (0)' "$WORK/plan/big-build.txt"; then
		pass=$((pass+1))
		echo "  ok    an image past 256 px is kept at the side asked for, and made 256 px without it"
	else
		fail=$((fail+1))
		echo "  FAIL  image side past 256 px"
		grep -E 'slot 14|Errors' "$WORK/plan/big-faces.txt" "$WORK/plan/small-faces.txt" "$WORK/plan/big-build.txt" | head -5
	fi
	# Wayfinding (#29): direction signs and deck plans by the lifts and
	# ladders of a generated ship, their pictures in one slot.
	mkdir -p "$WORK/way"
	"$SHIPGEN" generate-plan "$WORK/way/ship.json" --kind ship --seed 5 --tries 1 --builds 0 --console lcars > /dev/null 2>&1
	python3 -c 'import json, sys; d = json.load(open(sys.argv[1])); d.update(directionSigns=True, deckPlans=True); json.dump(d, open(sys.argv[2], "w"))' "$WORK/way/ship.json" "$WORK/way/signs.json" 2>/dev/null
	"$SHIPGEN" build-plan "$WORK/way/signs.json" --out "$WORK/way/signs.SoH" > "$WORK/way/build.txt" 2>&1
	"$SHIPGEN" faces "$WORK/way/signs.SoH" > "$WORK/way/faces.txt" 2>&1
	if grep -qE 'Wayfinding \(texture slot [0-9]+\): [1-9][0-9]* direction sign\(s\), [1-9][0-9]* deck plan\(s\)' "$WORK/way/build.txt" &&
			grep -q 'Errors (0)' "$WORK/way/build.txt" && grep -q '\[Deck Sign 1\]' "$WORK/way/faces.txt" &&
			grep -q '\[Deck Plan 1\]' "$WORK/way/faces.txt"; then
		pass=$((pass+1))
		echo "  ok    direction signs and deck plans by the lifts and ladders"
	else
		fail=$((fail+1))
		echo "  FAIL  wayfinding signs"
		grep -E 'Wayfinding|Errors' "$WORK/way/build.txt" | head -3
	fi
	# Generated plans have them already; a building's point to its exits, a
	# ship's to places on other decks, and branching halls get hanging ones.
	"$SHIPGEN" generate-plan "$WORK/way/bld.json" --kind building --seed 4 --tries 1 --builds 0 > /dev/null 2>&1
	"$SHIPGEN" build-plan "$WORK/way/bld.json" --out "$WORK/way/bld.SoH" > "$WORK/way/bld-build.txt" 2>&1
	"$SHIPGEN" generate-plan "$WORK/way/branch.json" --kind ship --seed 9 --tries 1 --builds 0 > /dev/null 2>&1
	SHIPGEN_SAVE_WAYFINDING="$WORK/way/ship-atlas.png" "$SHIPGEN" build-plan "$WORK/way/branch.json" --out "$WORK/way/ship.SoH" > "$WORK/way/ship-build.txt" 2>&1
	"$SHIPGEN" faces "$WORK/way/ship.SoH" > "$WORK/way/ship-faces.txt" 2>&1
	"$SHIPGEN" generate-plan "$WORK/way/none.json" --kind ship --seed 5 --tries 1 --builds 0 --no-signs > /dev/null 2>&1
	if grep -qE 'Wayfinding \(texture slot [0-9]+\): [1-9][0-9]* direction sign' "$WORK/way/bld-build.txt" &&
			grep -q 'Errors (0)' "$WORK/way/bld-build.txt" && grep -q '\[Hall Sign ' "$WORK/way/ship-faces.txt" &&
			grep -q 'hanging sign(s) where halls branch' "$WORK/way/ship-build.txt" && test -s "$WORK/way/ship-atlas.png" &&
			test -s "$WORK/way/none.json" && grep -q '"directionSigns": false' "$WORK/way/none.json"; then
		pass=$((pass+1))
		echo "  ok    generated plans get signs (buildings too, hanging ones where halls branch); --no-signs leaves them out"
	else
		fail=$((fail+1))
		echo "  FAIL  generated plans' signs"
		grep -hE 'Wayfinding|Errors' "$WORK/way/bld-build.txt" "$WORK/way/ship-build.txt" | head -4
	fi
	# Holographic displays (#28): a holographic bridge gets them from the
	# generator; "many" puts six on the bridge walls, see-through and lit,
	# each over an emitter bar.
	"$SHIPGEN" generate-plan "$WORK/way/holo.json" --kind ship --seed 5 --tries 1 --builds 0 --console holographic > /dev/null 2>&1
	sed -e 's|"holoDisplays": "few"|"holoDisplays": "many"|' -e 's|"holoMap": "none"|"holoMap": "both"|' "$WORK/way/holo.json" > "$WORK/way/holo-many.json" 2>/dev/null
	# (The generator's own tables away, for the build's pads.)
	"$SHIPGEN" plan-tool "$WORK/way/holo-many.json" remove_items '{"what":"holograms"}' > /dev/null 2>&1
	"$SHIPGEN" build-plan "$WORK/way/holo-many.json" --out "$WORK/way/holo.SoH" > "$WORK/way/holo-build.txt" 2>&1
	"$SHIPGEN" faces "$WORK/way/holo.SoH" > "$WORK/way/holo-faces.txt" 2>&1
	if grep -q '"holoDisplays": "few"' "$WORK/way/holo.json" && grep -q 'Holographic displays: 6 on the bridge' "$WORK/way/holo-build.txt" &&
			grep -q 'Errors (0)' "$WORK/way/holo-build.txt" &&
			[ "$(grep -c '\[Holo Emitter ' "$WORK/way/holo-faces.txt")" = 6 ] &&
			grep -A2 '\[Holo [0-9]' "$WORK/way/holo-faces.txt" | grep -q 'opacity 0.50  self-lit 1.00'; then
		pass=$((pass+1))
		echo "  ok    holographic displays on the bridge walls, see-through and lit, over their emitters"
	else
		fail=$((fail+1))
		echo "  FAIL  holographic displays"
		grep -hE 'Holographic|Errors' "$WORK/way/holo-build.txt" | head -3
	fi
	# Live displays (livedisplay.h): each holographic display is marked by name
	# for a hook in the client, one of each kind, its screen one 4 x 2.67 ft
	# rectangle, and the two hologram pads level, facing up, at least 3 ft; the
	# console style (7: holographic) is in the mark. The names are ones the game takes (30 characters, no : and such).
	"$SHIPGEN" displays "$WORK/way/holo.SoH" > "$WORK/way/displays.txt" 2>&1; displays_ok=$?
	if [ "$displays_ok" = 0 ] && grep -q '^Live displays: 8$' "$WORK/way/displays.txt" &&
			[ "$(grep -oE '#osd1-[a-z]+-7\]' "$WORK/way/displays.txt" | LC_ALL=C sort -u | tr -d '\n')" = '#osd1-damage-7]#osd1-ftl-7]#osd1-nav-7]#osd1-navmap-7]#osd1-sensmap-7]#osd1-ship-7]#osd1-status-7]#osd1-tactical-7]' ] &&
			[ "$(grep -c ' v1  4.00 x 2.67 ft ' "$WORK/way/displays.txt")" = 6 ] &&
			[ "$(grep -cE 'map  *v1  [34]\.[05]0 x [34]\.[05]0 ft .*facing \(-?0\.00 -?0\.00 1\.00\)' "$WORK/way/displays.txt")" = 2 ] &&
			! grep -qE '\[([^]]{31,}|[^]]*[:/!|%<>&][^]]*)\]' "$WORK/way/displays.txt"; then
		pass=$((pass+1))
		echo "  ok    holographic displays and hologram pads marked for live data: every kind, whole screens, names the game takes"
	else
		fail=$((fail+1))
		echo "  FAIL  live display marks"
		head -9 "$WORK/way/displays.txt"
	fi
	# A pad's hologram on a table (the pad on its top, nobody's walk path
	# under it) or floating halfway up (the mark's -z, tenths of a foot).
	sed -e 's|"holoNavPlace": "floor"|"holoNavPlace": "table"|' -e 's|"holoSensorPlace": "floor"|"holoSensorPlace": "floating"|' "$WORK/way/holo-many.json" > "$WORK/way/holo-table.json"
	"$SHIPGEN" build-plan "$WORK/way/holo-table.json" --out "$WORK/way/holo-table.SoH" > "$WORK/way/holo-table.txt" 2>&1
	"$SHIPGEN" displays "$WORK/way/holo-table.SoH" > "$WORK/way/holo-table-displays.txt" 2>&1; displays_ok=$?
	"$SHIPGEN" facing-check "$WORK/way/holo-table.SoH" > "$WORK/way/holo-table-facing.txt" 2>&1
	if [ "$displays_ok" = 0 ] && grep -q 'Errors (0)' "$WORK/way/holo-table.txt" &&
			grep -q 'Hologram pads: 2 on the bridge, 1 on a table, 1 with its hologram floating' "$WORK/way/holo-table.txt" &&
			grep -qE 'floating [0-9.]+ ft up  \[Holo [0-9]+ #osd1-sensmap-7-z[0-9]{2,3}\]' "$WORK/way/holo-table-displays.txt" &&
			grep -qE '#osd1-navmap-7\]' "$WORK/way/holo-table-displays.txt" &&
			grep -q 'Other meshes and decals: 0 triangle' "$WORK/way/holo-table-facing.txt" &&
			python3 - "$WORK/way/holo-table-displays.txt" <<'PY'
import re, sys
z = {m[1]: float(m[2]) for m in re.finditer(r'(navmap|sensmap) .*?ll \(\S+ \S+ (\S+)\)', open(sys.argv[1]).read())}
assert abs(z['navmap'] - z['sensmap'] - 2.7) < .02, z
PY
	then
		pass=$((pass+1))
		echo "  ok    a hologram pad on a table, and one whose hologram floats"
	else
		fail=$((fail+1))
		echo "  FAIL  hologram pads on a table or floating"
		grep -hE 'Hologram|Errors' "$WORK/way/holo-table.txt" | head -3; head -9 "$WORK/way/holo-table-displays.txt"
	fi
	# The hull type, and a type of its own for each FTL drive and weapon bay
	# placed by hand (the user, 2026-12-28); read back from the blueprint.
	MD="$WORK/way/modules"
	"$SHIPGEN" generate-plan "$MD.json" --kind ship --style cruiser --seed 3 --tries 1 --builds 0 > /dev/null 2>&1
	python3 - "$MD.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
d['stations'] = [s for s in d.get('stations', []) if s['type'] not in ('engineer', 'firecontrol')]
json.dump(d, open(sys.argv[1], 'w'))
PY
	for args in 'set_settings {"hullType":"submersible","ftlDrive":"warp4"}' \
			'add_station {"type":"engineer","room":"Engine Room 1","count":2}' \
			'add_station {"type":"firecontrol","room":"Bridge 1","count":2,"module":261}' \
			'edit_station {"type":"engineer","number":2,"module":"wormhole-p"}' \
			'edit_station {"type":"firecontrol","number":2,"module":254}' 'get_plan {}'; do
		"$SHIPGEN" plan-tool "$MD.json" "${args%% *}" "${args#* }" 2>&1
	done > "$MD.tools.txt"
	"$SHIPGEN" build-plan "$MD.json" --out "$MD.SoH" > "$MD.txt" 2>&1
	"$SHIPGEN" parts "$MD.SoH" > "$MD.parts.txt" 2>&1
	"$SHIPGEN" plan-from-blueprint "$MD.SoH" "$MD.back.json" > "$MD.back.txt" 2>&1
	"$SHIPGEN" plan-tool "$MD.json" edit_station '{"type":"engineer","number":7,"module":"warp2"}' > "$MD.none.txt" 2>&1
	if grep -q 'FTL drive 1 (deck [0-9]*): the plan.s own; FTL drive 2 (deck [0-9]*): Wormhole P' "$MD.tools.txt" &&
			grep -q '^Hull type: Submersible' "$MD.tools.txt" && grep -q 'Errors (0)' "$MD.txt" &&
			"$SHIPGEN" stats "$MD.SoH" 2>&1 | qgrep -i 'submersible' &&
			[ "$(sed -n 's/.*Engineer.*module \([^ ]*\).*/\1/p' "$MD.parts.txt" | sort -u | wc -l)" = 2 ] &&
			[ "$(sed -n 's/.*Fire Control.*module \([^ ]*\).*/\1/p' "$MD.parts.txt" | sort | tr '\n' ' ')" = "Unknown:254 Unknown:261 " ] &&
			grep -q '"streamline": "submersible"' "$MD.back.json" &&
			grep -q '"ftl": "warp4"' "$MD.back.json" && grep -qE '"fireControlModule": (254|261)' "$MD.back.json" && grep -q 'No engineer station placed by hand has number 7' "$MD.none.txt"; then
		pass=$((pass+1))
		echo "  ok    the hull type, and each FTL drive and weapon bay with a type of its own"
	else
		fail=$((fail+1))
		echo "  FAIL  hull type or module types"
		tail -20 "$MD.tools.txt"; grep -E 'Engineer|Fire Control' "$MD.parts.txt"; grep '"streamline"\|"ftl"' "$MD.back.json"; cat "$MD.none.txt"
	fi
	# Generated ships have one bridge with every station but the medic's and
	# the transporter's, and room for the hologram tables (the user,
	# 2026-12-28); each a normal item, clear of the others.
	oneBridge=1
	for st in wedge freighter corvette; do
		"$SHIPGEN" generate-plan "$WORK/way/bridge-$st.json" --kind ship --style $st --seed 1 --tries 1 --builds 0 > "$WORK/way/bridge-$st.gen" 2>&1 || oneBridge=0
		"$SHIPGEN" build-plan "$WORK/way/bridge-$st.json" --out "$WORK/way/bridge-$st.SoH" > "$WORK/way/bridge-$st.txt" 2>&1
		"$SHIPGEN" parts "$WORK/way/bridge-$st.SoH" > "$WORK/way/bridge-$st.parts" 2>&1
		grep -q 'Errors (0)' "$WORK/way/bridge-$st.txt" && grep -q 'Hologram pads: 2, 2 on a table' "$WORK/way/bridge-$st.txt" || oneBridge=0
		"$SHIPGEN" path-check "$WORK/way/bridge-$st.SoH" 2>&1 | qgrep ' in 1 network(s)' || oneBridge=0
		python3 - "$WORK/way/bridge-$st.json" "$WORK/way/bridge-$st.parts" <<'PY' || oneBridge=0
import json, math, re, sys
d = json.load(open(sys.argv[1]))
bridge = [i for i, r in enumerate(d['rooms']) if r['type'] == 'Bridge'][0]
def room(s):
    cells = []
    for part in d['layers'][s['deck']]['room'].split(','):
        if part:
            n, v = part.split('*'); cells += [int(v)] * int(n)
    return cells[(int(s['y']) * d['width'] + int(s['x'])) * 4]
assert all(room(s) == bridge for s in d['stations'])
built = re.findall(r'^\s*\d+\s+(.+?) Station ', open(sys.argv[2]).read(), re.M)
# (A gunner's station is of another kind: the turret's own seat.)
assert len([b for b in built if b not in ('Medic', 'Transporter')]) == len([s for s in d['stations'] if s['type'] != 'gunner']), built
assert sum(r['type'] == 'Bridge' for r in d['rooms']) == 1
c, holos, st = d['cellFeet'], d['holograms'], d['stations']
assert sorted(h['kind'] for h in holos) == ['nav', 'sensors'] and all(h['place'] == 'table' and h['size'] >= 3 for h in holos)
for h in holos:
    for s in st:
        assert s['deck'] != h['deck'] or math.hypot(s['x'] - h['x'], s['y'] - h['y']) * c > h['size'] / 2 + 1, (h, s)
PY
	done
	if [ $oneBridge = 1 ]; then
		pass=$((pass+1))
		echo "  ok    generated ships: one bridge with every station but the medic's and the transporter's, and two hologram tables"
	else
		fail=$((fail+1))
		echo "  FAIL  the generated ships' bridge"
		grep -h 'The bridge' "$WORK"/way/bridge-*.gen; grep -h 'Errors\|Hologram' "$WORK"/way/bridge-*.txt
	fi
	# Holograms placed by hand, with a size of their own, in any room: their
	# size held under the ceiling, the build's own of that kind left out, and
	# they turn and mirror with the plan and go with their room.
	HH="$WORK/way/hand-holo"
	cp "$WORK/way/bridge-freighter.json" "$HH.json"
	for args in 'remove_items {"what":"holograms"}' 'add_hologram {"room":"Bridge 1","kind":"nav","size":3}' \
			'add_hologram {"room":"Engine Room 1","kind":"sensors","place":"floor","size":2.5}' 'set_settings {"holoMap":"both"}' 'get_plan {}' \
			'add_hologram {"room":"Bridge 1","kind":"damage","place":"floating","size":4}' \
			'add_hologram {"room":"Bridge 1","size":25}' 'add_hologram {"deck":1,"x":-5,"y":-5}'; do
		"$SHIPGEN" plan-tool "$HH.json" "${args%% *}" "${args#* }" 2>&1
	done > "$HH.tools.txt"
	"$SHIPGEN" build-plan "$HH.json" --out "$HH.SoH" > "$HH.txt" 2>&1
	"$SHIPGEN" displays "$HH.SoH" > "$HH.displays.txt" 2>&1
	cp "$HH.json" "$HH.less.json"
	"$SHIPGEN" plan-tool "$HH.less.json" remove_room '{"room":"Engine Room 1"}' > /dev/null 2>&1
	if grep -q 'Holograms placed by hand (add_hologram): star map 3 ft on a table .*; sensors 2.5 ft on the floor' "$HH.tools.txt" &&
			grep -q 'leaves room for a hologram of' "$HH.tools.txt" && grep -q 'floor of one room; that place is not' "$HH.tools.txt" &&
			grep -q 'Errors (0)' "$HH.txt" && grep -q 'Hologram pads: 3, 1 on a table, 1 with' "$HH.txt" && grep -q 'damagemap .*floating' "$HH.displays.txt" &&
			[ "$(grep -c '"kind": "sensors"' "$HH.json")" = 1 ] && [ "$(grep -c '"kind": "sensors"' "$HH.less.json")" = 0 ]; then
		pass=$((pass+1))
		echo "  ok    holograms placed by hand, with their own size, in any room"
	else
		fail=$((fail+1))
		echo "  FAIL  holograms placed by hand"
		cat "$HH.tools.txt" | grep -i holo; grep 'Errors\|Hologram' "$HH.txt"; head -8 "$HH.displays.txt"
	fi
	# A floating hologram as high over its pad as asked for (the user, 2026-12-29):
	# up through a room open to the deck below, held under the ceiling.
	HI="$WORK/way/high-holo"
	hiok=1
	"$SHIPGEN" generate-plan "$HI.json" --kind ship --style corvette --seed 4 --bridge oval --tries 1 --builds 0 > "$HI.gen" 2>&1 || hiok=0
	"$SHIPGEN" plan-tool "$HI.json" remove_items '{"what":"holograms"}' > /dev/null 2>&1
	python3 - "$HI.json" "$SHIPGEN" > "$HI.tools.txt" 2>&1 <<'PY' || hiok=0
import json, subprocess, sys
f, tool = sys.argv[1:]
d = json.load(open(f)); W = d['width']
def cells(s):
    out = []
    for t in s.split(','):
        n, _, v = t.rpartition('*'); out += [int(v)] * (int(n) if n else 1)
    return out
R = [cells(l['room']) for l in d['layers']]; n = len(R[0]) // (W * d['depth'])
kind = lambda k, x, y: d['rooms'][R[k][(y * W + x) * n]]['type'] if R[k][(y * W + x) * n] >= 0 else ''
at = [(k, x, y) for k in range(len(R) - 1) for y in range(1, d['depth'] - 1) for x in range(1, W - 1)
      if all(kind(k, x + a, y + b) == 'Bridge' and kind(k + 1, x + a, y + b) == 'Open to Deck Below' for a in (-1, 0, 1) for b in (-1, 0, 1))]
k, x, y = at[len(at) // 2]
def add(kind, height, place='floating'):
    r = subprocess.run([tool, 'plan-tool', f, 'add_hologram', json.dumps({'deck': k + 1, 'x': x + .5, 'y': y + .5, 'kind': kind, 'place': place, 'size': 3, 'height': height})],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    print(r.stdout.decode())
add('nav', 13); add('sensors', 90); add('damage', 5, 'floor')
h = json.load(open(f))['holograms']
assert [a.get('height') for a in h] == [13, 90], h
PY
	grep -q 'its middle 13.0 ft over its pad' "$HI.tools.txt" && grep -q 'height is for a floating hologram' "$HI.tools.txt" || hiok=0
	"$SHIPGEN" build-plan "$HI.json" --out "$HI.SoH" > "$HI.txt" 2>&1
	"$SHIPGEN" displays "$HI.SoH" > "$HI.displays.txt" 2>&1
	grep -q 'Errors (0)' "$HI.txt" && grep -q 'ft over its pad instead of 90.0' "$HI.txt" && grep -q 'navmap.*13' "$HI.displays.txt" || hiok=0
	# What stands in it while flying through (F6): a vehicle on each parking spot
	# and the holograms where they float, in the draft as in the blueprint.
	for b in "" --build; do
		QT_QPA_PLATFORM=offscreen timeout 100 "$SHIPGEN_DESIGNER" --open "$HI.json" --flight-props $b > "$HI.props$b.txt" 2>/dev/null || hiok=0
	done
	python3 - "$HI.props.txt" "$HI.props--build.txt" "$HI.displays.txt" "$HI.json" <<'PY' > "$HI.props-check.txt" 2>&1 || hiok=0
import json, re, sys
def props(f):
    out = {}
    for l in open(f):
        m = re.match(r'(vehicle|shape|hologram) (\S+): (\d+) triangles, x (\S+)\.\.(\S+) y (\S+)\.\.(\S+) z ([^. ]+\.\d)\.\.([^, ]+)', l.replace(', pictured', '').strip())
        if m:
            v = [float(x) for x in m.groups()[3:]]
            out.setdefault((m.group(1) == 'hologram', m.group(2)), []).append(v)
    return out
draft, built = props(sys.argv[1]), props(sys.argv[2])
spots = [p for p in json.load(open(sys.argv[4]))['parking'] if not p.get('skip')]
for p in (draft, built):
    assert sum(len(v) for k, v in p.items() if not k[0]) == len(spots) > 0, p.keys()
    assert (True, 'navmap') in p and (True, 'sensmap') in p, p.keys()
top = max(v[5] for v in built[(True, 'navmap')])
m = re.search(r'navmap.*ll \((\S+) (\S+) (\S+)\).*floating (\S+) ft', open(sys.argv[3]).read())
assert abs(top - (float(m.group(3)) + float(m.group(4)) + 1.5)) < .3, (top, m.groups())
PY
	if [ $hiok = 1 ]; then
		pass=$((pass+1))
		echo "  ok    a hologram floats as high over its pad as asked for, up through an open deck"
	else
		fail=$((fail+1))
		echo "  FAIL  a hologram's height over its pad"
		cat "$HI.tools.txt"; grep 'Errors\|Hologram' "$HI.txt"; head -8 "$HI.displays.txt"
	fi
	# Holographic displays put on any wall or floor by a click in the 3D view: the
# build has them where the view showed them, and none when left out.
HD="$WORK/way/hand-display"
hdok=1
QT_QPA_PLATFORM=offscreen timeout 100 "$SHIPGEN_DESIGNER" --open "$HI.json" --step 6 --build --eye "2.5,-34,28,140,3,75" --flight-props \
	--display-ahead "damage,5,$HD-wall.json" > "$HD-wall.txt" 2>/dev/null || hdok=0
QT_QPA_PLATFORM=offscreen timeout 100 "$SHIPGEN_DESIGNER" --open "$HD-wall.json" --step 6 --build --eye "14,-55,8,160,30,75" --flight-props \
	--display-ahead "nav,6,$HD.json" > "$HD-floor.txt" 2>/dev/null || hdok=0
"$SHIPGEN" build-plan "$HD.json" --out "$HD.SoH" > "$HD-build.txt" 2>&1 || hdok=0
"$SHIPGEN" displays "$HD.SoH" > "$HD-displays.txt" 2>&1 || hdok=0
python3 - "$HD.json" "$HD-wall.txt" "$HD-floor.txt" "$HD-displays.txt" <<'PY' > "$HD-check.txt" 2>&1 || hdok=0
import json, re, sys
plan = json.load(open(sys.argv[1]))
assert [d['kind'] for d in plan['displays']] == ['damage', 'nav'], plan['displays']
assert plan['displays'][1]['facing'][2] == 1 and plan['displays'][0]['facing'][2] == 0
built = open(sys.argv[4]).read()
for kind, f, width in (('damage', sys.argv[2], 5), ('nav', sys.argv[3], 6)):
    shown = [l for l in open(f) if l.startswith('display %s:' % kind)][-1]
    box = [tuple(float(v) for v in m) for m in re.findall(r'[xyz] (-?[\d.]+?)\.\.(-?[\d.]+)', shown)]
    m = re.search(r'%s +v1 +(\S+) x.*?ll \((.*?)\).*?ur \((.*?)\)' % kind, built)
    assert abs(float(m.group(1)) - width) < .02, m.groups()
    ll, ur = ([float(v) for v in m.group(i).split()] for i in (2, 3))
    for k in range(3):
        assert abs(min(ll[k], ur[k]) - box[k][0]) < .1 and abs(max(ll[k], ur[k]) - box[k][1]) < .1, (kind, k, ll, ur, box)
PY
qgrep -q 'Errors (0)' "$HD-build.txt" || hdok=0
python3 -c 'import json, sys
d = json.load(open(sys.argv[1])); d["buildLeaveOut"] = ["displays"]; json.dump(d, open(sys.argv[2], "w"))' "$HD.json" "$HD-out.json" || hdok=0
"$SHIPGEN" build-plan "$HD-out.json" --out "$HD-out.SoH" > "$HD-out.txt" 2>&1 || hdok=0
qgrep -q 'displays placed by hand' "$HD-out.txt" && hdok=0
if [ $hdok = 1 ]; then
	echo "  ok    holographic displays go where they are clicked in the 3D view, on a wall and on a floor"
	pass=$((pass + 1))
else
	echo "  FAIL  holographic displays go where they are clicked in the 3D view, on a wall and on a floor"
	cat "$HD-check.txt"
	fail=$((fail + 1))
fi
# A viewscreen without a width takes its whole wall, through the open deck above as one plane, from either deck; one with a width stays that wide.
VS="$WORK/way/viewscreen"
vsok=1
python3 - "$HI.json" "$VS.json" <<'PY' > "$VS.py.txt" 2>&1 || vsok=0
import json, sys
d = json.load(open(sys.argv[1])); W = d['width']
def cells(s):
    out = []
    for t in s.split(','):
        n, _, v = t.rpartition('*'); out += [int(v)] * (int(n) if n else 1)
    return out
R = [cells(l['room']) for l in d['layers']]; n = len(R[0]) // (W * d['depth'])
kind = lambda k, x, y: d['rooms'][R[k][(y * W + x) * n]]['type'] if R[k][(y * W + x) * n] >= 0 else ''
at = [(k, x, y) for k in range(len(R) - 1) for y in range(d['depth']) for x in range(W) if kind(k, x, y) == 'Bridge' and kind(k + 1, x, y) == 'Open to Deck Below']
k = at[0][0]; xs = [a[1] for a in at]; y = max(a[2] for a in at) + 1; x = (min(xs) + max(xs)) // 2 + .3
for r in d['rooms']:
    for key in ('bridgeLayout', 'bridgeAcross', 'bridgeFore'):
        r.pop(key, None)
d['holograms'] = []
d['displays'] = [dict(deck=k + up, x=x + up, y=y - .05, z=4, facing=[0, -1, 0], kind='view', width=w) for up, w in ((0, 0), (1, 0), (0, 9))]
json.dump(d, open(sys.argv[2], 'w'))
print((max(xs) - min(xs) + 1) * d['cellFeet'] - .2, 2 * d['deckFeet'] - d['floorFeet'] - .2)
PY
"$SHIPGEN" build-plan "$VS.json" --out "$VS.SoH" > "$VS.txt" 2>&1
"$SHIPGEN" displays "$VS.SoH" > "$VS.displays.txt" 2>&1 || vsok=0
python3 - "$VS.py.txt" "$VS.displays.txt" <<'PY' > "$VS.check.txt" 2>&1 || vsok=0
import re, sys
want = [float(v) for v in open(sys.argv[1]).read().split()]
got = [[float(v) for v in m] for m in re.findall(r'view +v1 +(\S+) x (\S+) ft', open(sys.argv[2]).read())]
print(want, got)
assert len(got) == 3 and 'problem' not in open(sys.argv[2]).read()
for g in got[:2]:
    assert abs(g[0] - want[0]) < .5 and abs(g[1] - want[1]) < .1
assert got[0] == got[1] and got[2] == [9, 6]
PY
qgrep -q 'Errors (0)' "$VS.txt" || vsok=0
if [ $vsok = 1 ]; then
	echo "  ok    a viewscreen takes its whole wall, over both decks of an open room as one"
	pass=$((pass + 1))
else
	echo "  FAIL  viewscreens on whole walls"; cat "$VS.py.txt" "$VS.check.txt" "$VS.displays.txt" | head -20
	fail=$((fail + 1))
fi

# Turrets that work in the game (Part_Turret): the shape becomes the game's
	# own turret at rest looking fore, with a gunner's seat and screen in a room
	# and a troop berth; without a crew it is a plain shape again.
	TU="$WORK/way/turret"
	"$SHIPGEN" generate-plan "$TU.json" --kind ship --style cruiser --length 200 --seed 5 --tries 1 --builds 0 --no-turrets > /dev/null 2>&1
	{
		"$SHIPGEN" plan-tool "$TU.json" add_piece '{"kind":"turret","shape":"pdc","deck":1,"base":"roof","x":20,"y":12,"weapon":"energy"}'
		"$SHIPGEN" plan-tool "$TU.json" add_piece '{"kind":"turret","shape":"missile","deck":1,"base":"roof","x":14,"y":12,"weapon":"launcher"}'
		"$SHIPGEN" plan-tool "$TU.json" add_piece '{"kind":"mast","deck":1,"x":14,"y":12,"weapon":"energy"}'
	} > "$TU.tools.txt" 2>&1
	"$SHIPGEN" build-plan "$TU.json" --out "$TU.SoH" > "$TU.txt" 2>&1
	"$SHIPGEN" build-plan "$TU.json" --out "$TU.bare.SoH" --no-furnish > "$TU.bare.txt" 2>&1
	"$SHIPGEN" parts "$TU.SoH" > "$TU.parts.txt" 2>&1
	"$SHIPGEN" parts "$TU.bare.SoH" > "$TU.bare.parts.txt" 2>&1
	if [ "$(grep -c 'Added 1 gunner station' "$TU.tools.txt")" = 2 ] && grep -q 'Only a turret has a weapon' "$TU.tools.txt" &&
			grep -q 'Errors (0)' "$TU.txt" && [ "$(grep -c ' Turret .*states 3 .*axis (0.00 0.00 1.00) .*axis (1.00 -*0.00 0.00) .*toward (-*0.00 1.00 0.00) .*in room void [1-9]' "$TU.parts.txt")" = 2 ] &&
			[ "$(grep -c '  Troop Berth' "$TU.parts.txt")" -ge 2 ] && ! grep -q '  Turret ' "$TU.bare.parts.txt" &&
			grep -q '2 turret(s) that should work have no gunner' "$TU.bare.txt"; then
		pass=$((pass+1))
		echo "  ok    working turrets: at rest looking fore, each with a gunner in a room and a troop berth"
	else
		fail=$((fail+1))
		echo "  FAIL  working turrets"
		cat "$TU.tools.txt"; grep 'Turret' "$TU.parts.txt"; grep -i 'Errors\|turret' "$TU.txt" "$TU.bare.txt"
	fi
	# The bridge layouts (bridgeshape.h): in the round and with the captain on
	# a platform, each with its structure; back to rows leaves none of it.
	BR="$WORK/way/bridge"; brOk=1
	for b in round platform; do
		"$SHIPGEN" generate-plan "$BR.$b.json" --kind ship --style corvette --length 200 --seed 2 --tries 1 --builds 0 --bridge $b > "$BR.$b.gen.txt" 2>&1
		"$SHIPGEN" build-plan "$BR.$b.json" --out "$BR.$b.SoH" > "$BR.$b.txt" 2>&1
		"$SHIPGEN" crew-check "$BR.$b.SoH" > "$BR.$b.crew.txt" 2>&1
		grep -q 'The bridge: 7 of 7 stations' "$BR.$b.gen.txt" && grep -q 'Errors (0)' "$BR.$b.txt" && grep -q 'Bridge layout: .* structure in 1 room' "$BR.$b.txt" &&
			awk '/^Crew routes/ { if($4 == $6 && $4 > 0) ok = 1 } END { exit !ok }' "$BR.$b.crew.txt" || brOk=0
	done
	cp "$BR.platform.json" "$BR.rows.json"
	"$SHIPGEN" plan-tool "$BR.rows.json" edit_room '{"room":"Bridge 1","bridgeLayout":"round"}' > "$BR.tools.txt" 2>&1
	grep -q '"bridgeLayout": "round"' "$BR.rows.json" && ! grep -q '"raised"' "$BR.rows.json" || brOk=0
	"$SHIPGEN" plan-tool "$BR.rows.json" edit_room '{"room":"Bridge 1","bridgeLayout":"rows"}' >> "$BR.tools.txt" 2>&1
	"$SHIPGEN" build-plan "$BR.rows.json" --out "$BR.rows.SoH" > "$BR.rows.txt" 2>&1
	if [ "$brOk" = 1 ] && grep -q '"raised": 2' "$BR.platform.json" && ! grep -q 'bridgeLayout' "$BR.rows.json" &&
			grep -q 'Errors (0)' "$BR.rows.txt" && ! grep -q 'Bridge layout' "$BR.rows.txt"; then
		pass=$((pass+1))
		echo "  ok    bridges in the round and with a captain's platform, and back to rows"
	else
		fail=$((fail+1))
		echo "  FAIL  bridge layouts"
		cat "$BR.tools.txt"; grep -h 'The bridge' "$BR".*.gen.txt; grep -H 'Errors\|Bridge layout' "$BR".*.txt; grep -H 'Crew routes' "$BR".*.crew.txt
	fi
	# The five layouts for tall bridges: all stations placed and reached, a
	# structure, and on this hull a bridge of more decks than one that opens
	# up over the same cells; the choice in edit_room as well.
	BT="$WORK/way/tall"; tallOk=1
	for lay in walkway oval throne tiers lookout; do
		( "$SHIPGEN" generate-plan "$BT.$lay.json" --kind ship --style corvette --seed 4 --tries 1 --builds 0 --bridge $lay > "$BT.$lay.gen.txt" 2>&1
		"$SHIPGEN" build-plan "$BT.$lay.json" --out "$BT.$lay.SoH" > "$BT.$lay.txt" 2>&1
		"$SHIPGEN" crew-check "$BT.$lay.SoH" > "$BT.$lay.crew.txt" 2>&1 ) &
	done
	wait
	for lay in walkway oval throne tiers lookout; do
		qgrep 'Errors (0)' "$BT.$lay.txt" && qgrep 'Bridge layout: .*faces of structure' "$BT.$lay.txt" || tallOk=0
		qgrep 'The bridge: 7 of 7 stations' "$BT.$lay.gen.txt" && qgrep 'decks high' "$BT.$lay.gen.txt" || tallOk=0
		grep 'Crew routes' "$BT.$lay.crew.txt" | awk '{ n = split($0, w, " "); for(i = 1; i < n - 1; ++i) if(w[i + 1] == "of" && w[i] == w[i + 2] && w[i] > 0) ok = 1 } END { exit !ok }' || tallOk=0
	done
	# The view ahead comes first on this hull, unless the choice says tall.
	for more in "" --bridge-tall; do
		"$SHIPGEN" generate-plan "$BT.wedge$more.json" --kind ship --style wedge --seed 4 --tries 1 --builds 0 --bridge walkway $more > "$BT.wedge$more.gen.txt" 2>&1
	done
	! qgrep 'decks high' "$BT.wedge.gen.txt" && qgrep '2 decks high' "$BT.wedge--bridge-tall.gen.txt" || tallOk=0
	if [ $tallOk = 1 ]; then
		pass=$((pass+1))
		echo "  ok    tall bridges: walkway, oval, throne, rows that rise and round table"
	else
		fail=$((fail+1))
		echo "  FAIL  tall bridges"
		grep -H 'The bridge' "$BT".*.gen.txt; grep -H 'Errors\|Bridge layout' "$BT".*.txt; grep -H 'Crew routes' "$BT".*.crew.txt
	fi
	# Generated ships have a few turrets that work, or none by choice; one
	# may hang under the hull; the build tells where each can fire.
	TG="$WORK/way/genturret"; turOk=1
	"$SHIPGEN" generate-plan "$TG.json" --kind ship --style corvette --seed 4 --tries 1 --builds 0 > "$TG.gen.txt" 2>&1 &
	"$SHIPGEN" generate-plan "$TG.none.json" --kind ship --style corvette --seed 4 --tries 1 --builds 0 --no-turrets > "$TG.none.txt" 2>&1 &
	wait
	"$SHIPGEN" build-plan "$TG.json" --out "$TG.SoH" > "$TG.txt" 2>&1
	"$SHIPGEN" parts "$TG.SoH" > "$TG.parts.txt" 2>&1
	guns=$(grep -c '"weapon": "energy"' "$TG.json"); under=$(grep -c '"base": "under"' "$TG.json")
	[ "$guns" -ge 2 ] && [ "$under" -ge 1 ] && qgrep "$guns working turret(s): .*% of the sky" "$TG.gen.txt" || turOk=0
	qgrep 'Errors (0)' "$TG.txt" && [ "$(grep -c '^ *[0-9]* *Turret .*states 3 .*in room void [1-9]' "$TG.parts.txt")" = "$guns" ] || turOk=0
	[ "$(grep -c 'Turret [0-9]* (deck [0-9]*, .*) fires at ' "$TG.txt")" = "$guns" ] && ! qgrep 'have no gunner' "$TG.txt" || turOk=0
	# The one underneath: free below, the hull above it; its gun below its base.
	grep ', underneath) fires at' "$TG.txt" | awk '{ for(i = 1; i < NF; ++i) if($i == "at") { up = $(i + 1); down = $(i + 9) } if(!(down > 80 && up < 60)) bad = 1 } END { exit bad || !NR }' || turOk=0
	grep ' Turret .*turns about' "$TG.parts.txt" | sed 's/.*turns about (\([^)]*\)).*gun about (\([^)]*\)).*/\1 \2/' | awk '$6 < $3 { ++n } END { exit n != '"$under"' }' || turOk=0
	! qgrep '"weapon": \|gunner' "$TG.none.json" || turOk=0
	"$SHIPGEN" plan-tool "$TG.none.json" add_piece '{"kind":"mast","deck":1,"x":20,"y":20,"base":"under"}' > "$TG.bad.txt" 2>&1
	qgrep 'under for a turret' "$TG.bad.txt" || turOk=0
	if [ $turOk = 1 ]; then
		pass=$((pass+1))
		echo "  ok    generated ships with working turrets, on top and underneath, or none; where each can fire"
	else
		fail=$((fail+1))
		echo "  FAIL  working turrets of generated ships"
		grep 'turret' "$TG.gen.txt"; grep 'Errors\|Turret' "$TG.txt"; grep ' Turret ' "$TG.parts.txt"; cat "$TG.bad.txt"
	fi
	# A great ship's bridge is larger, and rising rows put no screen of stars
	# before its real windows, some feet out in the hull.
	GB="$WORK/way/grand"; grandOk=1
	"$SHIPGEN" generate-plan "$GB.json" --kind ship --style corvette --length 900 --seed 5 --tries 1 --builds 0 --bridge tiers > "$GB.gen.txt" 2>&1 || grandOk=0
	python3 - "$GB.json" <<'PY' || grandOk=0
import json, sys
d = json.load(open(sys.argv[1]))
b = [i for i, r in enumerate(d['rooms']) if r['type'] == 'Bridge'][0]
cells = set()
for n, l in enumerate(d['layers']):
    c = []
    for p in l['room'].split(','):
        if p:
            a, v = p.split('*'); c += [int(v)] * int(a)
    cells |= {(n, i // 4 % d['width'], i // 4 // d['width']) for i, v in enumerate(c) if v == b}
floor = min(n for n, x, y in cells)
area = sum(n == floor for n, x, y in cells) * d['cellFeet'] ** 2
ahead = sum((w['deck'], w['x'], w['y']) in cells for w in d['windows'])
print('bridge of', round(area), 'sq ft,', ahead, 'windows')
assert area >= 2000 and ahead >= 4
PY
	"$SHIPGEN" build-plan "$GB.json" --out "$GB.SoH" > "$GB.txt" 2>&1
	qgrep 'Errors (0)' "$GB.txt" && ! qgrep 'screens of stars.* [1-9][0-9]* of them ahead' "$GB.txt" || grandOk=0
	if [ $grandOk = 1 ]; then
		pass=$((pass+1))
		echo "  ok    a great ship's bridge is larger, its windows not behind a screen"
	else
		fail=$((fail+1))
		echo "  FAIL  a great ship's bridge or its windows"
		grep 'The bridge' "$GB.gen.txt"; grep 'Errors\|Bridge layout' "$GB.txt"
	fi
	# Media screens on a building (piece "screen"): on a wall in front of its
	# cornice, on posts, tilted on the roof and in a room. Each is one whole
	# marked rectangle, a hull part outdoors and a mesh in the room; a ship
	# takes none.
	MS="$WORK/way/media"; mediaOk=1
	"$SHIPGEN" generate-plan "$MS.json" --kind building --style modern --purpose office_block --length 80 --width 60 --decks 2 \
			--towers 1 --seed 4 --tries 1 --builds 0 > "$MS.gen.txt" 2>&1 || mediaOk=0
	for piece in '"shape":"wall","style":"16:9","deck":2,"x":8,"y":4,"x2":12,"y2":4,"lift":1' \
			'"shape":"posts","style":"9:16","deck":1,"x":5,"y":0.6,"x2":3,"y2":0.6,"lift":4' \
			'"shape":"inside","style":"16:9","deck":1,"x":11.2,"y":7,"x2":13.7,"y2":7' \
			'"shape":"posts","style":"4:3","base":"roof","lean":-15,"deck":1,"x":3,"y":8,"x2":3,"y2":11,"lift":2'; do
		"$SHIPGEN" plan-tool "$MS.json" add_piece "{\"kind\":\"screen\",$piece}" >> "$MS.gen.txt" 2>&1 || mediaOk=0
	done
	"$SHIPGEN" build-plan "$MS.json" --out "$MS.SoH" > "$MS.txt" 2>&1
	"$SHIPGEN" displays "$MS.SoH" > "$MS.displays.txt" 2>&1 || mediaOk=0
	"$SHIPGEN" parts "$MS.SoH" > "$MS.parts.txt" 2>&1
	"$SHIPGEN" plan-tool "$WORK/plan/example.json" add_piece '{"kind":"screen","shape":"posts","deck":1,"x":2,"y":2,"x2":5,"y2":2}' > "$MS.ship.txt" 2>&1
	if [ $mediaOk = 1 ] && qgrep 'Errors (0)' "$MS.txt" && qgrep '^Live displays: 4$' "$MS.displays.txt" &&
			[ "$(grep -c 'Screen [1-4] #osd1-media\]' "$MS.displays.txt")" = 4 ] &&
			qgrep '20.00 x 11.25 ft .*facing (-*0.00 -1.00 -*0.00)' "$MS.displays.txt" && qgrep '10.00 x 17.78 ft' "$MS.displays.txt" &&
			qgrep 'facing (-0.97 -*0.00 0.26)' "$MS.displays.txt" &&
			[ "$(grep '#osd1-media' "$MS.parts.txt" | grep -c 'Hull')" = 3 ] && qgrep 'for buildings' "$MS.ship.txt"; then
		pass=$((pass+1))
		echo "  ok    media screens on a building: on a wall, on posts, on the roof and inside, marked for the hook"
	else
		fail=$((fail+1))
		echo "  FAIL  media screens on a building"
		cat "$MS.displays.txt" "$MS.ship.txt"; grep 'Errors\|creen' "$MS.txt"; grep '#osd1' "$MS.parts.txt"
	fi
	# Small ships with windows all round: their rooms are in the hull, by the
	# audit too (rays that left by the windows made whole cabins count as
	# outside, and then no screen went up on their walls); what is really out,
	# a bay door's frame, still counts.
	smallOut=0; smallSeen=0
	for st in carrier hauler landship; do
		"$SHIPGEN" generate-plan "$WORK/way/small-$st.json" --kind ship --style $st --length 120 --seed 1 --tries 1 --builds 0 > /dev/null 2>&1
		"$SHIPGEN" build-plan "$WORK/way/small-$st.json" --out "$WORK/way/small-$st.SoH" > "$WORK/way/small-$st.txt" 2>&1
		"$SHIPGEN" audit "$WORK/way/small-$st.SoH" > "$WORK/way/small-$st.audit" 2>&1
		grep -q 'Errors (0)' "$WORK/way/small-$st.txt" && grep -q '^Parts sticking out' "$WORK/way/small-$st.audit" && smallSeen=$((smallSeen+1))
		smallOut=$((smallOut + $(sed -n '/^Parts sticking out/,$p' "$WORK/way/small-$st.audit" | grep -cE '  Room \[')))
	done
	if [ "$smallSeen" = 3 ] && [ "$smallOut" = 0 ] && grep -q 'Hull \[Frame\].*corners out' "$WORK/way/small-carrier.audit"; then
		pass=$((pass+1))
		echo "  ok    the rooms of small ships with many windows are in the hull"
	else
		fail=$((fail+1))
		echo "  FAIL  small ships: $smallOut room(s) out of the hull, $smallSeen of 3 audited"
	fi
	# The user's notes on a generated ship (28 December 2026): decks no higher
	# than rooms are, one ladder straight up, the lift stopping only where
	# there is something to visit and at every such deck, the halls and so the
	# stops named for what is there, no empty hall in between, no turret
	# before the bridge that looks back at it. Laid out only: quick.
	decksOk=1
	for one in "cruiser 1500" "wedge 656" "landship 656" "saucer 656"; do
		set -- $one
		"$SHIPGEN" generate-plan "$WORK/way/decks-$1.json" --kind ship --style $1 --length $2 --seed 1 --tries 1 --builds 0 > "$WORK/way/decks-$1.txt" 2>&1 || decksOk=0
		python3 - "$WORK/way/decks-$1.json" <<'PY' || decksOk=0
import json, sys
d = json.load(open(sys.argv[1]))
W, rooms = d['width'], d['rooms']
def cells(text):
    out = []
    for t in text.split(','):
        n, _, v = t.rpartition('*')
        out += [int(v)] * int(n or 1)
    return out
decks = [cells(l['room']) for l in d['layers']]
at = lambda k, x, y: decks[k][(y * W + x) * 4]
assert d['deckFeet'] < 12, d['deckFeet']
assert len({(l['x'], l['y']) for l in d['ladders']}) == 1, 'ladders to and fro'
on = [{rooms[v]['label'] for v in set(k) if v >= 0 and rooms[v]['type'] not in ('Turbo Lift', 'Open to Deck Below')} for k in decks]
visit = {i for i, names in enumerate(on) if names - {'Ladder Shaft'}}
stops = {}
for door in d['doors']:
    dx, dy = ((0, -1), (1, 0), (0, 1), (-1, 0))[door['side']]
    a, b = at(door['deck'], door['x'], door['y']), at(door['deck'], door['x'] + dx, door['y'] + dy)
    for p, q in ((a, b), (b, a)):
        if p >= 0 and rooms[p]['type'] == 'Turbo Lift':
            stops[door['deck']] = rooms[q]['label']
assert set(stops) == visit, (sorted(stops), sorted(visit))
names = list(stops.values())
assert len(set(names)) == len(names) and all('Deck' in n for n in names), names
assert any(n.startswith('Bridge') for n in names) and any('Engineering' in n for n in names), names
bridge = [(i // 4) % W for k in decks for i, v in enumerate(k) if v >= 0 and rooms[v]['type'] == 'Bridge']
mid = sum(bridge) / len(bridge)
for p in d.get('pieces', []):
    if p['kind'] == 'turret' and p.get('x2') and abs(p['x2'] - p['x']) >= abs(p['y2'] - p['y']) and p['x'] > mid + 1:
        assert p['x2'] > p['x'], 'a turret looks at the bridge'
PY
	done
	# The stops in the blueprint carry those names, and rooms in decks far
	# apart keep a ceiling of their own (a hall's walls go on up its ladder).
	sed -e 's/"deckFeet": [0-9.]*/"deckFeet": 24/; s/"decks":/"ceilingFeet": 9, "decks":/' "$WORK/way/small-landship.json" > "$WORK/way/high.json"
	"$SHIPGEN" build-plan "$WORK/way/high.json" --out "$WORK/way/high.SoH" > "$WORK/way/high.txt" 2>&1
	highest=$("$SHIPGEN" parts "$WORK/way/high.SoH" 2>/dev/null | grep -E '  Room  \[' | grep -v ' Deck\]' | sed -nE 's/.* z (-?[0-9.]+)\.\.(-?[0-9.]+).*/\1 \2/p' | awk '{ h = $2 - $1; if(h > m) m = h } END { print m + 0 }')
	grep -q 'Errors (0)' "$WORK/way/high.txt" && awk -v h="$highest" 'BEGIN { exit !(h > 6 && h < 9.6) }' || decksOk=0
	if [ $decksOk = 1 ]; then
		pass=$((pass+1))
		echo "  ok    generated decks: 10 ft, one straight ladder, a named lift stop on each deck worth a visit, no turret aimed at the bridge"
	else
		fail=$((fail+1))
		echo "  FAIL  generated decks, ladders, lift stops or turrets (rooms up to $highest ft high)"
	fi
	# No picture of the design is bigger than the 256 pixels client 2.0.9.1
	# keeps (it shrinks the rest, and signs, deck plans and displays came out
	# blurred), and with two displays on the bridge none is drawn smaller.
	"$SHIPGEN" generate-plan "$WORK/way/sharp.json" --kind ship --style cruiser --length 656 --seed 2 --console lcars --tries 1 --builds 0 > /dev/null 2>&1
	sed -i -E 's/"holoDisplays": "[a-z]*"/"holoDisplays": "few"/' "$WORK/way/sharp.json"
	"$SHIPGEN" build-plan "$WORK/way/sharp.json" --out "$WORK/way/sharp.SoH" > "$WORK/way/sharp.txt" 2>&1
	"$SHIPGEN" faces "$WORK/way/sharp.SoH" > "$WORK/way/sharp-faces.txt" 2>&1
	big=$(cat "$WORK/way/sharp-faces.txt" "$WORK/way/holo-faces.txt" | grep -oE 'image [0-9]+x[0-9]+' | tr 'x' ' ' | awk '$2 > 256 || $3 > 256' | wc -l)
	if [ "$big" = 0 ] && grep -q 'wayfinding-2\.png' "$WORK/way/sharp-faces.txt" && grep -q 'consoles-2\.png' "$WORK/way/sharp-faces.txt" &&
			grep -q 'Holographic displays: 2 on the bridge' "$WORK/way/sharp.txt" && grep -q 'Errors (0)' "$WORK/way/sharp.txt" &&
			! grep -q 'drawn at' "$WORK/way/sharp.txt"; then
		pass=$((pass+1))
		echo "  ok    signs, deck plans, displays and consoles in pictures the game keeps sharp"
	else
		fail=$((fail+1))
		echo "  FAIL  pictures the game would shrink ($big too big)"
		grep -E 'Wayfinding|Holographic|Errors' "$WORK/way/sharp.txt" | head -4
	fi
	# Signs to read from a distance: a hanging sign is as wide as its hall
	# leaves room for (5 ft cells: 3.8 ft, clear of the walls) and no
	# narrower than 2.4 ft; a holographic display is 4 ft across.
	"$SHIPGEN" parts "$WORK/way/ship.SoH" > "$WORK/way/ship-parts.txt" 2>&1
	"$SHIPGEN" parts "$WORK/way/holo.SoH" 2>&1 | grep -v 'map-7\]' > "$WORK/way/holo-parts.txt"	# Not its hologram pads.
	span_of() {
		grep "\[$1 " "$2" | sed -E 's/.* x (-?[0-9.]+)\.\.(-?[0-9.]+)  y (-?[0-9.]+)\.\.(-?[0-9.]+) .*/\1 \2 \3 \4/' |
			awk '{ a = $2 - $1; b = $4 - $3; print (a > b ? a : b) }'
	}
	hall_spans=$(span_of "Hall Sign" "$WORK/way/ship-parts.txt")
	holo_spans=$(span_of "Holo [0-9]" "$WORK/way/holo-parts.txt")
	if [ -n "$hall_spans" ] && [ -n "$holo_spans" ] &&
			echo "$hall_spans" | awk '$1 < 2.4 || $1 > 3.85 { bad = 1 } END { exit bad }' &&
			echo "$holo_spans" | awk '$1 < 3.95 || $1 > 4.05 { bad = 1 } END { exit bad }'; then
		pass=$((pass+1))
		echo "  ok    hanging signs as wide as the hall leaves room for; holographic displays 4 ft across"
	else
		fail=$((fail+1))
		echo "  FAIL  sign and display sizes"
		echo "hall: $hall_spans / holo: $holo_spans" | tr '\n' ' ' | head -c 300; echo
	fi
	# The volume grid fit: a generated ship asks for it and is moved fore and
	# aft and up and down (never sideways) to where the game counts more of
	# its hull; the same plan without it is not moved, and counts less.
	"$SHIPGEN" generate-plan "$WORK/way/vg.json" --kind ship --style cruiser --seed 3 --tries 1 --builds 0 > /dev/null 2>&1
	sed -e 's|"volumeGrid": true, *||; s|, *"volumeGrid": true||' "$WORK/way/vg.json" > "$WORK/way/vg-off.json" 2>/dev/null
	"$SHIPGEN" build-plan "$WORK/way/vg.json" --out "$WORK/way/vg.SoH" > "$WORK/way/vg-build.txt" 2>&1
	"$SHIPGEN" build-plan "$WORK/way/vg-off.json" --out "$WORK/way/vg-off.SoH" > "$WORK/way/vg-off-build.txt" 2>&1
	vg_on=$("$SHIPGEN" inspect "$WORK/way/vg.SoH" 2>/dev/null | awk '/^Hull volume/ { print $4 }')
	vg_off=$("$SHIPGEN" inspect "$WORK/way/vg-off.SoH" 2>/dev/null | awk '/^Hull volume/ { print $4 }')
	vg_x_on=$("$SHIPGEN" inspect "$WORK/way/vg.SoH" 2>/dev/null | grep -m1 '  Hull  hull mesh' | sed -E 's/.*  x ([-0-9.]+\.\.[-0-9.]+) .*/\1/')
	vg_x_off=$("$SHIPGEN" inspect "$WORK/way/vg-off.SoH" 2>/dev/null | grep -m1 '  Hull  hull mesh' | sed -E 's/.*  x ([-0-9.]+\.\.[-0-9.]+) .*/\1/')
	if grep -q '"volumeGrid": true' "$WORK/way/vg.json" && ! grep -q 'volumeGrid' "$WORK/way/vg-off.json" &&
			grep -q 'Volume grid: the design was moved' "$WORK/way/vg-build.txt" && ! grep -q 'Volume grid' "$WORK/way/vg-off-build.txt" &&
			grep -q 'Errors (0)' "$WORK/way/vg-build.txt" && [ -n "$vg_on" ] && [ -n "$vg_off" ] && [ "$vg_on" -gt "$vg_off" ] &&
			[ -n "$vg_x_on" ] && [ "$vg_x_on" = "$vg_x_off" ]; then
		pass=$((pass+1))
		echo "  ok    the volume grid fit moves a ship fore and aft and up and down (not sideways) to where the game counts more hull ($vg_off -> $vg_on cubic meters)"
	else
		fail=$((fail+1))
		echo "  FAIL  volume grid fit"
		echo "on $vg_on off $vg_off x $vg_x_on / $vg_x_off"; grep -h 'Volume grid\|Errors' "$WORK/way/vg-build.txt" | head -2
	fi
	# A ring's corridor void in pieces (one a block of cells), so the game
	# tests fewer faces each step; the crew still walk the whole ship.
	"$SHIPGEN" generate-plan "$WORK/way/ring.json" --kind ship --style ring --seed 3 --tries 1 --builds 0 > /dev/null 2>&1
	"$SHIPGEN" build-plan "$WORK/way/ring.json" --out "$WORK/way/ring.SoH" > "$WORK/way/ring-build.txt" 2>&1
	"$SHIPGEN" path-check "$WORK/way/ring.SoH" > "$WORK/way/ring-paths.txt" 2>&1
	ring_halls=$("$SHIPGEN" parts "$WORK/way/ring.SoH" 2>/dev/null | grep -oE 'Room Void  \[[^]]* Deck( [0-9]+)?\]' | sort | uniq -c | sort -rn | awk 'NR == 1 { print $1 }')
	if grep -qE 'hall\(s\) have their void in [0-9]+ pieces' "$WORK/way/ring-build.txt" && grep -q 'Errors (0)' "$WORK/way/ring-build.txt" &&
			grep -q 'in 1 network(s)' "$WORK/way/ring-paths.txt" && [ "${ring_halls:-0}" -gt 1 ]; then
		pass=$((pass+1))
		echo "  ok    a long hall's void in pieces ($ring_halls for a ring's corridor), the crew's walk still one network"
	else
		fail=$((fail+1))
		echo "  FAIL  hall void pieces"
		grep -h 'pieces\|Errors' "$WORK/way/ring-build.txt" | head -2; head -1 "$WORK/way/ring-paths.txt"
	fi
	# Panel lines: strips round the hull at the deck lines (and across it
	# with "grid"), decal parts that leave the hull's volume as it was.
	python3 -c 'import json, sys; d = json.load(open(sys.argv[1])); d["panelLines"] = "grid"; json.dump(d, open(sys.argv[2], "w"))' "$WORK/way/vg.json" "$WORK/way/lines.json" 2>/dev/null
	"$SHIPGEN" build-plan "$WORK/way/lines.json" --out "$WORK/way/lines.SoH" > "$WORK/way/lines-build.txt" 2>&1
	"$SHIPGEN" inspect "$WORK/way/lines.SoH" > "$WORK/way/lines-inspect.txt" 2>&1
	"$SHIPGEN" parts "$WORK/way/lines.SoH" > "$WORK/way/lines-parts.txt" 2>&1
	lines_vol=$(awk '/^Hull volume/ { print $4 }' "$WORK/way/lines-inspect.txt")
	if grep -qE 'Panel lines: [1-9][0-9]* faces \(at the deck lines and across' "$WORK/way/lines-build.txt" &&
			grep -q 'Errors (0)' "$WORK/way/lines-build.txt" && grep -q 'Decal  \[Panel Line deck 2\]' "$WORK/way/lines-parts.txt" &&
			grep -q 'Decal  \[Panel Line 1\]' "$WORK/way/lines-parts.txt" && [ -n "$lines_vol" ] && [ "$lines_vol" = "$vg_on" ]; then
		pass=$((pass+1))
		echo "  ok    panel lines at the deck lines and across the hull, as decals that leave its volume as it was"
	else
		fail=$((fail+1))
		echo "  FAIL  panel lines"
		grep -h 'Panel lines\|Errors' "$WORK/way/lines-build.txt" | head -2; echo "volume $lines_vol (without: $vg_on)"
	fi
	# Which way they face by the game's rule (it sees a triangle from the side
	# its corners go round clockwise; our 3D view shows both sides, the game
	# not): signs, deck plans, holographic displays, their emitters and
	# panel lines all seen from the front.
	"$SHIPGEN" facing-check "$WORK/way/holo.SoH" > "$WORK/way/holo-facing.txt" 2>&1
	"$SHIPGEN" facing-check "$WORK/way/lines.SoH" > "$WORK/way/lines-facing.txt" 2>&1
	if grep -q '^Other meshes and decals' "$WORK/way/holo-facing.txt" && grep -q '^Other meshes and decals' "$WORK/way/lines-facing.txt" &&
			! grep -qE '\[(Deck Sign|Hall Sign|Deck Plan|Holo [0-9]|Holo Emitter|Panel Line)[^]]*\]: [0-9]+ triangle\(s\) seen from the back' \
				"$WORK/way/holo-facing.txt" "$WORK/way/lines-facing.txt"; then
		pass=$((pass+1))
		echo "  ok    signs, deck plans, holographic displays and panel lines face the way the game shows them"
	else
		fail=$((fail+1))
		echo "  FAIL  signs and displays facing"
		grep -hE 'seen from the back' "$WORK/way/holo-facing.txt" "$WORK/way/lines-facing.txt" | head -5
	fi
	# Ceiling lights: light strips in the rooms' ceilings, facing down to be
	# seen, with the game's lights among them; a room's own colour kept.
	cp "$WORK/way/vg.json" "$WORK/way/lights.json"
	"$SHIPGEN" plan-tool "$WORK/way/lights.json" set_settings '{"ceilingLights":"strips","lightColour":"#fff0dc","lightStrength":0.2,"lightRoomsDim":true}' > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$WORK/way/lights.json" edit_room '{"room":"Bridge 1","lightColour":"#a8d4ff"}' > "$WORK/way/lights-edit.txt" 2>&1
	"$SHIPGEN" build-plan "$WORK/way/lights.json" --out "$WORK/way/lights.SoH" > "$WORK/way/lights-build.txt" 2>&1
	"$SHIPGEN" parts "$WORK/way/lights.SoH" > "$WORK/way/lights-parts.txt" 2>&1
	"$SHIPGEN" facing-check "$WORK/way/lights.SoH" > "$WORK/way/lights-facing.txt" 2>&1
	lenses=$(grep -c 'Light Lens  \[' "$WORK/way/lights-parts.txt")
	bulbs=$(grep -c 'Light Bulb  \[' "$WORK/way/lights-parts.txt")
	if grep -q '"ceilingLights": "strips"' "$WORK/way/lights.json" && grep -q '"lightColour": "#a8d4ff"' "$WORK/way/lights.json" &&
			grep -qE 'Ceiling lights: [0-9]+ light strip\(s\) in [0-9]+ room\(s\)' "$WORK/way/lights-build.txt" &&
			grep -q 'Errors (0)' "$WORK/way/lights-build.txt" && [ "${lenses:-0}" -gt 20 ] && [ "${bulbs:-0}" -gt 5 ] &&
			grep -q 'Light Lens  \[Bridge 1\].*glow #222a33' "$WORK/way/lights-parts.txt" &&
			grep -q 'Room  \[Bridge 1\].*light dim, sunlit' "$WORK/way/lights-parts.txt" &&
			grep -qE 'Strength 0\.20\.' "$WORK/way/lights-build.txt" &&
			! grep -q 'Light Lens.*seen from the back' "$WORK/way/lights-facing.txt"; then
		pass=$((pass+1))
		echo "  ok    ceiling lights: $lenses light strips with $bulbs of the game's lights, turned down, a room's own colour kept, rooms dimmed"
	else
		fail=$((fail+1))
		echo "  FAIL  ceiling lights"
		cat "$WORK/way/lights-edit.txt"; grep -hE 'Ceiling|Errors' "$WORK/way/lights-build.txt" | head -3; echo "lenses $lenses bulbs $bulbs"
	fi
	# No ceiling light on a hatch, a ladder's opening or a flight's: hatches
	# over a hall's whole ceiling leave it without fittings.
	cp "$WORK/way/vg.json" "$WORK/way/hatchlights.json"
	"$SHIPGEN" plan-tool "$WORK/way/hatchlights.json" set_settings '{"ceilingLights":"strips"}' > /dev/null 2>&1
	"$SHIPGEN" build-plan "$WORK/way/hatchlights.json" --out "$WORK/way/hatchlights0.SoH" > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$WORK/way/hatchlights.json" add_hatch "$(python3 - "$WORK/way/hatchlights.json" <<'EOF'
import json, sys
d = json.load(open(sys.argv[1])); W = d['width']
flat = []
for t in d['layers'][1]['room'].split(','):
    a, _, b = t.partition('*')
    flat += [int(b)] * int(a) if b else [int(a)]
halls = [i for i, r in enumerate(d['rooms']) if r['type'] == 'Hall']
cells = {(q // 4 % W, q // 4 // W) for q, v in enumerate(flat) if v in halls}
x, y = min(c[0] for c in cells), min(c[1] for c in cells)
print(json.dumps({'deck': 2, 'x': x, 'y': y, 'sizeX': max(c[0] for c in cells) - x + 1, 'sizeY': max(c[1] for c in cells) - y + 1, 'through': 'ceiling'}))
EOF
)" > /dev/null 2>&1
	"$SHIPGEN" build-plan "$WORK/way/hatchlights.json" --out "$WORK/way/hatchlights.SoH" > "$WORK/way/hatchlights.txt" 2>&1
	hallName=$(python3 - "$WORK/way/hatchlights.json" <<'EOF'
import json, sys
d = json.load(open(sys.argv[1]))
on = {int(t.split('*')[-1]) for t in d['layers'][1]['room'].split(',')}
print(next(r['label'] for i, r in enumerate(d['rooms']) if i in on and r['type'] == 'Hall'))
EOF
)
	before=$("$SHIPGEN" parts "$WORK/way/hatchlights0.SoH" 2>/dev/null | grep -cF "Light Lens  [$hallName]")
	after=$("$SHIPGEN" parts "$WORK/way/hatchlights.SoH" 2>/dev/null | grep -cF "Light Lens  [$hallName]")
	if [ "${before:-0}" -gt 0 ] && [ "${after:-1}" = 0 ] && grep -q 'Errors (0)' "$WORK/way/hatchlights.txt"; then
		pass=$((pass+1))
		echo "  ok    no ceiling lights on hatches: a hall's $before fittings gone under hatches over its ceiling"
	else
		fail=$((fail+1))
		echo "  FAIL  ceiling lights on hatches ($before before, $after with hatches)"
	fi
	# Copying a deck's paint: every painted triangle of deck 1 but the base
	# coat paints the same triangle of decks 2 and 3 where that is hull; the
	# rest of those decks keeps its paint; a second copy changes nothing;
	# wrong deck ranges are refused.
	cp "$WORK/way/vg.json" "$WORK/way/copypaint.json"
	"$SHIPGEN" plan-tool "$WORK/way/copypaint.json" set_paint '{"colour":"#ff0000","name":"Red"}' > /dev/null 2>&1
	red=$(python3 -c "import json,sys; print(len(json.load(open(sys.argv[1]))['palette']) - 1)" "$WORK/way/copypaint.json")
	"$SHIPGEN" plan-tool "$WORK/way/copypaint.json" paint_hull '{"paint":1,"deck":2,"toDeck":3}' > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$WORK/way/copypaint.json" paint_hull "{\"paint\":$red,\"deck\":1,\"x\":10,\"sizeX\":6}" > /dev/null 2>&1
	cp "$WORK/way/copypaint.json" "$WORK/way/copypaint-before.json"
	"$SHIPGEN" plan-tool "$WORK/way/copypaint.json" copy_paint '{"deck":1,"toDecks":"2-3"}' > "$WORK/way/copypaint.txt" 2>&1
	"$SHIPGEN" plan-tool "$WORK/way/copypaint.json" copy_paint '{"deck":1,"toDecks":"2-3"}' > "$WORK/way/copypaint-again.txt" 2>&1
	"$SHIPGEN" plan-tool "$WORK/way/copypaint.json" copy_paint '{"deck":1,"toDecks":"2-99"}' > "$WORK/way/copypaint-bad.txt" 2>&1
	"$SHIPGEN" plan-tool "$WORK/way/copypaint.json" copy_paint '{"deck":1,"toDecks":"two"}' >> "$WORK/way/copypaint-bad.txt" 2>&1
	copied=$(python3 - "$WORK/way/copypaint-before.json" "$WORK/way/copypaint.json" <<'EOF'
import json, sys
def layer(text):
	out = []
	for run in text.split(','):
		n, v = run.split('*')
		out += [int(v)] * int(n)
	return out
a = json.load(open(sys.argv[1]))['layers']
b = json.load(open(sys.argv[2]))['layers']
src = layer(a[0]['paint'])
bad = took = 0
for d in (1, 2):
	hull, old, new = layer(a[d]['hull']), layer(a[d]['paint']), layer(b[d]['paint'])
	for i in range(len(src)):
		want = src[i] if src[i] and hull[i] else old[i]
		bad += new[i] != want
		took += new[i] != old[i]
print("bad" if bad or not took else took)
EOF
)
	if [ "$copied" != bad ] && grep -q "triangle(s) took a new colour" "$WORK/way/copypaint.txt" &&
			grep -q ": $copied triangle(s)" "$WORK/way/copypaint.txt" && grep -q ": 0 triangle(s)" "$WORK/way/copypaint-again.txt" &&
			grep -q "There is no deck 99" "$WORK/way/copypaint-bad.txt" &&
			grep -q '"two" is not a deck or a range of decks' "$WORK/way/copypaint-bad.txt"; then
		pass=$((pass+1))
		echo "  ok    a deck's paint copied to decks 2-3: $copied triangles, the base coat and cells without hull left out"
	else
		fail=$((fail+1))
		echo "  FAIL  copying a deck's paint ($copied)"
		cat "$WORK/way/copypaint.txt" "$WORK/way/copypaint-again.txt" "$WORK/way/copypaint-bad.txt"
	fi
	# Hull windows as panes in a recess: on a simple hull of few faces the
	# hull in front of the window is taken out and the glass stands in a
	# tunnel, no point of the hull moved (pressed onto the glass, the big
	# faces of such a hull stretched into blades round every window).
	"$SHIPGEN" generate-plan "$WORK/way/recess.json" --kind ship --seed 7 --tries 1 --builds 0 > /dev/null 2>&1
	python3 -c 'import json, sys; d = json.load(open(sys.argv[1])); d.update(windowStyle="hull", hullWindowGlass="pane", maxFaces=1000); json.dump(d, open(sys.argv[1], "w"))' "$WORK/way/recess.json" 2>/dev/null
	"$SHIPGEN" build-plan "$WORK/way/recess.json" --out "$WORK/way/recess.SoH" > "$WORK/way/recess.txt" 2>&1
	recessed=$(sed -n 's/.*Hull windows: \([0-9]*\) pane(s) in a recess.*/\1/p' "$WORK/way/recess.txt")
	recessOut=$("$SHIPGEN" audit "$WORK/way/recess.SoH" 2>/dev/null | sed -n 's/^Rooms outside the hull: none/Rooms outside the hull: 0/; s/^Rooms outside the hull: \([0-9]*\).*/\1/p')
	if [ "${recessed:-0}" -ge 4 ] && grep -q 'Errors (0)' "$WORK/way/recess.txt" && [ "${recessOut:-99}" -le 2 ]; then
		pass=$((pass+1))
		echo "  ok    hull windows as panes in a recess ($recessed), the hull round them closed (rooms outside: $recessOut)"
	else
		fail=$((fail+1))
		echo "  FAIL  hull windows in a recess: $recessed recessed, rooms outside the hull ${recessOut:-?}"
		grep -E 'Hull windows|Errors' "$WORK/way/recess.txt" | head -3
	fi
	# A building keeps its palette: the door pictures in their own slot, the
	# signs' picture in another (it went into the doors' slot, as the
	# building's palette was left behind with the ship design it was made from).
	"$SHIPGEN" generate-plan "$WORK/way/bdoors.json" --kind building --style modern --seed 2 --tries 1 --builds 0 > /dev/null 2>&1
	"$SHIPGEN" build-plan "$WORK/way/bdoors.json" --out "$WORK/way/bdoors.SoH" > "$WORK/way/bdoors.txt" 2>&1
	"$SHIPGEN" faces "$WORK/way/bdoors.SoH" > "$WORK/way/bdoors-faces.txt" 2>&1
	doorSlot=$(sed -n 's/.*Door pictures (texture slot \([0-9]*\)).*/\1/p' "$WORK/way/bdoors.txt")
	waySlot=$(sed -n 's/.*Wayfinding (texture slot \([0-9]*\)).*/\1/p' "$WORK/way/bdoors.txt")
	if [ -n "$doorSlot" ] && [ -n "$waySlot" ] && [ "$doorSlot" != "$waySlot" ] &&
			grep -q "slot $doorSlot: .*doors-1\.png" "$WORK/way/bdoors-faces.txt" &&
			grep -q "slot $waySlot: .*wayfinding-1\.png" "$WORK/way/bdoors-faces.txt"; then
		pass=$((pass+1))
		echo "  ok    a building keeps its door pictures (slot $doorSlot) apart from its signs (slot $waySlot)"
	else
		fail=$((fail+1))
		echo "  FAIL  building door pictures and signs share a slot (doors $doorSlot, signs $waySlot)"
	fi
	# A decal inside: on the engine room's aft wall where it is aimed, facing
	# into the room; the same decal outside goes on the hull, at the bow.
	cp "$WORK/way/vg.json" "$WORK/way/indecal.json"
	"$SHIPGEN" plan-tool "$WORK/way/indecal.json" set_settings '{"volumeGrid":false}' > /dev/null 2>&1
	python3 - "$WORK/way/indecal.json" "$HERE/packaging/shipgen-designer.png" <<'EOF'
import json, sys
d = json.load(open(sys.argv[1]))
one = {"image": sys.argv[2], "projection": "flat", "from": [0, 1, 0], "aim": [2.5, -90, 5], "width": 4}
d['decals'] = [dict(one, inside=True), one]
json.dump(d, open(sys.argv[1], 'w'), indent=1)
EOF
	"$SHIPGEN" build-plan "$WORK/way/indecal.json" --out "$WORK/way/indecal.SoH" > "$WORK/way/indecal.txt" 2>&1
	"$SHIPGEN" facing-check "$WORK/way/indecal.SoH" > "$WORK/way/indecal-facing.txt" 2>&1
	if grep -q 'Errors (0)' "$WORK/way/indecal.txt" && grep -q 'centre 2.5, -90.0, 5.0 ft' "$WORK/way/indecal.txt" &&
			grep -qE 'centre 2.5, 1[01][0-9]\.[0-9], 5.0 ft' "$WORK/way/indecal.txt" &&
			! grep -qi "decal .*\[.*seen from the back" "$WORK/way/indecal-facing.txt"; then
		pass=$((pass+1))
		echo "  ok    a decal inside on the wall aimed at, facing into the room; outside it stays on the hull"
	else
		fail=$((fail+1))
		echo "  FAIL  decal inside"
		grep -hE 'decal|Errors' "$WORK/way/indecal.txt" | head -4; tail -1 "$WORK/way/indecal-facing.txt"
	fi
	# Interior styles (#25): the ship imperial, the bridge federation; each
	# style's walls, floors and ceilings in slots of their own and on the
	# rooms' faces, the door pictures in the ship's style, the ceiling
	# lights in each style's light; a style there is not is refused.
	cp "$WORK/way/vg.json" "$WORK/way/style.json"
	"$SHIPGEN" plan-tool "$WORK/way/style.json" set_settings '{"interiorStyle":"imperial","ceilingLights":"strips"}' > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$WORK/way/style.json" edit_room '{"room":"Bridge 1","interiorStyle":"federation"}' > /dev/null 2>&1
	"$SHIPGEN" plan-tool "$WORK/way/style.json" set_settings '{"interiorStyle":"gothic"}' > "$WORK/way/style-bad.txt" 2>&1
	"$SHIPGEN" build-plan "$WORK/way/style.json" --out "$WORK/way/style.SoH" > "$WORK/way/style-build.txt" 2>&1
	"$SHIPGEN" faces "$WORK/way/style.SoH" > "$WORK/way/style-faces.txt" 2>&1
	"$SHIPGEN" parts "$WORK/way/style.SoH" > "$WORK/way/style-parts.txt" 2>&1
	styleImages=$(grep -cE 'image 256x256 interior-(imperial|federation)-(wall|floor|ceiling)\.png' "$WORK/way/style-faces.txt")
	imperialWall=$(sed -n 's/.*slot \([0-9]*\): .*interior-imperial-wall\.png.*/\1/p' "$WORK/way/style-faces.txt")
	if grep -q '"interiorStyle": "imperial"' "$WORK/way/style.json" && grep -q '"interiorStyle": "federation"' "$WORK/way/style.json" &&
			grep -q 'Errors (0)' "$WORK/way/style-build.txt" && [ "$styleImages" = 6 ] &&
			grep -qE 'Interior style imperial: [0-9]+ room\(s\)' "$WORK/way/style-build.txt" &&
			grep -qE 'Interior style federation: [0-9]+ room\(s\)' "$WORK/way/style-build.txt" &&
			grep -q 'image 256x256 doors-imperial\.png' "$WORK/way/style-faces.txt" &&
			[ -n "$imperialWall" ] && grep -qE "x  slot $imperialWall  .*paint none" "$WORK/way/style-faces.txt" &&
			grep -q 'Light Lens  \[Bridge 1\].*glow #1a1816' "$WORK/way/style-parts.txt" &&
			grep -q 'Light Lens  \[Engine Room 1\].*glow #18191a' "$WORK/way/style-parts.txt" &&
			grep -q "not 'gothic'" "$WORK/way/style-bad.txt"; then
		pass=$((pass+1))
		echo "  ok    interior styles: imperial with a federation bridge, their textures, door pictures and lights"
	else
		fail=$((fail+1))
		echo "  FAIL  interior styles ($styleImages images, wall slot $imperialWall)"
		grep -hE 'Interior style|Errors|palette holds' "$WORK/way/style-build.txt" | head -5
		grep -E 'Light Lens  \[(Bridge|Engine Room) 1\]' "$WORK/way/style-parts.txt" | head -2
	fi
	# Room shapes of the interior styles (#25 step 2): the Expanse's pipes,
	# handles and corners are parts of their own, counted in the build notes;
	# with the shapes off, or off in a room, there are none there; they face
	# as the rest do (no more triangles seen from the back than without
	# them); and the consoles follow the interior style unless one is chosen.
	cp "$WORK/way/vg.json" "$WORK/way/shapes.json"
	"$SHIPGEN" plan-tool "$WORK/way/shapes.json" set_settings '{"interiorStyle":"expanse","ceilingLights":"strips"}' > /dev/null 2>&1
	"$SHIPGEN" build-plan "$WORK/way/shapes.json" --out "$WORK/way/shapes-off.SoH" > "$WORK/way/shapes-off.txt" 2>&1
	"$SHIPGEN" plan-tool "$WORK/way/shapes.json" set_settings '{"interiorShapes":true}' > /dev/null 2>&1
	"$SHIPGEN" build-plan "$WORK/way/shapes.json" --out "$WORK/way/shapes.SoH" > "$WORK/way/shapes.txt" 2>&1
	cp "$WORK/way/shapes.json" "$WORK/way/shapes-room.json"
	"$SHIPGEN" plan-tool "$WORK/way/shapes.json" get_plan 2>/dev/null | sed -n 's/^  \(.*\) \[.*\]: .*/\1/p' | while read -r room; do
		"$SHIPGEN" plan-tool "$WORK/way/shapes-room.json" edit_room "{\"room\":\"$room\",\"shapes\":\"off\"}" > /dev/null 2>&1
	done
	"$SHIPGEN" build-plan "$WORK/way/shapes-room.json" --out "$WORK/way/shapes-room.SoH" > "$WORK/way/shapes-room.txt" 2>&1
	"$SHIPGEN" facing-check "$WORK/way/shapes-off.SoH" > "$WORK/way/shapes-off-facing.txt" 2>&1
	"$SHIPGEN" facing-check "$WORK/way/shapes.SoH" > "$WORK/way/shapes-facing.txt" 2>&1
	cp "$WORK/way/vg.json" "$WORK/way/shapes-chairs.json"
	"$SHIPGEN" plan-tool "$WORK/way/shapes-chairs.json" set_settings '{"interiorStyle":"expanse","bridgeStyle":"hazeron"}' > /dev/null 2>&1
	"$SHIPGEN" build-plan "$WORK/way/shapes-chairs.json" --out "$WORK/way/shapes-chairs.SoH" > "$WORK/way/shapes-chairs.txt" 2>&1
	shapeFaces=$(sed -n 's/^Note: Room shapes: [0-9]* part(s) and \([0-9]*\) faces.*/\1/p' "$WORK/way/shapes.txt")
	backOff=$(sed -n 's/^Other meshes and decals: \([0-9]*\) triangle.*/\1/p' "$WORK/way/shapes-off-facing.txt")
	backOn=$(sed -n 's/^Other meshes and decals: \([0-9]*\) triangle.*/\1/p' "$WORK/way/shapes-facing.txt")
	if grep -q 'Errors (0)' "$WORK/way/shapes.txt" && [ -n "$shapeFaces" ] && [ "$shapeFaces" -gt 100 ] &&
			! grep -q 'Room shapes' "$WORK/way/shapes-off.txt" && ! grep -q 'Room shapes' "$WORK/way/shapes-room.txt" &&
			[ -n "$backOff" ] && [ "$backOff" = "$backOn" ] &&
			grep -q 'Console pictures' "$WORK/way/shapes.txt" && ! grep -q 'Console pictures' "$WORK/way/shapes-chairs.txt" &&
			grep -q '"interiorShapes": true' "$WORK/way/shapes.json" && grep -q '"shapes": "off"' "$WORK/way/shapes-room.json"; then
		pass=$((pass+1))
		echo "  ok    room shapes: the Expanse's pipes and handles ($shapeFaces faces), per plan and per room, facing out; consoles follow the style"
	else
		fail=$((fail+1))
		echo "  FAIL  room shapes ($shapeFaces faces, back-facing $backOff / $backOn)"
		grep -hE 'Room shapes|Errors|Console pictures' "$WORK/way/shapes.txt" | head -4
	fi
	# The FTL drive against the game's rules, which the game only calls
	# "inadequate": a Warp 2 drive on the example ship engages but reaches
	# warp 1, and the build says how big the capacitor has to be; a Warp 9
	# drive cannot reach warp 9 in this hull at all. The wormhole drive is fine.
	for w in warp2 warp9; do
		python3 -c "import json,sys; d=json.load(open(sys.argv[1])); d['ftl']=sys.argv[3]; json.dump(d,open(sys.argv[2],'w'))" \
			"$WORK/plan/example.json" "$WORK/plan/ftl-$w.json" "$w" 2>/dev/null
		"$SHIPGEN" build-plan "$WORK/plan/ftl-$w.json" --out "$WORK/plan/ftl-$w.SoH" > "$WORK/plan/ftl-$w.txt" 2>&1
	done
	if grep -q 'Warning: FTL drive (part [0-9]*, Warp 2 FTL Drive Module) reaches warp 1 of the 2 .*make the capacitor at least [0-9]* m3' "$WORK/plan/ftl-warp2.txt" &&
			! grep -q 'more than the hull holds' "$WORK/plan/ftl-warp2.txt" &&
			grep -q 'Warp 9 FTL Drive Module) reaches warp 1 of the 9 .*more than the hull holds besides the drive .*reaches warp [2-8]\.' "$WORK/plan/ftl-warp9.txt" &&
			grep -q 'Note: FTL drive (part [0-9]*, Wormhole .*) can engage' "$WORK/plan/build.txt" &&
			! grep -q 'Warning: FTL' "$WORK/plan/build.txt"; then
		pass=$((pass+1))
		echo "  ok    the build says why an FTL drive falls short of its warp factor, and what would reach it"
	else
		fail=$((fail+1))
		echo "  FAIL  FTL drive shortfalls"
		grep -h 'FTL drive (part' "$WORK/plan/ftl-warp2.txt" "$WORK/plan/ftl-warp9.txt" "$WORK/plan/build.txt" | head -4
	fi
	# The building generator (#11): each style makes a plan with every floor
	# cell in a room, the same plan again from the same seed, and the built
	# blueprint has no errors, stairs between its floors and one network of
	# walk paths (every room reachable from the way in).
	mkdir -p "$WORK/gen"
	genok=1
	for st in modern stepped courtyard; do
		"$SHIPGEN" generate-plan "$WORK/gen/$st.json" --style $st --seed 3 --tries 2 --builds 0 > "$WORK/gen/$st.txt" 2>&1 || genok=0
		"$SHIPGEN" generate-plan "$WORK/gen/$st-again.json" --style $st --seed 3 --tries 2 --builds 0 > /dev/null 2>&1
		cmp -s "$WORK/gen/$st.json" "$WORK/gen/$st-again.json" || genok=0
		grep -q '100 % of the floor in rooms\.$' "$WORK/gen/$st.txt" || genok=0
		grep -q 'do not fit\|no way in' "$WORK/gen/$st.txt" && genok=0
	done
	for st in modern courtyard; do
		"$SHIPGEN" build-plan "$WORK/gen/$st.json" --out "$WORK/gen/$st.SoH" > "$WORK/gen/$st-build.txt" 2>&1
		grep -q 'Errors (0)' "$WORK/gen/$st-build.txt" || genok=0
		grep -qE '^Stairs +: [1-9]' "$WORK/gen/$st-build.txt" || genok=0
		grep -q 'wide through the hull' "$WORK/gen/$st-build.txt" || genok=0
		"$SHIPGEN" path-check "$WORK/gen/$st.SoH" 2>&1 | qgrep ' in 1 network(s)' || genok=0
	done
	if [ $genok = 1 ]; then
		pass=$((pass+1))
		echo "  ok    generated buildings: rooms off corridors, stairs, a way in, the same from the same seed"
	else
		fail=$((fail+1))
		echo "  FAIL  generated buildings"
		head -2 "$WORK"/gen/{modern,stepped,courtyard}.txt; grep -hE 'Errors|^Stairs' "$WORK"/gen/*-build.txt | head -4
	fi
	# More building styles: flats, a factory and five kinds of power plant,
	# each a plan with every floor cell in a room; the power plant styles set
	# the game's industry, and a wind farm (the most battery) builds without
	# errors and without the game's battery warning.
	moreok=1
	for st in residential factory combustion fission fusion wind solar hydro; do
		"$SHIPGEN" generate-plan "$WORK/gen/$st.json" --style $st --seed 2 --tries 1 --builds 0 > "$WORK/gen/$st.txt" 2>&1 || moreok=0
		grep -q '100 % of the floor in rooms\.$' "$WORK/gen/$st.txt" || moreok=0
		grep -q 'do not fit\|no way in' "$WORK/gen/$st.txt" && moreok=0
	done
	python3 - "$WORK/gen" <<'PY' || moreok=0
import json, sys
want = {'fission': 'nuclear power plant', 'fusion': 'nuclear power plant', 'wind': 'wind power plant',
        'solar': 'solar power plant', 'hydro': 'hydroelectric plant'}
for st, industry in want.items():
    d = json.load(open(sys.argv[1] + '/' + st + '.json'))
    assert d['building']['industry'] == industry, (st, d['building']['industry'])
c = json.load(open(sys.argv[1] + '/combustion.json'))['building']['industry']
assert c in ('coal power plant', 'natural gas power plant'), c
PY
	"$SHIPGEN" build-plan "$WORK/gen/wind.json" --out "$WORK/gen/wind.SoH" > "$WORK/gen/wind-build.txt" 2>&1
	grep -q 'Errors (0)' "$WORK/gen/wind-build.txt" || moreok=0
	grep -q 'Battery storage is inadequate\|Generator needed' "$WORK/gen/wind-build.txt" && moreok=0
	if [ $moreok = 1 ]; then
		pass=$((pass+1))
		echo "  ok    generated flats, factories and power plants of five kinds, each with the game's industry and enough battery"
	else
		fail=$((fail+1))
		echo "  FAIL  generated flats, factories and power plants"
		head -1 "$WORK"/gen/{residential,factory,combustion,fission,fusion,wind,solar,hydro}.txt; grep -hE 'Errors|Battery|Generator' "$WORK/gen/wind-build.txt" | head -3
	fi
	# A big saucer's pylons end inside its nacelles, not at their edge, where
	# the game called them separate from the hull (starwreck3, 2026-12-29).
	if "$SHIPGEN" generate-plan "$WORK/gen/bigsaucer.json" --kind ship --style saucer --length 1200 --seed 1 --tries 1 --builds 0 > /dev/null 2>&1 \
			&& python3 - "$WORK/gen/bigsaucer.json" <<'PY'
import json, math, sys
d = json.load(open(sys.argv[1])); c = d['cellFeet']; D = d['deckFeet']; mid = d['depth'] / 2; seen = 0
for e in d['pieces']:
    if e['kind'] != 'engine' or e.get('shape') != 'warp': continue
    s = 1 if e['y'] > mid else -1
    for q in d['pieces']:
        if q['kind'] != 'fin' or (q['y'] - mid) * s <= 0: continue
        a = math.radians(abs(q['lean'])); H = q['height']
        up = e['deck'] * D + e.get('lift', 0) - q['deck'] * D - q.get('lift', 0) - H * math.cos(a)
        out = (e['y'] - q['y']) * s * c - H * math.sin(a)
        assert math.hypot(up, out) < .5 * e['size'] * c, (up, out, e['size'] * c)
        seen += 1
assert seen == 2
PY
	then
		pass=$((pass+1))
		echo "  ok    a big saucer's pylons reach into its nacelles"
	else
		fail=$((fail+1))
		echo "  FAIL  a big saucer's pylons reach into its nacelles"
	fi
	# City buildings with media screens (the user, 2026-12-29): a skyscraper
	# with a lift in each tower, a retail block and a small business; screens
	# in their places by themselves, many or none when asked, each one whole
	# rectangle marked for the hook; another look keeps the building.
	cityok=1
	"$SHIPGEN" generate-plan "$WORK/gen/sky.json" --style skyscraper --towers 2 --decks 14 --length 200 --seed 7 --tries 1 --builds 0 > "$WORK/gen/sky.txt" 2>&1 || cityok=0
	"$SHIPGEN" generate-plan "$WORK/gen/retail.json" --style retail --seed 2 --tries 1 --builds 0 --screens many --look Chrome_High-tech > "$WORK/gen/retail.txt" 2>&1 || cityok=0
	"$SHIPGEN" generate-plan "$WORK/gen/shop.json" --style shop --purpose cantina --decks 1 --seed 4 --tries 1 --builds 0 > "$WORK/gen/shop.txt" 2>&1 || cityok=0
	"$SHIPGEN" generate-plan "$WORK/gen/shop-dark.json" --style shop --seed 4 --tries 1 --builds 0 --screens none > "$WORK/gen/shop-dark.txt" 2>&1 || cityok=0
	"$SHIPGEN" generate-plan "$WORK/gen/shop-bad.json" --style shop --screens lots > /dev/null 2>&1 && cityok=0
	for st in sky retail shop; do
		(
			"$SHIPGEN" build-plan "$WORK/gen/$st.json" --out "$WORK/gen/$st.SoH" > "$WORK/gen/$st-build.txt" 2>&1
			"$SHIPGEN" displays "$WORK/gen/$st.SoH" > "$WORK/gen/$st-displays.txt" 2>&1; echo "exit $?" >> "$WORK/gen/$st-displays.txt"
		) &
	done
	wait
	for st in sky retail shop; do
		grep -q '100 % of the floor in rooms' "$WORK/gen/$st.txt" || cityok=0
		grep -q 'do not fit\|no way in' "$WORK/gen/$st.txt" && cityok=0
		grep -q 'Errors (0)' "$WORK/gen/$st-build.txt" || cityok=0
		grep -q 'separate parts' "$WORK/gen/$st-build.txt" && cityok=0
		grep -q '^exit 0$' "$WORK/gen/$st-displays.txt" || cityok=0
	done
	python3 - "$WORK/gen" <<'PY' || cityok=0
import json, sys
def plan(n): return json.load(open(sys.argv[1] + '/' + n + '.json'))
def screens(d): return [p['shape'] for p in d['pieces'] if p['kind'] == 'screen']
sky, retail, shop, dark = map(plan, ('sky', 'retail', 'shop', 'shop-dark'))
print(screens(sky), screens(retail), screens(shop), screens(dark))
assert sum(r['type'] == 'Turbo Lift' for r in sky['rooms']) == 2
assert screens(sky).count('wall') >= 2 and 'inside' in screens(sky)
assert screens(retail).count('wall') >= 3 and 'posts' in screens(retail)
assert sorted(screens(shop)) == ['inside', 'posts']
assert not screens(dark)
assert shop['building']['industry'] == 'cantina'
PY
	if [ $cityok = 1 ]; then
		pass=$((pass+1))
		echo "  ok    generated skyscrapers, retail blocks and small businesses, with lifts and media screens"
	else
		fail=$((fail+1))
		echo "  FAIL  generated skyscrapers, retail blocks and small businesses"
		grep -h 'Errors\|separate' "$WORK"/gen/{sky,retail,shop}-build.txt; grep -h 'Media' "$WORK"/gen/{sky,retail,shop}.txt
	fi
	# The ship generator (#12): each style makes a ship of its template with a
	# bridge on the top deck, ladders and a turbolift between the decks, and
	# most of its hull left as volume for the systems; the cruiser built has
	# no errors and one network of walk paths; the plan tool does the same.
	shipok=1
	for st in cruiser wedge freighter; do
		"$SHIPGEN" generate-plan "$WORK/gen/$st.json" --kind ship --style $st --seed 5 --tries 2 --builds 0 > "$WORK/gen/$st.txt" 2>&1 || shipok=0
		grep -qE ', [5-9][0-9] % volume\.$' "$WORK/gen/$st.txt" || shipok=0
		grep -q 'No ladder\|no way in\|Not placed' "$WORK/gen/$st.txt" && shipok=0
		python3 - "$WORK/gen/$st.json" <<'PY' || shipok=0
import json, sys
d = json.load(open(sys.argv[1]))
assert d['mode'] != 'building' if 'mode' in d else True
assert any(r['type'] == 'Bridge' for r in d['rooms'])
assert len(d.get('ladders', [])) >= 1
assert any(r['type'] == 'Turbo Lift' for r in d['rooms'])
PY
	done
	"$SHIPGEN" build-plan "$WORK/gen/cruiser.json" --out "$WORK/gen/cruiser.SoH" > "$WORK/gen/cruiser-build.txt" 2>&1
	grep -q 'Errors (0)' "$WORK/gen/cruiser-build.txt" || shipok=0
	"$SHIPGEN" path-check "$WORK/gen/cruiser.SoH" 2>&1 | qgrep ' in 1 network(s)' || shipok=0
	cp "$WORK/gen/modern.json" "$WORK/gen/tool.json"
	"$SHIPGEN" plan-tool "$WORK/gen/tool.json" generate_plan '{"kind":"ship","style":"freighter","seed":5,"tries":2,"builds":0}' > "$WORK/gen/tool.txt" 2>&1
	grep -q '^Generated a plan' "$WORK/gen/tool.txt" && grep -q 'Template: cargo_hauler' "$WORK/gen/tool.txt" || shipok=0
	if [ $shipok = 1 ]; then
		pass=$((pass+1))
		echo "  ok    generated ships: the template's rooms, a bridge on top, ladders, a way in; also as a plan tool"
	else
		fail=$((fail+1))
		echo "  FAIL  generated ships"
		head -3 "$WORK"/gen/{cruiser,wedge,freighter}.txt "$WORK/gen/tool.txt"; grep -h 'Errors' "$WORK/gen/cruiser-build.txt"
	fi
	# More ship layouts: each with a bridge, ladders and a way in, and much
	# of its hull left as volume; the carrier's hangars each a room with a space
	# vehicle spot and a bay door out, the dropship's vehicle bay with a ramp;
	# the carrier and the ring station built have no errors and one network
	# of walk paths.
	moreships=1
	for st in saucer tailsitter expanse corvette carrier lance twin hauler ring dropship spaceplane earthalliance landship; do
		"$SHIPGEN" generate-plan "$WORK/gen/$st.json" --kind ship --style $st --seed 2 --tries 1 --builds 0 > "$WORK/gen/$st.txt" 2>&1 || moreships=0
		grep -qE ', [4-9][0-9] % volume\.$' "$WORK/gen/$st.txt" || moreships=0
		grep -q 'No ladder\|no way in\|Not placed\|no corridor beside\|no outside wall' "$WORK/gen/$st.txt" && moreships=0
		python3 - "$WORK/gen/$st.json" $st <<'PY' || moreships=0
import json, sys
d, st = json.load(open(sys.argv[1])), sys.argv[2]
assert any(r['type'] == 'Bridge' for r in d['rooms'])
assert len(d.get('ladders', [])) >= 1
bays = [r for r in d['rooms'] if r['type'] == 'Vehicle Bay']
spots = d.get('parking', [])
exits = [x.get('exit') for x in d['doors'] if x.get('exit')]
if st == 'carrier':
    assert len(bays) >= 1 and len(spots) == len(bays) and all(s['kind'] == 'space' for s in spots)
    assert exits.count('none') >= 6 * len(bays)
if st == 'corvette':
    assert len(bays) == 1 and any(s['kind'] == 'ground' for s in spots) and exits.count('ramp') >= 4
if st == 'dropship':
    assert len(bays) == 1 and len(spots) == 1 and spots[0]['kind'] == 'ground' and exits.count('ramp') >= 4
PY
	done
	for st in carrier ring earthalliance landship corvette; do
		"$SHIPGEN" build-plan "$WORK/gen/$st.json" --out "$WORK/gen/$st.SoH" > "$WORK/gen/$st-build.txt" 2>&1
		grep -q 'Errors (0)' "$WORK/gen/$st-build.txt" || moreships=0
		"$SHIPGEN" path-check "$WORK/gen/$st.SoH" 2>&1 | qgrep ' in 1 network(s)' || moreships=0
	done
	# A look shapes a generated building: Art Deco steps the towers in and
	# puts a spire up, Solarpunk terraces it with gardens, Gothic puts up
	# pinnacles; all with the stairs and a way in still there. A ship takes
	# its style's consoles, those of the look, or those asked for.
	"$SHIPGEN" generate-plan "$WORK/gen/deco.json" --style modern --look Art_Deco_Streamline --seed 1 --tries 1 --builds 0 > "$WORK/gen/deco.txt" 2>&1 || moreships=0
	"$SHIPGEN" generate-plan "$WORK/gen/solarpunk.json" --style modern --look Solarpunk_Eco-futurist --seed 1 --tries 1 --builds 0 > "$WORK/gen/solarpunk.txt" 2>&1 || moreships=0
	"$SHIPGEN" generate-plan "$WORK/gen/gothic.json" --style modern --look Gothic_Vertical --seed 1 --tries 1 --builds 0 > "$WORK/gen/gothic.txt" 2>&1 || moreships=0
	grep -q 'The look steps' "$WORK/gen/deco.txt" && grep -q 'for the look: spire' "$WORK/gen/deco.txt" || moreships=0
	grep -q 'The look steps' "$WORK/gen/solarpunk.txt" && grep -q 'for the look: garden' "$WORK/gen/solarpunk.txt" || moreships=0
	grep -q 'for the look: pinnacles' "$WORK/gen/gothic.txt" || moreships=0
	grep -q 'do not fit\|No ladder\|no way in' "$WORK"/gen/{deco,solarpunk,gothic}.txt && moreships=0
	grep -q 'Consoles: lcars\.' "$WORK/gen/saucer.txt" && grep -q 'Consoles: starwars\.' "$WORK/gen/spaceplane.txt" && grep -q 'Consoles: upright\.' "$WORK/gen/lance.txt" || moreships=0
	"$SHIPGEN" generate-plan "$WORK/gen/chrome.json" --kind ship --style wedge --look Chrome_High-tech --tries 1 --builds 0 2>&1 | qgrep 'Consoles: holographic\.' || moreships=0
	"$SHIPGEN" generate-plan "$WORK/gen/chairs.json" --kind ship --style wedge --console hazeron --tries 1 --builds 0 2>&1 | qgrep 'Consoles: hazeron\.' || moreships=0
	# Ships get only rooms the game does something with; a length in meters
	# is taken as meters (60 m: 197 ft, drives and all, within 5 %).
	for st in saucer carrier hauler; do
		python3 - "$WORK/gen/$st.json" <<'PY' || moreships=0
import json, sys
d = json.load(open(sys.argv[1]))
useful = {'Bridge', 'Hall', 'Engine Room', 'Sick Bay', 'Transporter Room', 'Weapon Bay', 'Galley', 'Barracks', 'Stateroom',
          'Officer Cabin', 'Crew Cabin', 'Vehicle Bay', 'Turbo Lift'}
assert {r['type'] for r in d['rooms']} <= useful, {r['type'] for r in d['rooms']} - useful
PY
	done
	"$SHIPGEN" generate-plan "$WORK/gen/metric.json" --kind ship --style cruiser --length 60m --tries 1 --builds 0 > /dev/null 2>&1 || moreships=0
	"$SHIPGEN" build-plan "$WORK/gen/metric.json" --out "$WORK/gen/metric.SoH" > /dev/null 2>&1 || moreships=0
	"$SHIPGEN" parts "$WORK/gen/metric.SoH" 2>/dev/null | grep -E ' Hull ' | sed -nE 's/.* y (-?[0-9.]+)\.\.(-?[0-9.]+) .*/\1 \2/p' |
		awk 'NR == 1 || $1 < a { a = $1 } NR == 1 || $2 > b { b = $2 } END { exit !(NR && b - a > 187 && b - a < 207) }' || moreships=0
	if [ $moreships = 1 ]; then
		pass=$((pass+1))
		echo "  ok    generated saucer, rocket, Expanse tower, corvette, carrier, long-gun, twin hull, hauler, ring station, dropship and spaceplane; hangars with bay doors and vehicle spots; looks shape buildings, ships get consoles, only the rooms they need and the rest as volume; lengths in meters"
	else
		fail=$((fail+1))
		echo "  FAIL  generated ships of the further layouts"
		head -1 "$WORK"/gen/{saucer,tailsitter,expanse,corvette,carrier,lance,twin,hauler,ring,dropship,spaceplane}.txt; grep -h 'Errors' "$WORK"/gen/{carrier,ring,corvette}-build.txt
	fi
	# Vehicle bays asked for: a ground bay with a ramp and a fighter bay
	# with a door on a cruiser (with the halls still one network), the
	# carrier's hangars with launchers and recovery runways; a transporter
	# room on every ship (a spaceplane too), none when it is left out.
	bays=1
	"$SHIPGEN" generate-plan "$WORK/gen/bays.json" --kind ship --style cruiser --seed 1 --tries 6 --builds 0 --bays both > "$WORK/gen/bays.txt" 2>&1 || bays=0
	"$SHIPGEN" build-plan "$WORK/gen/bays.json" --out "$WORK/gen/bays.SoH" > "$WORK/gen/bays-build.txt" 2>&1
	grep -q 'Errors (0)' "$WORK/gen/bays-build.txt" || bays=0
	"$SHIPGEN" path-check "$WORK/gen/bays.SoH" 2>&1 | qgrep ' in 1 network(s)' || bays=0
	"$SHIPGEN" generate-plan "$WORK/gen/launch.json" --kind ship --style carrier --seed 1 --tries 1 --builds 0 --launchers > /dev/null 2>&1 || bays=0
	"$SHIPGEN" generate-plan "$WORK/gen/plane.json" --kind ship --style spaceplane --seed 1 --tries 1 --builds 0 > /dev/null 2>&1 || bays=0
	"$SHIPGEN" generate-plan "$WORK/gen/notr.json" --kind ship --style cruiser --seed 1 --tries 1 --builds 0 --no-transporter > /dev/null 2>&1 || bays=0
	"$SHIPGEN" generate-plan "$WORK/gen/noall.json" --kind ship --style cruiser --seed 1 --tries 1 --builds 0 --no-sick-bay --no-weapons --no-shields > /dev/null 2>&1 || bays=0
	python3 - "$WORK/gen" <<'PY' || bays=0
import json, sys
g = sys.argv[1]
def load(n): return json.load(open(g + '/' + n + '.json'))
d = load('bays')
kinds = sorted(p['kind'] for p in d.get('parking', []))
assert 'ground' in kinds and 'space' in kinds, kinds
exits = [x.get('exit') for x in d['doors'] if x.get('exit')]
assert 'ramp' in exits and 'none' in exits
l = load('launch')
lk = [p['kind'] for p in l.get('parking', [])]
assert lk.count('launcher') >= 1 and lk.count('recovery') >= 1, lk
assert any(r['type'] == 'Transporter Room' for r in load('plane')['rooms'])
n = load('notr')
assert not any(r['type'] == 'Transporter Room' for r in n['rooms']) and 'transporter' in n.get('leaveOut', [])
o = load('noall')
assert not any(r['type'] in ('Sick Bay', 'Weapon Bay') for r in o['rooms']), [r['type'] for r in o['rooms']]
assert {'medic', 'firecontrol', 'shield'} <= set(o.get('leaveOut', []))
assert any(r['type'] == 'Sick Bay' for r in d['rooms']) and not any(r['type'] == 'Weapon Bay' for r in d['rooms'])
assert any(s['type'] == 'firecontrol' for s in d['stations']) and not any(s['type'] == 'firecontrol' for s in o.get('stations', []))
PY
	if [ $bays = 1 ]; then
		pass=$((pass+1))
		echo "  ok    generated vehicle bays (ground with a ramp, fighters with a door, launchers and recovery runways); a transporter room, a sick bay and fire control on every ship unless left out"
	else
		fail=$((fail+1))
		echo "  FAIL  generated vehicle bays or transporter rooms"
		grep -h 'No room\|Errors' "$WORK/gen/bays.txt" "$WORK/gen/bays-build.txt" | head -4
	fi
	# Styles scaled to a size asked for (the user, 2026-12-02): a cruiser at
	# twice its length has twice the decks, still builds and walks as one;
	# --no-scale keeps the parts' size, with one deck more for the length. Holographic panels: the desks
	# see-through and glowing, an emitter pad under them.
	scaled=1
	"$SHIPGEN" generate-plan "$WORK/gen/big.json" --kind ship --style cruiser --seed 1 --length 540 --tries 1 --builds 0 > "$WORK/gen/big.txt" 2>&1 || scaled=0
	grep -q 'The style scaled to the size asked for' "$WORK/gen/big.txt" || scaled=0
	"$SHIPGEN" build-plan "$WORK/gen/big.json" --out "$WORK/gen/big.SoH" > "$WORK/gen/big-build.txt" 2>&1
	grep -q 'Errors (0)' "$WORK/gen/big-build.txt" || scaled=0
	"$SHIPGEN" path-check "$WORK/gen/big.SoH" 2>&1 | qgrep ' in 1 network(s)' || scaled=0
	"$SHIPGEN" generate-plan "$WORK/gen/bigoff.json" --kind ship --style cruiser --seed 1 --length 540 --no-scale --tries 1 --builds 0 > /dev/null 2>&1 || scaled=0
	"$SHIPGEN" generate-plan "$WORK/gen/holo.json" --kind ship --style wedge --console lcars --seed 1 --tries 1 --builds 0 > /dev/null 2>&1 || scaled=0
	python3 - "$WORK/gen" <<'PY' || scaled=0
import json, sys
g = sys.argv[1]
assert json.load(open(g + '/big.json'))['decks'] == 6
assert json.load(open(g + '/bigoff.json'))['decks'] == 4
p = json.load(open(g + '/holo.json')); p['consoleHolo'] = True
json.dump(p, open(g + '/holo.json', 'w'))
PY
	"$SHIPGEN" build-plan "$WORK/gen/holo.json" --out "$WORK/gen/holo.SoH" > "$WORK/gen/holo-build.txt" 2>&1
	grep -q 'Errors (0)' "$WORK/gen/holo-build.txt" || scaled=0
	desk=$("$SHIPGEN" parts "$WORK/gen/holo.SoH" 2>&1 | grep -m1 'Mesh  \[Bridge 1\]' | awk '{print $1}')
	"$SHIPGEN" faces "$WORK/gen/holo.SoH" "$desk" 2>&1 | qgrep  'slot 4 .*opacity 0.60  self-lit 1.00' || scaled=0
	"$SHIPGEN" faces "$WORK/gen/holo.SoH" "$desk" 2>&1 | qgrep  'opacity 0.10  self-lit 1.00' || scaled=0
	if [ $scaled = 1 ]; then
		pass=$((pass+1))
		echo "  ok    styles scaled to the length asked for (or not, with --no-scale); holographic desk panels"
	else
		fail=$((fail+1))
		echo "  FAIL  scaled styles or holographic desk panels"
	fi
	# Ships of every size (the user, 2026-12-27): one that can be built on a
	# planet, and a big one with four weapon bays, two FTL drives and a hangar
	# for ships. One bridge, high up, the crew's rooms round it one deck down,
	# one transporter room; an emitter for each weapon bay; the beds in the
	# quarters; nothing on the roofs hanging through a ceiling.
	sizes=1
	mkdir -p "$WORK/gen"
	"$SHIPGEN" generate-plan "$WORK/gen/planet.json" --kind ship --style cruiser --seed 2 --size planet --tries 1 --builds 0 > /dev/null 2>&1 || sizes=0
	"$SHIPGEN" build-plan "$WORK/gen/planet.json" --out "$WORK/gen/planet.SoH" > "$WORK/gen/planet-build.txt" 2>&1
	grep -q 'Errors (0)' "$WORK/gen/planet-build.txt" || sizes=0
	grep -q 'must be built in space' "$WORK/gen/planet-build.txt" && sizes=0
	"$SHIPGEN" generate-plan "$WORK/gen/crew.json" --kind ship --style cruiser --seed 2 --length 656 --weapon-bays 4 --ftl-drives 2 --tries 1 --builds 0 > /dev/null 2>&1 || sizes=0
	"$SHIPGEN" build-plan "$WORK/gen/crew.json" --out "$WORK/gen/crew.SoH" > "$WORK/gen/crew-build.txt" 2>&1
	grep -q 'Errors (0)' "$WORK/gen/crew-build.txt" || sizes=0
	"$SHIPGEN" path-check "$WORK/gen/crew.SoH" 2>&1 | qgrep ' in 1 network(s)' || sizes=0
	"$SHIPGEN" generate-plan "$WORK/gen/nohangar.json" --kind ship --style cruiser --seed 2 --length 656 --no-hangar --ftl-drives 0 --tries 1 --builds 0 > /dev/null 2>&1 || sizes=0
	"$SHIPGEN" parts "$WORK/gen/crew.SoH" > "$WORK/gen/crew-parts.txt" 2>&1
	# Every style has the rooms a crew needs, small and at about 200 m.
	for st in $("$SHIPGEN" generate-plan --list 2>&1 | sed -nE 's/^ship ([a-z]+):.*/\1/p'); do
		for size in planet medium; do
			"$SHIPGEN" generate-plan "$WORK/gen/rooms-$st-$size.json" --kind ship --style $st --seed 3 --size $size --tries 1 --builds 0 > /dev/null 2>&1 || sizes=0
		done
	done
	python3 - "$WORK/gen" <<'PY' || sizes=0
import json, re, sys
g = sys.argv[1]
def load(n): return json.load(open(g + '/' + n + '.json'))
def runs(s):
    out = []
    for t in s.split(','):
        a, _, b = t.partition('*')
        out += [int(b)] * int(a) if b else [int(a)]
    return out
import glob
plans = glob.glob(g + '/rooms-*.json')
assert len(plans) >= 30, len(plans)
for f in plans:
    p = json.load(open(f))
    used = {int(t.split('*')[-1]) for l in p['layers'] for t in l['room'].split(',')}
    have = [r['type'] for i, r in enumerate(p['rooms']) if i in used]
    assert have.count('Bridge') == 1 and have.count('Transporter Room') == 1 and 'Engine Room' in have and 'Crew Cabin' in have, (f, have)
d = load('crew')
W = d['width']
at = {}
for deck, layer in enumerate(d['layers']):
    for j, r in enumerate(runs(layer['room'])):
        if r >= 0:
            at.setdefault(r, []).append((deck, j // 4 % W))
types = [r['type'] for r in d['rooms']]
assert d['decks'] >= 7, d['decks']
assert types.count('Bridge') == 1 and types.count('Transporter Room') == 1
bridge = at[types.index('Bridge')]
bdeck, bx = bridge[0][0], sum(x for _, x in bridge) / len(bridge)
used = [c[0][0] for r, c in at.items() if types[r] not in ('Hall', 'Turbo Lift')]
assert bdeck == max(used)
crew = [r for r, t in enumerate(types) if r in at and t in ('Stateroom', 'Officer Cabin', 'Crew Cabin', 'Sick Bay', 'Transporter Room')]
assert len(crew) > 10 and all(bdeck - 2 <= at[r][0][0] <= bdeck for r in crew), [(types[r], at[r][0][0]) for r in crew]
assert sum(at[r][0][0] == bdeck - 1 for r in crew) > len(crew) / 2
assert types.count('Vehicle Bay') == 1 and types.count('Open to Deck Below') >= 2
assert any(x.get('decksUp', 0) >= 2 for x in d['doors'])
assert sum(e['kind'] == 'weapon' for e in d['emitters']) == 4
assert sum(s['type'] == 'firecontrol' for s in d['stations']) == 4
assert sum(s['type'] == 'engineer' for s in d['stations']) == 2
assert 'Open to Deck Below' not in [r['type'] for r in load('nohangar')['rooms']] and load('nohangar')['ftl'] == 'none'
rooms, berths, pieces = [], [], []
for l in open(g + '/crew-parts.txt'):
    m = re.match(r'\s*\d+\s+(.*?)  .*?x (\S+?)\.\.(\S+)\s+y (\S+?)\.\.(\S+)\s+z (\S+?)\.\.(\S+)', l)
    if not m: continue
    b = [float(v) for v in m.groups()[1:]]
    if 'Room Void' in l and 'tied' not in l: rooms.append((re.search(r'\[(.*?)\]', l)[1], b))
    elif 'Berth' in m[1]: berths.append(b)
    elif 'Hull  [Piece]' in l: pieces.append(b)
def inside(b, r): return r[0] <= (b[0] + b[1]) / 2 <= r[1] and r[2] <= (b[2] + b[3]) / 2 <= r[3] and r[4] - 1 <= b[4] <= r[5]
assert len(berths) > 20
for b in berths:
    where = [n for n, r in rooms if inside(b, r)]
    assert not any(n.startswith('Vehicle Bay') for n in where), where
hang = [(p, n) for p in pieces for n, r in rooms if min(min(p[i + 1], r[i + 1]) - max(p[i], r[i]) for i in (0, 2, 4)) > .6]
assert not hang, hang[:3]
PY
	if [ $sizes = 1 ]; then
		pass=$((pass+1))
		echo "  ok    generated ships for a planet and big ones: the crew by the bridge, a hangar, weapon bays with their emitters, two FTL drives, beds in the quarters, no part through a ceiling"
	else
		fail=$((fail+1))
		echo "  FAIL  the sizes and rooms of generated ships"
		grep -hE 'Error|Warning' "$WORK/gen/planet-build.txt" "$WORK/gen/crew-build.txt" | head -5
	fi
	# Paint brushed in the 3D view: a brush over the whole ship from above in
	# one colour, then from below in another. Only the first faces in view are
	# painted, so both colours stay (the top and the bottom) and the sides
	# keep the base coat; painting through the hull would leave only the
	# second. A small stroke turned with the plan paints about as many faces.
	python3 - "$WORK/plan/example.json" "$WORK/plan/brush.json" "$WORK/plan/brush-small.json" <<'PYEOF' 2>/dev/null
import json, sys
d = json.load(open(sys.argv[1]))
d['strokes'] = [{"paint": 1, "shape": "square", "size": 400, "stamps": [[0, 0, 20, 0, 0, 300, 1, 0, 0]]},
                {"paint": 2, "shape": "square", "size": 400, "stamps": [[0, 0, 0, 0, 0, -300, 1, 0, 0]]}]
json.dump(d, open(sys.argv[2], 'w'))
d['strokes'] = [{"paint": 2, "shape": "circle", "size": 10, "stamps": [[30, -20, 20, 60, -60, 200, 1, 0, 0],
                                                                     [20, -20, 20, 50, -60, 200, 1, 0, 0]]}]
json.dump(d, open(sys.argv[3], 'w'))
PYEOF
	if [ -f "$WORK/plan/brush.json" ]; then
		"$SHIPGEN" build-plan "$WORK/plan/brush.json" --out "$WORK/plan/brush.SoH" > "$WORK/plan/brush.txt" 2>&1
		"$SHIPGEN" faces "$WORK/plan/brush.SoH" | sed -n '/part 1 Hull/,/^part/p' > "$WORK/plan/brush-faces.txt" 2>&1
		"$SHIPGEN" plan-flip "$WORK/plan/brush-small.json" "$WORK/plan/brush-turned.json" --turn > /dev/null 2>&1
		"$SHIPGEN" build-plan "$WORK/plan/brush-small.json" --out "$WORK/plan/brush-small.SoH" > "$WORK/plan/brush-small.txt" 2>&1
		"$SHIPGEN" build-plan "$WORK/plan/brush-turned.json" --out "$WORK/plan/brush-turned.SoH" > "$WORK/plan/brush-turned.txt" 2>&1
		count() { sed -n 's/.*Paint brushed in the 3D view: \([0-9]*\) hull.*/\1/p' "$1"; }
		top=$(sed -n 's/^ *\([0-9]*\) x .*paint #ffaa2828.*/\1/p' "$WORK/plan/brush-faces.txt")
		bottom=$(sed -n 's/^ *\([0-9]*\) x .*theme 0 .*/\1/p' "$WORK/plan/brush-faces.txt")
		sides=$(sed -n 's/^ *\([0-9]*\) x .*paint #ff969ba5.*/\1/p' "$WORK/plan/brush-faces.txt")
		small=$(count "$WORK/plan/brush-small.txt"); turned=$(count "$WORK/plan/brush-turned.txt")
		if grep -q 'Errors (0)' "$WORK/plan/brush.txt" && [ "${top:-0}" -gt 1000 ] && [ "${bottom:-0}" -gt 500 ] &&
				[ "${sides:-0}" -gt 1000 ] && [ "${small:-0}" -gt 5 ] && [ "${turned:-0}" -gt $((small * 3 / 4)) ] &&
				[ "${turned:-0}" -lt $((small * 5 / 4 + 1)) ] &&
				grep -q '"stamps"' "$WORK/plan/brush-turned.json"; then
			pass=$((pass+1))
			echo "  ok    paint brushed in the 3D view lands on the first faces in view only, and turns with the plan"
		else
			fail=$((fail+1))
			echo "  FAIL  paint brushed in the 3D view (top $top, bottom $bottom, sides $sides, small $small, turned $turned)"
			grep -E 'brushed|Errors|Error:' "$WORK/plan/brush.txt" | head -3
		fi
	else
		echo "  skip  paint brushed in the 3D view (needs python3)"
	fi
	# Door buttons: two on the walls either side of the door between the
	# engine room and the hall; the door's switches go on them and it is no
	# longer automatic (shipgen parts shows the switches).
	python3 - "$WORK/plan/example.json" "$WORK/plan/buttons.json" <<'PYEOF' 2>/dev/null
import json, sys
d = json.load(open(sys.argv[1]))
d['doors'][0]['buttons'] = [[63, 68], [65, 52]]
json.dump(d, open(sys.argv[2], 'w'), indent=1)
PYEOF
	if [ -f "$WORK/plan/buttons.json" ]; then
		"$SHIPGEN" build-plan "$WORK/plan/buttons.json" --out "$WORK/plan/buttons.SoH" > "$WORK/plan/buttons.txt" 2>&1
		"$SHIPGEN" parts "$WORK/plan/buttons.SoH" > "$WORK/plan/buttons-parts.txt" 2>&1
		if grep -q '^Door buttons : 2$' "$WORK/plan/buttons.txt" && grep -q 'Errors (0)' "$WORK/plan/buttons.txt" &&
				grep -q 'Warnings (0)' "$WORK/plan/buttons.txt" &&
				qgrep -E '  Door  \[Door\]  switches \(-2\.5, -50\.2, 4\.5\) \(7\.5, -49\.8, 4\.5\)' "$WORK/plan/buttons-parts.txt" &&
				[ "$(grep -cE '  Mesh  \[(Engine Room|Hall) 1\]  24 tris' "$WORK/plan/buttons-parts.txt")" = 2 ]; then
			pass=$((pass+1))
			echo "  ok    door buttons on the walls either side, with the door's switches on them"
		else
			fail=$((fail+1))
			echo "  FAIL  the door buttons are wrong"
			grep -E 'Door buttons|Errors|Warning' "$WORK/plan/buttons.txt"; grep -E '  Door  \[Door\]|Mesh' "$WORK/plan/buttons-parts.txt" | head -4
		fi
	else
		echo "  skip  door buttons (needs python3)"
	fi
	# A hull door's buttons: one inside on the wall beside it, where it was
	# clicked along the wall (not at the middle of a cell edge), and one
	# outside on the hull (off the grid), a hull part; the door's inside and
	# outside switches go on them.
	python3 - "$WORK/plan/example.json" "$WORK/plan/hullbuttons.json" <<'PYEOF' 2>/dev/null
import json, sys
d = json.load(open(sys.argv[1]))
d['doors'][2]['buttons'] = [[90.88, 127.84], [91.84, 128.96]]
json.dump(d, open(sys.argv[2], 'w'), indent=1)
PYEOF
	if [ -f "$WORK/plan/hullbuttons.json" ]; then
		"$SHIPGEN" build-plan "$WORK/plan/hullbuttons.json" --out "$WORK/plan/hullbuttons.SoH" > "$WORK/plan/hullbuttons.txt" 2>&1
		"$SHIPGEN" parts "$WORK/plan/hullbuttons.SoH" > "$WORK/plan/hullbuttons-parts.txt" 2>&1
		if grep -q '^Door buttons : 2$' "$WORK/plan/hullbuttons.txt" && grep -q 'Errors (0)' "$WORK/plan/hullbuttons.txt" &&
				! grep -q 'A button of a door' "$WORK/plan/hullbuttons.txt" &&
				qgrep -E '  Hull Door  \[Hull Door\]  switches \(-39\.8, -33\.2, 4\.5\) \(-42\.4, -32\.6, 4\.5\)' "$WORK/plan/hullbuttons-parts.txt" &&
				qgrep -E '  Hull  \[Hull Door\]  24 tris' "$WORK/plan/hullbuttons-parts.txt"; then
			pass=$((pass+1))
			echo "  ok    a hull door's buttons inside where clicked along the wall, and outside on the hull"
		else
			fail=$((fail+1))
			echo "  FAIL  a hull door's buttons are wrong"
			grep -E 'Door buttons|Errors|button' "$WORK/plan/hullbuttons.txt"; grep -E '  Hull Door  \[|\[Hull Door\]' "$WORK/plan/hullbuttons-parts.txt" | head -4
		fi
	else
		echo "  skip  hull door buttons (needs python3)"
	fi
	# A window two cells wide between the hall and the crew quarters, and a
	# balcony between the engine room and the hall; one more "window" on a
	# hull edge is not between two rooms and is dropped.
	python3 - "$WORK/plan/example.json" "$WORK/plan/openings.json" <<'PYEOF' 2>/dev/null
import json, sys
d = json.load(open(sys.argv[1]))
d['doors'] += [{"deck": 0, "side": 0, "x": 17, "y": 6, "row": 50, "kind": "window"},
               {"deck": 0, "side": 0, "x": 18, "y": 6, "row": 50, "kind": "window"},
               {"deck": 0, "side": 3, "x": 8, "y": 8, "row": 51, "kind": "balcony"},
               {"deck": 0, "side": 0, "x": 3, "y": 2, "row": 52, "kind": "window"}]
json.dump(d, open(sys.argv[2], 'w'), indent=1)
PYEOF
	if [ -f "$WORK/plan/openings.json" ]; then
		"$SHIPGEN" build-plan "$WORK/plan/openings.json" --out "$WORK/plan/openings.SoH" > "$WORK/plan/openings.txt" 2>&1
		"$SHIPGEN" parts "$WORK/plan/openings.SoH" > "$WORK/plan/openings-parts.txt" 2>&1
		if grep -q '^Inner windows: 1$' "$WORK/plan/openings.txt" && grep -q '^Balconies    : 1$' "$WORK/plan/openings.txt" &&
				grep -q '^Doors        : 3$' "$WORK/plan/openings.txt" && grep -q 'Errors (0)' "$WORK/plan/openings.txt" &&
				[ "$(grep -c '  Window  \[Hall 1\]  2 tris.* y -4\.7\.\.4\.7' "$WORK/plan/openings-parts.txt")" = 2 ]; then
			pass=$((pass+1))
			echo "  ok    a window and a balcony between rooms"
		else
			fail=$((fail+1))
			echo "  FAIL  the window or balcony between rooms is wrong"
			grep -E 'Inner|Balcon|Doors  |Errors|Warning' "$WORK/plan/openings.txt"; grep 'Window  \[Hall' "$WORK/plan/openings-parts.txt"
		fi
	else
		echo "  skip  openings between rooms (needs python3)"
	fi
	# Stairs from the hall up into the bridge, three cells long: a sloped
	# Barrier to walk on and steps to see (as in the user's aircraft
	# factory), a walk path up the slope (floor to floor), a rail round the
	# opening above, and no walk path across the opening.
	sed -e 's|^    "stairs": \[$|    "stairs": [ {"deck": 0, "x": 18, "y": 8, "side": 1}|' \
		"$WORK/plan/example.json" > "$WORK/plan/stairs.json"
	"$SHIPGEN" build-plan "$WORK/plan/stairs.json" --out "$WORK/plan/stairs.SoH" > "$WORK/plan/stairs.txt" 2>&1
	"$SHIPGEN" parts "$WORK/plan/stairs.SoH" > "$WORK/plan/stairs-parts.txt" 2>&1
	if grep -q '^Stairs       : 1$' "$WORK/plan/stairs.txt" && grep -q 'Errors (0)' "$WORK/plan/stairs.txt" &&
			[ "$(grep -c 'Barrier  \[Ladder (stairs) Hall 1 to Bridge 1\]' "$WORK/plan/stairs-parts.txt")" = "4" ] &&
			grep -E 'Walk Path .* z 3\.8\.\.13\.8$' "$WORK/plan/stairs-parts.txt" > /dev/null &&
			! awk '/Walk Path .* z 13\.8\.\.13\.8$/{ for(i=1;i<=NF;i++){ if($i=="x") split($(i+1),a,"\\.\\."); if($i=="y") split($(i+1),b,"\\.\\.") } if(a[2] > -4.4 && a[1] < -0.6 && b[2] > 0.7 && b[1] < 14.8) bad=1 } END{ exit bad?0:1 }' "$WORK/plan/stairs-parts.txt"; then
		pass=$((pass+1))
		echo "  ok    stairs climb from the hall into the bridge, with a rail round the opening"
	else
		fail=$((fail+1))
		echo "  FAIL  the stairs are wrong"
		grep -E '^Stairs|Errors|Warning' "$WORK/plan/stairs.txt" | head -5
		grep -E 'stairs|z 0\.5\.\.10\.5' "$WORK/plan/stairs-parts.txt" | head -8
	fi
	check "the plan with stairs" "$WORK/plan/stairs.SoH"
	# Stairs and ramps 1 to 3 cells wide, steep, normal and gentle, in one
	# big room under another: all 18 are built, the three slopes are of
	# different lengths, and they stay when the plan is mirrored (the far
	# lane becomes the first) and turned.
	python3 - "$WORK/plan/example.json" "$WORK/plan/flights.json" <<'PY'
import json, sys
p = json.load(open(sys.argv[1]))
W, D = 40, 32
def rle(vals):
    out = []; prev = None; n = 0
    for v in vals:
        if v == prev: n += 1
        else:
            if prev is not None: out.append("%d*%d" % (n, prev))
            prev = v; n = 1
    out.append("%d*%d" % (n, prev)); return ",".join(out)
layers = []
for d in range(2):
    inside = [0 < x < W - 1 and 0 < y < D - 1 for y in range(D) for x in range(W) for k in range(4)]
    layers.append({"hull": rle([1 if i else 0 for i in inside]), "room": rle([d if i else -1 for i in inside]),
                   "paint": rle([0] * len(inside))})
p.update(width=W, depth=D, layers=layers, doors=[], windows=[], ladders=[], parking=[], name="Flights")
p['rooms'] = [{"colour": "#dc8246", "label": "Hall 1", "type": "Hallway"}, {"colour": "#5a8cdc", "label": "Bridge 1", "type": "Bridge"}]
stairs = []
for kind, x0 in [('', 2), ('ramp', 20)]:
    y = 2
    for slope in ['steep', '', 'gentle']:
        for w in [1, 2, 3]:
            stairs.append({"deck": 0, "x": x0, "y": y, "side": 1, "kind": kind, "slope": slope, "width": w})
            y += w + 1
p['stairs'] = stairs
json.dump(p, open(sys.argv[2], 'w'))
PY
	"$SHIPGEN" build-plan "$WORK/plan/flights.json" --out "$WORK/plan/flights.SoH" > "$WORK/plan/flights.txt" 2>&1
	"$SHIPGEN" plan-flip "$WORK/plan/flights.json" "$WORK/plan/flights-mirror.json" --mirror --turn > /dev/null 2>&1
	"$SHIPGEN" build-plan "$WORK/plan/flights-mirror.json" --out "$WORK/plan/flights-mirror.SoH" > "$WORK/plan/flights-mirror.txt" 2>&1
	"$SHIPGEN" parts "$WORK/plan/flights.SoH" > "$WORK/plan/flights-parts.txt" 2>&1
	lengths=$(awk '/Walk Path/{ for(i=1;i<=NF;i++){ if($i=="y") split($(i+1),b,"\\.\\."); if($i=="z") split($(i+1),z,"\\.\\.") } if(z[2]-z[1] > 8) print b[2]-b[1] }' "$WORK/plan/flights-parts.txt" | sort -un | wc -l)
	if grep -q '^Stairs       : 18$' "$WORK/plan/flights.txt" && grep -q 'Errors (0)' "$WORK/plan/flights.txt" &&
			grep -q '^Stairs       : 18$' "$WORK/plan/flights-mirror.txt" &&
			[ "$(grep -c '(ramp) Hall 1 to Bridge 1' "$WORK/plan/flights-parts.txt")" -gt 0 ] && [ "$lengths" -ge 5 ]; then
		pass=$((pass+1))
		echo "  ok    stairs and ramps 1 to 3 cells wide, steep, normal and gentle, also mirrored and turned"
	else
		fail=$((fail+1))
		echo "  FAIL  stairs and ramps of several widths and slopes ($lengths lengths)"
		grep -E '^Stairs|Errors|left out' "$WORK/plan/flights.txt" "$WORK/plan/flights-mirror.txt" | head -8
	fi
	check "the plan with stairs and ramps" "$WORK/plan/flights.SoH"
	# Joined windows, lower: the four bridge windows on each side are one
	# long window each; in the bow, windows that line up join too,
	# from 2 ft above the bridge floor (10.5) to 7 ft.
	sed -e 's|^    "joinWindows": false|    "joinWindows": true|' -e 's|^    "windowSill": 3|    "windowSill": 2|' \
		-e 's|^    "windowTop": 7.5|    "windowTop": 7|' \
		"$WORK/plan/example.json" > "$WORK/plan/joined.json"
	"$SHIPGEN" build-plan "$WORK/plan/joined.json" --out "$WORK/plan/joined.SoH" > "$WORK/plan/joined.txt" 2>&1
	if grep -q '^Windows      : 22$' "$WORK/plan/joined.txt" && grep -q 'Errors (0)' "$WORK/plan/joined.txt" &&
			[ "$("$SHIPGEN" parts "$WORK/plan/joined.SoH" | grep -cE '  Window  \[Bridge 1\] .* y 10\.5\.\.29\.5  z 12\.5\.\.17\.5$')" = "2" ]; then
		pass=$((pass+1))
		echo "  ok    windows side by side join into one, at the sill and top asked for"
	else
		fail=$((fail+1))
		echo "  FAIL  joined windows are wrong"
		grep -E '^Windows|Errors' "$WORK/plan/joined.txt"
		"$SHIPGEN" parts "$WORK/plan/joined.SoH" | grep '  Window  ' | head -4
	fi
	check "the plan with joined windows" "$WORK/plan/joined.SoH"
	# The hull sloped between the decks: closed, more volume than stepped
	# (sloping only adds hull: the drawn triangles are the least it may be),
	# no room outside it.
	sed -e 's|^    "slopedDecks": false|    "slopedDecks": true|' "$WORK/plan/example.json" > "$WORK/plan/sloped.json"
	"$SHIPGEN" build-plan "$WORK/plan/sloped.json" --out "$WORK/plan/sloped.SoH" > "$WORK/plan/sloped.txt" 2>&1
	stepped=$(sed -n 's/^Hull         : .* about \([0-9]*\) cubic meters$/\1/p' "$WORK/plan/build.txt")
	sloped=$(sed -n 's/^Hull         : .* about \([0-9]*\) cubic meters$/\1/p' "$WORK/plan/sloped.txt")
	if [ -n "$sloped" ] && [ -n "$stepped" ] && [ "$sloped" -gt "$stepped" ] && grep -q 'Errors (0)' "$WORK/plan/sloped.txt" &&
			! grep -q 'could not be sloped' "$WORK/plan/sloped.txt" &&
			"$SHIPGEN" inspect "$WORK/plan/sloped.SoH" | qgrep 'Rooms outside the hull: 0'; then
		pass=$((pass+1))
		echo "  ok    the hull slopes between the decks ($stepped m3 stepped, $sloped m3 sloped), rooms inside"
	else
		fail=$((fail+1))
		echo "  FAIL  the sloped hull is wrong ($stepped m3 stepped, $sloped m3 sloped)"
		grep -E '^Hull|Errors|sloped' "$WORK/plan/sloped.txt" | head -4
	fi
	check "the plan with a sloped hull" "$WORK/plan/sloped.SoH"
	# Room surfaces have their normals pointing into the room (as in the
	# user's scout), and a hull door's switches are in reach: inside the room
	# and just outside the hull, 4 ft up, not in the middle of the door.
	if grep -qE 'Hull Door  \[Hull Door\]  switches \([-0-9.]+, [-0-9.]+, 4\.5\) \([-0-9.]+, [-0-9.]+, 4\.5\)' "$WORK/plan/parts.txt"; then
		pass=$((pass+1))
		echo "  ok    the hull door's switches are inside and outside, 4 ft up"
	else
		fail=$((fail+1))
		echo "  FAIL  the hull door's switches are not where they can be reached"
		grep 'Hull Door  \[' "$WORK/plan/parts.txt" | head -2
	fi
else
	fail=$((fail+1))
	echo "  FAIL  the example plan did not build"
	head -20 "$WORK/plan/build.txt"
fi

echo
echo "== The Aether kit =="
if "$SHIPGEN" kit all --out "$WORK/kit" > "$WORK/kit.txt" 2>&1; then
	pass=$((pass+1))
	echo "  ok    every blueprint of the Aether kit is accepted by the engine"
else
	fail=$((fail+1))
	echo "  FAIL  a blueprint of the Aether kit has errors"
	grep -E "^==|Error" "$WORK/kit.txt" | head -10
fi
for design in "$WORK/kit"/*.SoH; do
	[ -e "$design" ] || continue
	check "the kit / $(basename "$design")" "$design"
done

echo "== The graphical tool =="
if [ -x "$SHIPGEN_GUI" ]; then
	# The preview needs a real OpenGL context, which the offscreen platform
	# does not give it. Xvfb is used when it is available so that the 3D view
	# is actually drawn and can be checked; otherwise the tool is only
	# started, which still catches a crash on the way up.
	XVFB_PID=""
	GUI_DISPLAY=""
	if [ "$ON_MAC" = 0 ] && [ -x "$TC/x11/Xvfb" ]; then
		"$TC/x11/Xvfb" :99 -screen 0 1280x900x24 > "$WORK/xvfb.log" 2>&1 &
		XVFB_PID=$!
		sleep 1
		if kill -0 "$XVFB_PID" 2>/dev/null; then
			GUI_DISPLAY=:99
		else
			XVFB_PID=""
		fi
	fi

	GUI_DESIGN=$(ls "$WORK"/paint/*.SoH 2>/dev/null | head -1)
	GUI_ARGS=(--screenshot "$WORK/gui.png" --screenshot-preview "$WORK/preview.png")
	[ -n "$GUI_DESIGN" ] && GUI_ARGS+=(--open "$GUI_DESIGN")

	run_gui() {
		if [ -n "$GUI_DISPLAY" ]; then
			DISPLAY="$GUI_DISPLAY" LIBGL_ALWAYS_SOFTWARE=1 timeout 30 "$SHIPGEN_GUI" "$@"
		else
			QT_QPA_PLATFORM=offscreen timeout 30 "$SHIPGEN_GUI" "$@"
		fi
	}

	if run_gui "${GUI_ARGS[@]}" > "$WORK/gui.log" 2>&1; then
		pass=$((pass+1))
		echo "  ok    the graphical tool starts"
		if [ -n "$GUI_DISPLAY" ] || [ "$ON_MAC" = 1 ]; then
			if [ "$ON_MAC" = 1 ]; then
				preview_size=$(stat -f %z "$WORK/preview.png" 2>/dev/null || echo 0)
			else
				preview_size=$(stat -c %s "$WORK/preview.png" 2>/dev/null || echo 0)
			fi
			if [ "$preview_size" -gt 4000 ]; then
				pass=$((pass+1))
				echo "  ok    the 3D view draws the painted model ($preview_size bytes)"
			else
				fail=$((fail+1))
				echo "  FAIL  the 3D view is empty ($preview_size bytes)"
			fi
		fi
	else
		fail=$((fail+1))
		echo "  FAIL  the graphical tool did not start"
		head -5 "$WORK/gui.log"
	fi

	SHIPGEN_DESIGNER="$HERE/build/bin/shipgen-designer"
	if [ -x "$SHIPGEN_DESIGNER" ] && { [ -n "$GUI_DISPLAY" ] || [ "$ON_MAC" = 1 ]; }; then
		if DISPLAY="$GUI_DISPLAY" LIBGL_ALWAYS_SOFTWARE=1 timeout 60 "$SHIPGEN_DESIGNER" --open "$WORK/plan/example.json" \
				--step 6 --build --screenshot "$WORK/designer.png" > "$WORK/designer.log" 2>&1; then
			pass=$((pass+1))
			echo "  ok    the designer starts and builds the example plan"
		else
			fail=$((fail+1))
			echo "  FAIL  the designer did not start"
			head -5 "$WORK/designer.log"
		fi
	fi
	# A plan from a 3D model in the designer itself, in the background with
	# its progress window: the plan must be kept when the window closes
	# (closing it counted as Stop and threw every plan away in 0.3.0-alpha).
	if [ -x "$SHIPGEN_DESIGNER" ]; then
		QT_QPA_PLATFORM=offscreen timeout 120 "$SHIPGEN_DESIGNER" --from-model "$HERE/testdata/testhull.stl" --length 120 \
				--step 2 --screenshot "$WORK/designer-model.png" > "$WORK/designer-model.log" 2>&1
		if grep -q '^plan made from the model$' "$WORK/designer-model.log" && [ -s "$WORK/designer-model.png" ]; then
			pass=$((pass+1))
			echo "  ok    the designer makes a plan from a 3D model and keeps it"
		else
			fail=$((fail+1))
			echo "  FAIL  the designer did not keep the plan from the model"
			head -5 "$WORK/designer-model.log"
		fi
	fi

	# Updates: previews offered only with the setting (on in a preview copy),
	# a full release over its previews, and the new AppImage under the old
	# name with the old one kept (the latest backup only).
	mkdir -p "$WORK/update"
	cat > "$WORK/update/releases.json" <<'EOF'
[{"tag_name":"preview-0.4.1-2","prerelease":true,"name":"0.4.1-preview-2","assets":[{"name":"shipgen-designer-0.4.1-preview-2-x86_64.AppImage","browser_download_url":"u","size":1}]},
 {"tag_name":"preview-0.4.1","prerelease":true,"name":"0.4.1-preview","assets":[]},
 {"tag_name":"v0.4.0","prerelease":false,"name":"0.4.0","assets":[{"name":"shipgen-designer-0.4.0-x86_64.AppImage","browser_download_url":"u","size":1}]}]
EOF
	sed 's/"tag_name":"v0.4.0","prerelease":false,"name":"0.4.0"/"tag_name":"v0.4.1","prerelease":false,"name":"0.4.1"/' \
		"$WORK/update/releases.json" > "$WORK/update/released.json"
	pick() { QT_QPA_PLATFORM=offscreen "$SHIPGEN_DESIGNER" --pick-update "$@" 2>/dev/null; }
	echo old > "$WORK/update/shipgen-designer-x86_64.AppImage"
	echo older > "$WORK/update/shipgen-designer-x86_64.AppImage.0.3.9.bak"
	echo new > "$WORK/update/download.part"
	replaced=$(QT_QPA_PLATFORM=offscreen "$SHIPGEN_DESIGNER" --replace-keeping-name \
		"$WORK/update/shipgen-designer-x86_64.AppImage,$WORK/update/download.part,0.4.0" 2>/dev/null)
	if [ "$(pick "$WORK/update/releases.json" --update-as 0.3.9)" = "0.4.0 shipgen-designer-0.4.0-x86_64.AppImage" ] &&
			[ "$(pick "$WORK/update/releases.json" --update-as 0.4.0)" = "none" ] &&
			[ "$(pick "$WORK/update/releases.json" --update-as 0.4.0 --update-previews on)" = "0.4.1-preview-2 shipgen-designer-0.4.1-preview-2-x86_64.AppImage" ] &&
			[ "$(pick "$WORK/update/releases.json" --update-as 0.4.1-preview)" = "0.4.1-preview-2 shipgen-designer-0.4.1-preview-2-x86_64.AppImage" ] &&
			[ "$(pick "$WORK/update/releases.json" --update-as 0.4.1-preview --update-previews off)" = "none" ] &&
			pick "$WORK/update/released.json" --update-as 0.4.1-preview-2 | grep -q '^0\.4\.1 ' &&
			[ "$replaced" = "replaced, kept shipgen-designer-x86_64.AppImage.0.4.0.bak" ] &&
			[ "$(cat "$WORK/update/shipgen-designer-x86_64.AppImage")" = new ] &&
			[ -x "$WORK/update/shipgen-designer-x86_64.AppImage" ] &&
			[ "$(cat "$WORK/update/shipgen-designer-x86_64.AppImage.0.4.0.bak")" = old ] &&
			[ ! -e "$WORK/update/shipgen-designer-x86_64.AppImage.0.3.9.bak" ] && [ ! -e "$WORK/update/download.part" ]; then
		pass=$((pass+1))
		echo "  ok    updates: previews only when asked for, and the new AppImage under the old name with the old one kept"
	else
		fail=$((fail+1))
		echo "  FAIL  updates: previews or the AppImage replacement went wrong ($replaced)"
	fi

	if [ -n "$XVFB_PID" ]; then
		kill "$XVFB_PID" 2>/dev/null || true
		wait "$XVFB_PID" 2>/dev/null || true
	fi
else
	echo "  (the graphical tool was not built)"
fi

echo
echo "$pass checks passed, $validated blueprints validated cleanly, $fail with errors."
[ "$fail" = "0" ]
