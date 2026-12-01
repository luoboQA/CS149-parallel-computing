#!/usr/bin/env bash
#
# Reproduce the best-case and worst-case inputs from the Program 4 handout.
#
# Usage:
#   ./run_experiments.sh
#   ISPC=/path/to/ispc ./run_experiments.sh
#
set -euo pipefail

cd "$(dirname "$0")"

make ISPC="${ISPC:-ispc}"

for pattern in random best worst; do
    echo
    echo "================================================================"
    echo " input pattern: ${pattern}"
    echo "================================================================"
    ./sqrt --input "${pattern}"
done
