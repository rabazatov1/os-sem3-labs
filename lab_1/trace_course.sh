#!/bin/sh
set -eu

cd "$(dirname "$0")"
trace_dir="$(pwd)/build/course"
rm -rf "$trace_dir"
mkdir -p "$trace_dir"

make -C ../lab_2 clean all
(
    cd ../lab_2
    printf '%s\n1 2 3\n' "$trace_dir/lab2-results.txt" |
        strace -ff -o "$trace_dir/lab2" ./build/parent \
            > "$trace_dir/lab2.stdout" 2> "$trace_dir/lab2.stderr"
)

make -C ../lab_3 clean all
(
    cd ../lab_3
    printf '7 9 -2 4 4 0 7 -8\n' |
        strace -ff -o "$trace_dir/lab3" ./build/bitonic --threads 3 \
            > "$trace_dir/lab3.stdout" 2> "$trace_dir/lab3.stderr"
)

make -C ../lab_4 clean all
(
    cd ../lab_4
    printf '%s\n1 2 3\n' "$trace_dir/lab4-results.txt" |
        strace -ff -o "$trace_dir/lab4" ./build/parent \
            > "$trace_dir/lab4.stdout" 2> "$trace_dir/lab4.stderr"
)

make -C ../lab_5 clean all
(
    cd ../lab_5
    printf '1 0 1 0.25\n0\n1 0 1 0.25\n' |
        strace -ff -o "$trace_dir/lab5" ./build/program2 \
            > "$trace_dir/lab5.stdout" 2> "$trace_dir/lab5.stderr"
)

printf 'Трассы и результаты ЛР2-ЛР5: %s\n' "$trace_dir"
