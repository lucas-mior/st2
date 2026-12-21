#!/bin/sh -e

# shellcheck disable=SC2086

dir=$(dirname "$(readlink -f "$0")")
cd "$dir" || exit
# shellcheck source=./cbase/common.sh
. ./cbase/common.sh

program=$(common_get_program "$0")
script=$(basename "$0")
common_build_parse_args "$@"

case "$mode" in
build|cachegrind|callgrind|check|perf)
    ;;
cross|debug|debug-fast|fast_feedback)
    ;;
install|run|test|test_all|uninstall|valgrind)
    ;;
*)
    common_build_unknown_mode
    ;;
esac

mkdir -p gen
script_to_header() {
    var_name=$1

    printf 'static unsigned char %s[] = {\n' "$var_name"
    od -An -tx1 -v \
        | awk '{
            for (i = 1; i <= NF; i += 1) {
                printf "    0x%s,\n", $i
            }
        }'
    printf '};\n'
    printf 'static unsigned int %s_len = sizeof(%s);\n' \
        "$var_name" "$var_name"
}

st2_gen_script_header() {
    sh_in=$1
    var_name=$2
    hdr_out=$3

    common_cdepends_check "$hdr_out" "" \
        --dep "$sh_in" --dep "$0" --key "$var_name"
    if [ "$COMMON_CDEPENDS_VERDICT" = stale ]; then
        trace_on
        { cat "$sh_in"; printf '\0'; } \
            | script_to_header "$var_name" > "${hdr_out}.tmp"
        if [ -f "$hdr_out" ] && cmp -s "$hdr_out" "${hdr_out}.tmp"; then
            rm -f "${hdr_out}.tmp"
        else
            mv -f "${hdr_out}.tmp" "$hdr_out"
        fi
        trace_off
        common_cdepends_record "$hdr_out" ""
    fi
}

st2_gen_script_header st2-copy-output.sh st_copy_output gen/copy_output.h
st2_gen_script_header st2-copy-url.sh st_copy_url gen/copy_url.h
cd "$dir" || exit
common_build_print_invocation "$script"

if [ "$mode" = perf ]; then
    if [ "$(uname -s)" != Linux ]; then
        error "perf mode requires Linux.\n"
        exit 1
    fi
    if ! common_command_exists perf; then
        error "perf is required for perf mode.\n"
        exit 1
    fi
fi
PREFIX="${PREFIX:-/usr/local}"
DESTDIR="${DESTDIR:-/}"
exe="bin/$program"
mkdir -p "$(dirname "$exe")"
CC=$(common_get_compiler "$mode")
case "$(uname -a)" in
*MINGW*|*MSYS*|*CYGWIN*|*mingw*|*msys*|*cygwin*|*windows*)
    ;;
*)
    CFLAGS="$CFLAGS -pthread"
    ;;
esac

CPPFLAGS="$CPPFLAGS -I. -Icbase -Igen"
CPPFLAGS="$CPPFLAGS $(pkg-config --cflags x11)"
CPPFLAGS="$CPPFLAGS $(pkg-config --cflags xft)"
CPPFLAGS="$CPPFLAGS $(pkg-config --cflags fontconfig)"
CPPFLAGS="$CPPFLAGS $(pkg-config --cflags freetype2)"
CPPFLAGS="$CPPFLAGS $(pkg-config --cflags harfbuzz)"
CPPFLAGS="$CPPFLAGS $(pkg-config --cflags imlib2)"
CPPFLAGS="$CPPFLAGS $(pkg-config --cflags libutf8proc)"

CFLAGS="$CFLAGS -std=c11"
CFLAGS="$CFLAGS -Wfatal-errors"

LDFLAGS="$LDFLAGS -lm"
LDFLAGS="$LDFLAGS $(pkg-config --libs x11)"
LDFLAGS="$LDFLAGS $(pkg-config --libs xft)"
LDFLAGS="$LDFLAGS $(pkg-config --libs fontconfig)"
LDFLAGS="$LDFLAGS $(pkg-config --libs freetype2)"
LDFLAGS="$LDFLAGS $(pkg-config --libs harfbuzz)"
LDFLAGS="$LDFLAGS $(pkg-config --libs imlib2)"
LDFLAGS="$LDFLAGS $(pkg-config --libs libutf8proc)"
case "$(uname -a)" in
*FreeBSD*|*NetBSD*|*OpenBSD*)
    LDFLAGS="$LDFLAGS -lutil"
    ;;
esac
if [ "$mode" = "cross" ]; then
    common_build_cross_all
    cross="$target"
    CC="zig cc"
    CFLAGS="$CFLAGS -target $cross"
    case $cross in
    x86_64-macos|aarch64-macos)
        CFLAGS="$CFLAGS -fno-lto"
        ;;
    *windows*)
        exe="bin/$program.exe"
        ;;
    esac
