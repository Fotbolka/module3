#!/bin/sh
set -eu
make
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
cd "$TMP"
printf 'hello\n' > a.txt
head -c 14000 /dev/urandom > b.bin
"$OLDPWD/task1" a.txt b.bin
cmp a.txt a.txt.copy
cmp b.bin b.bin.copy
rm -f a.txt.copy b.bin.copy
"$OLDPWD/task1" -p ipc a.txt b.bin
cmp a.txt a.txt.copy
cmp b.bin b.bin.copy
if "$OLDPWD/task1"; then echo 'ОШИБКА: аргументы приняты'; exit 1; fi
echo 'Тесты успешны'
