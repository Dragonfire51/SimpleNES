#!/bin/sh
# Keep the comparison ROMs in a private repository so a fresh sandbox can pull
# them instead of having to be handed the files again.
#
#   tools/roms.sh push [repo]    upload everything in $ROMS_DIR
#   tools/roms.sh pull [repo]    restore $ROMS_DIR from the repository
#   tools/roms.sh verify [repo]  pull into a scratch dir and compare
#
# `repo` defaults to $ROMS_REPO and then to Dragonfire51/snes-test-roms. The
# directory defaults to /workspace/roms, outside the checkout on purpose: the
# ROMs are copyrighted and must not land in the public SimpleNES tree.
# push goes through git so the credential helper supplies the token; pull uses
# the REST API with $GITHUB_TOKEN, which keeps it to one file at a time.

set -u

repo=${2:-${ROMS_REPO:-Dragonfire51/snes-test-roms}}
dir=${ROMS_DIR:-/workspace/roms}
action=${1:-}

die() { echo "roms: $*" >&2; exit 1; }

case $action in
push)
    [ -d "$dir" ] || die "no $dir"
    case $repo in
    */SimpleNES) die "refusing to put ROMs in the public emulator repo" ;;
    esac
    set -- "$dir"/*.sfc
    [ -e "$1" ] || die "no .sfc files in $dir"
    tmp=$(mktemp -d) || exit 1
    trap 'rm -rf "$tmp"' EXIT
    git clone -q "https://github.com/$repo.git" "$tmp/clone" ||
        die "cannot clone $repo (private: check the app has access)"
    cp "$@" "$tmp/clone/" || die "copy failed"
    cat > "$tmp/clone/README.md" <<'EOF'
Reference SNES ROMs used to diff SimpleNES against snes9x. Private: the ROMs
are copyrighted, so they live here and not in the emulator repository.
EOF
    git -C "$tmp/clone" add -A
    if git -C "$tmp/clone" diff --cached --quiet; then
        echo "roms: $repo is already up to date"
        exit 0
    fi
    git -C "$tmp/clone" -c user.name=openhands \
        -c user.email=openhands@all-hands.dev \
        commit -q -m "Reference ROMs: $(basename -a "$@" | sed 's/\.sfc$//' | tr '\n' ' ')"
    git -C "$tmp/clone" push -q origin HEAD || die "push to $repo failed"
    echo "roms: pushed $(basename -a "$@" | tr '\n' ' ') to $repo"
    ;;
pull)
    [ -n "${GITHUB_TOKEN:-}" ] || die "GITHUB_TOKEN is not set"
    mkdir -p "$dir" || exit 1
    api="https://api.github.com/repos/$repo/contents"
    names=$(curl -fsSL -H "Authorization: Bearer $GITHUB_TOKEN" \
                 -H "Accept: application/vnd.github+json" "$api" |
            python3 -c 'import json,sys
d = json.load(sys.stdin)
if isinstance(d, dict):
    sys.exit(d.get("message", "listing failed"))
for entry in d:
    if entry["type"] == "file" and entry["name"].endswith(".sfc"):
        print(entry["name"], entry["size"])') ||
        die "cannot list $repo (private: check the app has access)"
    [ -n "$names" ] || die "no .sfc files in $repo"
    echo "$names" | while read -r name size; do
        if [ -f "$dir/$name" ] && [ "$(wc -c < "$dir/$name")" -eq "$size" ]; then
            echo "roms: $name already present"
            continue
        fi
        curl -fsSL -H "Authorization: Bearer $GITHUB_TOKEN" \
             -H "Accept: application/vnd.github.raw" "$api/$name" \
             -o "$dir/$name.part" || die "download of $name failed"
        mv "$dir/$name.part" "$dir/$name"
        echo "roms: $name ($size bytes)"
    done
    ;;
verify)
    # Round trip: pull into a scratch directory and compare the checksums, so a
    # push is only trusted once the files come back byte for byte.
    [ -d "$dir" ] || die "no $dir"
    tmp=$(mktemp -d) || exit 1
    trap 'rm -rf "$tmp"' EXIT
    ROMS_DIR=$tmp sh "$0" pull "$repo" >/dev/null || die "pull into $tmp failed"
    status=0
    for file in "$dir"/*.sfc; do
        name=$(basename "$file")
        if [ ! -f "$tmp/$name" ]; then
            echo "roms: $name missing from $repo" >&2
            status=1
        elif cmp -s "$file" "$tmp/$name"; then
            echo "roms: $name ok $(wc -c < "$file") bytes"
        else
            echo "roms: $name differs" >&2
            status=1
        fi
    done
    exit $status
    ;;
*)
    echo "usage: tools/roms.sh push|pull|verify [repo]" >&2
    exit 2
    ;;
esac
