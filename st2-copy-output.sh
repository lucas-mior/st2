#!/bin/sh

# The first token of the last nonblank line is the prompt identifier.
# Match it literally, at the start of a line, rather than as a regexp.
tmpdir=$(mktemp -d) || exit 1
trap 'rm -rf "$tmpdir"' EXIT
trap 'exit 1' HUP INT TERM
cat > "$tmpdir/input" || exit 1

awk '
    NR == FNR {
        if (NF) {
            prompt = "x" $1
            last = FNR
        }
        next
    }
    FNR < last && ("x" $1) == prompt {
        entries[++count] = sprintf("%d: %s", FNR, $0)
    }
    END {
        for (i = count; i > 0; i--) print entries[i]
    }
' "$tmpdir/input" "$tmpdir/input" > "$tmpdir/menu" || exit 1

[ -s "$tmpdir/menu" ] || exit 0
chosen=$(dmenu -w "$1" -p 'Copy output?' -i -l 10 < "$tmpdir/menu") || exit 0
[ -n "$chosen" ] || exit 0
grep -Fxq -- "$chosen" "$tmpdir/menu" || exit 1
start=${chosen%%:*}

# Identify the selected occurrence by line number, not by command text.
awk -v start="$start" '
    NR == start { prompt = "x" $1; print; next }
    NR > start {
        if (("x" $1) == prompt) exit
        print
    }
' "$tmpdir/input" > "$tmpdir/output" || exit 1

xclip -selection clipboard < "$tmpdir/output"
