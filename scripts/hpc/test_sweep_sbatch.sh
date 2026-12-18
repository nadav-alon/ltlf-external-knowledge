#!/usr/bin/env bash
# The array tasks of sweep.sbatch are one per (family, n) of the race grid (per-family
# N_MAX, each family from its floor), together covering exactly the families of
# run-sweep.sh, every task has a part file of its own, and the subjects,
# repeat and timeout are run-sweep.sh's, the header carries --constraint=gold6130, the
# --exclude list and --mem=16G and two CPUs but never --exclusive and pins no node, hostname and lscpu are logged before
# the bench, and the wizard's recon lists idle gold6130 nodes with their features. Run by ctest.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
want="$(sed -n 's/^families="\(.*\)"$/\1/p' "$here/../run-sweep.sh" | tr ',' '\n' | sort)"
want_subjects="$(sed -n 's/^subjects="\(.*\)"$/\1/p' "$here/../run-sweep.sh")"
last="$(sed -n 's/^#SBATCH --array=0-\([0-9]*\)$/\1/p' "$here/sweep.sbatch")"
# The grid: family:floor:n_max, one task per (family, n) from the family's floor.
grid=""
for spec in slippery-binary:2:6 slippery-onehot:2:6 slippery-binary-compact:2:6 co-generated:2:6 \
    cons-prunes:2:12 cons-inert:2:12 knowledge-chain:2:12 knowledge-chain-inert:2:12 \
    mirror-small:2:12 mirror-degenerate:2:12 hidden-counter:1:12; do
  IFS=: read -r fam lo hi <<<"$spec"
  for n in $(seq "$lo" "$hi"); do grid+="$fam $n"$'\n'; done
done
want_tasks="$(sort <<<"$grid" | sed '/^$/d')"
[[ "$(wc -l <<<"$want_tasks")" -eq $((last + 1)) ]] \
  || { echo "array has $((last + 1)) tasks, the grid has $(wc -l <<<"$want_tasks")"; exit 1; }
got=""
for i in $(seq 0 "$last"); do
  line="$(SLURM_ARRAY_TASK_ID=$i EK_DRY_RUN=1 EK_OUT=/x EK_IMAGE=/i.sif "$here/sweep.sbatch")"
  [[ "$(grep -o "/src/build/ltlf-ek-bench" <<<"$line" | grep -c "")" -eq 1 ]] || { echo "task $i: not exactly one bench command"; exit 1; }
  grep -q -- "--out=/src/sweep-out/part-$i.json" <<<"$line" || { echo "task $i: wrong part file"; exit 1; }
  [[ "$(sed -n 's/.*--subjects=\([^ ]*\) .*/\1/p' <<<"$line" | head -1)" == "$want_subjects" ]] \
    || { echo "task $i: subjects differ from run-sweep.sh"; exit 1; }
  for flag in repeat timeout; do
    want_flag="$(sed -n "s/.*--$flag=\([0-9]*\).*/\1/p" "$here/../run-sweep.sh" | head -1)"
    got_flag="$(sed -n "s/.*--$flag=\([0-9]*\).*/\1/p" <<<"$line" | head -1)"
    [[ "$flag" != repeat || "$want_flag" == 3 ]] || { echo "run-sweep.sh --repeat is '$want_flag', --repeat must default to 3: medians need an odd count of at least 3"; exit 1; }
    [[ "$want_flag" == "$got_flag" ]] || { echo "task $i: --$flag is '$got_flag', run-sweep.sh has '$want_flag'"; exit 1; }
  done
  fam="$(sed -n 's/.*--families=\([^ ]*\) .*/\1/p' <<<"$line")"
  n_min="$(sed -n 's/.*--n-min=\([0-9]*\) .*/\1/p' <<<"$line")"
  n_max="$(sed -n 's/.*--n-max=\([0-9]*\) .*/\1/p' <<<"$line")"
  [[ -n "$n_min" && "$n_min" == "$n_max" ]] || { echo "task $i: --n-min '$n_min' is not --n-max '$n_max'"; exit 1; }
  [[ "$fam" != *,* ]] || { echo "task $i: more than one family: $fam"; exit 1; }
  got+="$fam $n_min"$'\n'
