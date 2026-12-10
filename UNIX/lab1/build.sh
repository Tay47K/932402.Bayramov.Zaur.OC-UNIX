#!/bin/sh

set -u

E_USAGE=1
E_NOSRC=2
E_TYPE=3
E_NOOUT=4
E_NOCC=5
E_TMP=6
E_BUILD=7
E_INSTALL=8

prog=${0##*/}
tmpdir=
child=


die() {
    code=$1
    shift
    printf '%s: %s\n' "$prog" "$*" >&2
    exit "$code"
}

usage() {
    printf 'Использование: %s [-h] ИСХОДНЫЙ_ФАЙЛ\n' "$prog"
}


cleanup() {
    if [ -n "$child" ]; then
        kill -s TERM "$child" 2>/dev/null
        wait "$child" 2>/dev/null
        child=
    fi
    if [ -n "$tmpdir" ] && [ -d "$tmpdir" ]; then
        rm -rf -- "$tmpdir"
    fi
    tmpdir=
}


on_signal() {
    cleanup
    exit $((128 + $1))
}

trap cleanup EXIT
trap 'on_signal 1'  HUP
trap 'on_signal 2'  INT
trap 'on_signal 3'  QUIT
trap 'on_signal 13' PIPE
trap 'on_signal 15' TERM


run() {
    "$@" &
    child=$!
    wait "$child"
    status=$?
    child=
    return "$status"
}


find_output() {
    awk -v kind="$1" '
    {
        line = $0
        sub(/\r$/, "", line)
        if (kind == "tex")
            found = sub(/^[ \t]*%+[ \t]*Output:[ \t]*/, "", line)
        else
            found = sub(/^[ \t]*(\/\/+|\/\*+|\*+)[ \t]*Output:[ \t]*/, "", line)
        if (!found)
            next
        sub(/[ \t]*(\*+\/)?[ \t]*$/, "", line)
        print line
        exit
    }' "$2"
}



while getopts h opt; do
    case $opt in
        h) usage; exit 0 ;;
        *) usage >&2; exit "$E_USAGE" ;;
    esac
done
shift $((OPTIND - 1))

[ $# -eq 1 ] || { usage >&2; exit "$E_USAGE"; }

[ -f "$1" ] || die "$E_NOSRC" "нет такого файла: $1"
[ -r "$1" ] || die "$E_NOSRC" "нет прав на чтение: $1"


srcdir=$(cd -- "$(dirname -- "$1")" && pwd -P) ||
    die "$E_NOSRC" "не удалось определить каталог файла: $1"
srcname=$(basename -- "$1")
src=$srcdir/$srcname



case $srcname in
    *.c)                                 kind=c   ;;
    *.cc | *.cpp | *.cxx | *.c++ | *.C)  kind=cxx ;;
    *.tex)                               kind=tex ;;
    *) die "$E_TYPE" "неизвестный тип файла: $srcname (ожидается .c, .cpp, .tex и т. п.)" ;;
esac

case $kind in
    c)   compiler=${CC:-cc}   ;;
    cxx) compiler=${CXX:-c++} ;;
    tex) compiler=${TEX:-pdflatex} ;;
esac

command -v "$compiler" >/dev/null 2>&1 ||
    die "$E_NOCC" "компилятор не найден: $compiler"



output=$(find_output "$kind" "$src")

[ -n "$output" ] ||
    die "$E_NOOUT" "в $srcname нет комментария вида 'Output: имя_файла'"

case $output in
    */*)     die "$E_NOOUT" "имя в Output: не должно содержать '/': $output" ;;
    . | ..)  die "$E_NOOUT" "недопустимое имя в Output: $output" ;;
esac
[ "$output" != "$srcname" ] ||
    die "$E_NOOUT" "имя в Output: совпадает с исходным файлом: $output"



tmpdir=$(mktemp -d "${TMPDIR:-/tmp}/build.XXXXXX") ||
    die "$E_TMP" "не удалось создать временный каталог"


TMPDIR=$tmpdir
export TMPDIR

cd -- "$tmpdir" || die "$E_TMP" "не удалось перейти в $tmpdir"



case $kind in
    c)
        
        run "$compiler" ${CFLAGS-} -o "$tmpdir/result" "$src" ${LDFLAGS-} ||
            die "$E_BUILD" "ошибка компиляции: $srcname"
        ;;
    cxx)
       
        run "$compiler" ${CXXFLAGS-} -o "$tmpdir/result" "$src" ${LDFLAGS-} ||
            die "$E_BUILD" "ошибка компиляции: $srcname"
        ;;
    tex)
       
        TEXINPUTS=$srcdir:${TEXINPUTS-}
        export TEXINPUTS
        
        for pass in 1 2; do
            run "$compiler" -interaction=nonstopmode -halt-on-error \
                -jobname=result -output-directory="$tmpdir" "$src" \
                </dev/null >"$tmpdir/build.log" 2>&1 || {
                tail -n 20 "$tmpdir/build.log" >&2
                die "$E_BUILD" "ошибка компиляции: $srcname (проход $pass)"
            }
        done
        mv -f -- "$tmpdir/result.pdf" "$tmpdir/result" ||
            die "$E_BUILD" "компилятор не создал PDF: $srcname"
        ;;
esac

[ -f "$tmpdir/result" ] || die "$E_BUILD" "компилятор не создал конечный файл"



mv -f -- "$tmpdir/result" "$srcdir/$output" ||
    die "$E_INSTALL" "не удалось записать $srcdir/$output"

printf '%s: %s -> %s\n' "$prog" "$srcname" "$srcdir/$output"
exit 0
