#!/usr/bin/env bash
# hard-race.sbatch passes EK_REPEAT through to hard_race.py --repeat, three by default. Run by ctest.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
dry() { SLURM_ARRAY_TASK_ID=0 EK_DRY_RUN=1 EK_OUT=/x EK_IMAGE=/i.sif "$@" "$here/hard-race.sbatch"; }
grep -q -- "--repeat 3 " <<<"$(dry env)" || { echo "default repeat is not 3"; exit 1; }
grep -q -- "--repeat 5 " <<<"$(dry env EK_REPEAT=5)" || { echo "EK_REPEAT=5 not passed through"; exit 1; }
echo "ok"