done
got="$(sort <<<"$got" | sed '/^$/d')"
[[ "$got" == "$want_tasks" ]] || { echo "(family, n) tasks differ:"; diff <(echo "$want_tasks") <(echo "$got"); exit 1; }
# Every family of run-sweep.sh is in the grid.
[[ "$(awk '{print $1}' <<<"$want_tasks" | sort -u)" == "$want" ]] || { echo "families differ from run-sweep.sh"; exit 1; }
if SLURM_ARRAY_TASK_ID=$((last + 1)) EK_DRY_RUN=1 "$here/sweep.sbatch" 2>/dev/null; then
  echo "task past the array was accepted"; exit 1
fi
for d in --constraint=gold6130 '--exclude=cn[31-44],gpu[1-4],gpu[6-8]' --mem=16G --cpus-per-task=2; do
  grep -qxF -- "#SBATCH $d" "$here/sweep.sbatch" || { echo "sweep.sbatch lacks $d"; exit 1; }
done
# The cluster rejects every form of --exclusive at submission.
grep -q -- '^#SBATCH --exclusive' "$here/sweep.sbatch" && { echo "sweep.sbatch asks for --exclusive, which the cluster refuses"; exit 1; }
run_at="$(grep -n '^"${cmd\[@\]}" ||' "$here/sweep.sbatch" | cut -d: -f1)"
for tool in hostname lscpu; do
  at="$(grep -n "^$tool$" "$here/sweep.sbatch" | cut -d: -f1)"
  [[ -n "$at" && "$at" -lt "$run_at" ]] || { echo "sweep.sbatch does not log $tool before the bench"; exit 1; }
done
recon="$(grep '^step "Pick an idle' "$here/wizard.sh")"
for part in '%f' '-t idle' gold6130; do
  grep -qF -- "$part" <<<"$recon" || { echo "wizard.sh recon lacks $part"; exit 1; }
done
[[ -n "$recon" ]] \
  || { echo "wizard.sh recon does not list idle gold6130 nodes"; exit 1; }
if grep -qE '^#SBATCH[[:space:]]+(-w|--nodelist)' "$here/sweep.sbatch"; then
  echo "sweep.sbatch pins a node"; exit 1
fi
# A bench exiting 3 or 4 with its part written is a finished sweep: the task
# keeps the part and ends 0 (COMPLETED); any other status or no part aborts.
work="$(mktemp -d "${TMPDIR:-/tmp}/ek_sweep_sbatch.XXXXXX")"
trap 'rm -rf "$work"' EXIT
mkdir "$work/bin"
printf '#!/bin/sh\nexit 0\n' > "$work/bin/scontrol"
printf '#!/bin/sh\nexit 0\n' > "$work/bin/lscpu"
# The apptainer stub stands in for the bench: writes the part when WRITE=1, exits RC.
printf '#!/bin/sh\n[ "$STUB_WRITE" = 1 ] && echo "{}" > "$STUB_OUT/part-0.json.new"\nexit "$STUB_RC"\n' > "$work/bin/apptainer"
chmod +x "$work/bin/"*
run_task() {
  rc=0
  rm -f "$work/part-0.json"
  PATH="$work/bin:$PATH" SLURMD_NODENAME=n SLURM_ARRAY_TASK_ID=0 EK_OUT="$work" \
    STUB_OUT="$work" STUB_RC="$1" STUB_WRITE="$2" "$here/sweep.sbatch" > "$work/log" 2>&1 || rc=$?
}
run_task 3 1
[[ $rc -eq 0 && -s "$work/part-0.json" ]] || { echo "exit 3 with a part: rc=$rc"; cat "$work/log"; exit 1; }
grep -q FINDING "$work/log" || { echo "exit 3 not recorded as a finding"; exit 1; }
run_task 4 1
[[ $rc -eq 0 && -s "$work/part-0.json" ]] || { echo "exit 4 with a part: rc=$rc"; cat "$work/log"; exit 1; }
grep -q FINDING "$work/log" || { echo "exit 4 not recorded as a finding"; exit 1; }
run_task 1 1
[[ $rc -eq 1 && ! -e "$work/part-0.json" ]] || { echo "exit 1 with a part: rc=$rc"; exit 1; }
run_task 1 0
[[ $rc -eq 1 ]] && ! grep -q FINDING "$work/log" || { echo "no part: rc=$rc, want a plain failure"; exit 1; }
run_task 0 1
[[ $rc -eq 0 ]] || { echo "clean task: rc=$rc"; exit 1; }
echo ok