fi
case "$mode" in
debug)
    CFLAGS="$CFLAGS -g3"
    CPPFLAGS="$CPPFLAGS -DDEBUGGING=1"
    exe="bin/$program"
    ;;
debug-fast)
    CFLAGS="$CFLAGS -g2 -O2 -flto -march=native -ftree-vectorize"
    CFLAGS="$CFLAGS -fsanitize-trap=undefined"
    CPPFLAGS="$CPPFLAGS -DDEBUGGING=1"
    ;;
valgrind)
    CFLAGS="$CFLAGS -g3 -Og -ftree-vectorize"
    CPPFLAGS="$CPPFLAGS -DDEBUGGING=1"
    ;;
callgrind)
    CFLAGS="$CFLAGS -g3 -O2 -ftree-vectorize"
    ;;
test)
    CFLAGS="$CFLAGS -g3 -DDEBUGGING=1"
    ;;
check)
    CC=gcc
    CFLAGS="$CFLAGS -DDEBUGGING=1 -fanalyzer"
    ;;
build|run|perf)
    CFLAGS="$CFLAGS -O2 -flto -march=native -ftree-vectorize"
    if [ "$mode" = perf ]; then
        CFLAGS="$CFLAGS -fno-omit-frame-pointer -g"
    fi
    ;;
fast_feedback)
    ;;
cross)
    CFLAGS="$CFLAGS -O2"
    ;;
esac

case "$mode" in
fast_feedback)
    trace_on
    $CC $CPPFLAGS $CFLAGS src/main.c -o "$exe" $LDFLAGS && "$exe"
    trace_off
    ;;
build|debug|debug-fast|run|valgrind|callgrind|cross|perf)
    common_build_tags cbase src
    trace_on
    $CC $CPPFLAGS $CFLAGS src/main.c -o "$exe" $LDFLAGS
    # $CC $CPPFLAGS $CFLAGS -Wno-unused-variable \
    #     src/test_resize_scroll.c -o bin/test_resize_scroll $LDFLAGS
    if [ $mode = "run" ]; then
        $exe
    fi
    trace_off
    ;;
install)
    if [ ! -f bin/st2 ]; then
        "$0" build
    fi
    trace_on

    mkdir -p ${DESTDIR}${PREFIX}/bin
    install -Dm755 bin/st2 ${DESTDIR}${PREFIX}/bin/st2
    mkdir -p ${DESTDIR}${PREFIX}/man/man1
    chmod 644 ${DESTDIR}${PREFIX}/man/man1/st2.1
    tic -sx st2.info

    trace_off

    echo "Please see the README regarding the terminfo entry of st2."
    ;;
test)
    TEST_STDIN=/dev/null \
        common_test "$target"
    exit
    ;;
uninstall)
    rm -f ${DESTDIR}${PREFIX}/bin/st2
    rm -f ${DESTDIR}${MANPREFIX}/man1/st2.1
    ;;
esac
case "$mode" in
valgrind)
    vg_flags="$vg_flags --error-exitcode=1"
    vg_flags="$vg_flags --leak-check=no"
    # vg_flags="$vg_flags --show-leak-kinds=definite"
    # vg_flags="$vg_flags --errors-for-leak-kinds=definite"
    vg_flags="$vg_flags --track-origins=yes"
    # vg_flags="$vg_flags --suppressions=valgrind.supress"
    # vg_flags="$vg_flags --gen-suppressions=yes"
    vg_flags="$vg_flags --main-stacksize=18388608"
    trace_on
    valgrind $vg_flags -s --tool=memcheck bin/$program
    trace_off
    exit
    ;;
callgrind)
    out="callgrind_$(date +%s).callgrind"
    trace_on
    valgrind --tool=callgrind --callgrind-out-file="$out" \
        bin/$program -e vim "$HOME/imgs/00teste/test.md"
    kcachegrind "$out"
    trace_off
    exit
    ;;
cachegrind)
    out="cachegrind_$(date +%s).callgrind"
    trace_on
    valgrind --tool=cachegrind --cachegrind-out-file="$out" bin/$program
    kcachegrind "$out"
    trace_off
    exit
    ;;
check)
    set +e
    CC=gcc CFLAGS="-fanalyzer -fdiagnostics-color=never" ./build.sh
    CFLAGS="--analyze -Xanalyzer -analyzer-output=text"
    CFLAGS="$CFLAGS -Xanalyzer -analyzer-werror"
    CFLAGS="$CFLAGS -Xanalyzer -analyzer-opt-analyze-headers"
    CFLAGS="$CFLAGS -Wno-unused-command-line-argument"
    CFLAGS="$CFLAGS -fno-color-diagnostics"
    CC=clang CFLAGS="$CFLAGS" ./build.sh
    echo "static analysis finished."
    exit
    ;;
