#!/bin/sh
set -u
tmp= child=

die() { code=$1; shift; echo "${0##*/}: $*" >&2; exit "$code"; }

cleanup() {
    [ -n "$child" ] && kill "$child" 2>/dev/null && wait "$child"
    [ -n "$tmp" ] && rm -rf -- "$tmp"
    tmp=
}

trap cleanup EXIT
for s in HUP:1 INT:2 QUIT:3 PIPE:13 TERM:15; do
    trap "cleanup; exit $((128 + ${s#*:}))" "${s%:*}"
done

run() { "$@" & child=$!; wait "$child"; st=$?; child=; return "$st"; }

[ $# -eq 1 ] || die 1 "использование: ${0##*/} ФАЙЛ"
[ -f "$1" ] && [ -r "$1" ] || die 2 "нет файла или прав на чтение: $1"
dir=$(cd -- "$(dirname -- "$1")" && pwd -P) || die 2 "нет доступа к каталогу: $1"
src=$dir/${1##*/}

case $src in
    *.c) cc=${CC:-cc} ;;
    *.cc | *.cpp | *.cxx) cc=${CXX:-c++} ;;
    *.tex) cc=${TEX:-pdflatex} ;;
    *) die 3 "неизвестный тип файла: $1" ;;
esac

out=$(awk '/^[ \t]*(\/\/|\/\*|%)[ \t]*Output:/ {
    sub(/.*Output:[ \t]*/, ""); sub(/[ \t]*(\*\/)?[ \t\r]*$/, ""); print; exit
}' "$src")
case $out in
    '' | */* | . | .. | "${src##*/}") die 4 "нет корректного комментария Output: в $1" ;;
esac

command -v "$cc" >/dev/null || die 5 "компилятор не найден: $cc"
tmp=$(mktemp -d) || die 6 "не удалось создать временный каталог"
export TMPDIR="$tmp"
cd -- "$tmp" || die 6 "нет доступа к $tmp"

case $src in
    *.tex) run "$cc" -interaction=nonstopmode -halt-on-error -jobname=r "$src" >/dev/null && mv r.pdf r ;;
    *) run "$cc" -o r "$src" ;;
esac || die 7 "ошибка сборки: $1"

mv -f -- r "$dir/$out" || die 8 "не удалось записать $dir/$out"
echo "$1 -> $dir/$out"
