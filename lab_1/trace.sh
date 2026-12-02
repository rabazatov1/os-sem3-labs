#!/bin/sh
set -eu

cd "$(dirname "$0")"
export GIT_CONFIG_NOSYSTEM=1 GIT_CONFIG_GLOBAL=/dev/null LC_ALL=C
mkdir -p build
rm -rf build/fixture
git init -q -b main build/fixture
printf 'first version\n' > build/fixture/tracked.txt
git -C build/fixture add tracked.txt
git -C build/fixture -c user.name='Lab Example' -c user.email='lab@example.invalid' commit -qm initial
printf 'changed version\n' > build/fixture/tracked.txt
printf 'new file\n' > build/fixture/untracked.txt

strace -f -yy -s 120 -o build/git.trace \
    git -C build/fixture status --short > build/git.out

strace -c -f -o build/git.summary \
    git -C build/fixture status --short > /dev/null

cat build/git.out
printf '\nТрасса: build/git.trace\nСводка: build/git.summary\n'