esac
trace_off
if [ "$mode" = "test_all" ]; then
    common_build_test_all "debug build test" gcc tcc clang "zig cc"
fi

if [ "$mode" = perf ]; then
    perf_exe="$exe"
    perf_base=${perf_exe##*/}
    shift
    perf_out=${PERF_OUT:-${perf_base}.perf}
    perf_flags=${PERF_FLAGS:--F 999 -e cycles:u --call-graph fp --no-inherit}
    perf_stat_flags=${PERF_STAT_FLAGS:--r 2 -d -d --no-inherit}
    mkdir -p "$(dirname "$perf_out")"
    rm -f "$perf_out.data" "$perf_out.flat.txt" \
        "$perf_out.inclusive.txt" "$perf_out.callgraph.txt"

    perf_input_mb=${PERF_INPUT_MB:-200}
    case "$perf_input_mb" in
    0*|*[!0-9]*)
        error "PERF_INPUT_MB must be a positive integer (in MB).\n"
        exit 1
        ;;
    esac
    mkdir -p .cache
    perf_input=".cache/$perf_base-perf-input-v3-${perf_input_mb}MB.utf8"
    if [ -f "$perf_input" ] &&
        [ "$(stat -c %s "$perf_input")" = "${perf_input_mb}000000" ]; then
        echo "Reusing cached UTF-8 benchmark input: $perf_input"
    else
        if ! common_command_exists python3; then
            error "python3 is required to generate the perf input.\n"
            exit 1
        fi
        perf_tmp=$(mktemp "$perf_input.XXXXXXXX")
        trap 'rm -f "$perf_tmp"' 0
        trap 'exit 129' HUP
        trap 'exit 130' INT
        trap 'exit 143' TERM
        echo "Generating $perf_input_mb MB UTF-8 benchmark input: $perf_input"
        python3 - "$perf_tmp" "$perf_input_mb" <<'PYTHON'
import random
import sys

# Printable ASCII, Latin-1, CJK ideographs and emoji, respectively.
alphabets = [
    [chr(u) for u in range(0x20, 0x7f)],
    [chr(u) for u in range(0xc0, 0x100)],
    [chr(u) for u in range(0x4e00, 0x5000)],
    [chr(u) for u in range(0x1f600, 0x1f650)],
]
rng = random.Random(0)
with open(sys.argv[1], "wb") as output:
    # Approximately 40%, 30%, 20%, 10% of bytes in each 1 MB batch.
    counts = (399_999, 150_000, 66_667, 25_000)
    for _ in range(int(sys.argv[2])):
        chars = []
        for alphabet, count in zip(alphabets, counts):
            chars.extend(rng.choices(alphabet, k=count))
        rng.shuffle(chars)
        output.write("".join(chars).encode("utf-8"))
PYTHON
        mv -fT "$perf_tmp" "$perf_input"
        trap - 0 HUP INT TERM
    fi

    trace_on
    perf record $perf_flags -o "$perf_out.data" \
        -- "$perf_exe" $PERF_ARGS "$@" -e /usr/bin/cat "$perf_input"
    perf report --stdio -i "$perf_out.data" --no-children \
        --sort=dso,symbol --percent-limit=0.1 -g none \
        > "$perf_out.flat.txt"
    perf report --stdio -i "$perf_out.data" --children \
        --sort=dso,symbol --percent-limit=0.5 -g none \
        > "$perf_out.inclusive.txt"
    perf report --stdio -i "$perf_out.data" --children \
        --percent-limit=1 -g graph,0.5,caller \
        > "$perf_out.callgraph.txt"
    trace_off
    printf '%s\n' "$perf_out.data" "$perf_out.flat.txt" \
        "$perf_out.inclusive.txt" "$perf_out.callgraph.txt"
    symbols=$(awk -v dso="$perf_base" '
        $1 ~ /^[0-9]+(\.[0-9]+)?%$/ && $2 == dso && \
                $3 == "[.]" && \
                $4 ~ /^[[:alpha:]_][[:alnum:]_.]*$/ {
            print $4
            if (++count == 10) exit
        }
    ' "$perf_out.flat.txt")
    for symbol in $symbols; do
        annotation="$perf_out.$symbol.annotate.txt"
        perf annotate --stdio --source -i "$perf_out.data" \
            "$symbol" > "$annotation"
        printf '%s\n' "$annotation"
    done

    if [ "${PERF_STAT:-1}" != 0 ]; then
        rm -f "$perf_out.stat.txt"
        trace_on
        perf stat $perf_stat_flags -o "$perf_out.stat.txt" \
            -- "$perf_exe" $PERF_ARGS "$@" -e /usr/bin/cat "$perf_input"
        trace_off
        echo "$perf_out.stat.txt"
    fi
fi
