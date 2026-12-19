#!/usr/bin/env bash
# The family sweep as a SLURM job array, one task per (family, N), on CPU
# nodes of the `work` partition:
#
#   sbatch scripts/hpc/sweep.sbatch
#
# Submit unpinned: --constraint=gold6130 and the --exclude list below (the GPU and
# non-gold6130 nodes, as nadav-alon/ltlf-po-benchmarks's sbatch scripts exclude
# them) let SLURM place the tasks on different nodes, so they run side by side.
# merge_sweep.py merges parts from different hostnames of one CPU model, and each
# task times EK and ltlfsynt itself, so a cell's speedup never crosses nodes. The
# constraint is a feature tag, not proof: see the lscpu in each log, and the
# cpu_model in each part's provenance. `sbatch -w NODE` pins every task to one
# node, where they run one after another. The cluster refuses every form of
# --exclusive, so each task asks for two CPUs instead: the bench is
# single-threaded, and two CPUs are one physical core with its hyperthread
# sibling, so no other job shares that core. Other jobs do share the node, so
# absolute timings carry some noise; each cell's speedup is timed within one
# task. --mem=16G is the task's reservation; the per-process
# cap (MEM_KIB, 8 GiB) sits below it.
#
# Same settings as scripts/run-sweep.sh (Release, repeat=3, 20 s per-case
# timeout, parity-t3 not in the grid, no budget truncating it), but run out of
# the Apptainer image built from scripts/hpc/ltlf-ek.def.
#
# Environment:
#   EK_IMAGE   the .sif (default ~/ltlf-ek.sif)
#   EK_OUT     where the parts land (default ~/ek-sweep/<array job id>)
#   MEM_KIB    per-process address-space cap, a plain `ulimit -v` inside the
#              container (default 8 GiB, as run-sweep.sh)
#   EK_DRY_RUN print the bench command instead of running it
#
# Each task runs one family at one n (both realizable variants, every subject and
# ltlfsynt, repeat 3), so a cell's subjects and ltlfsynt share one node. N runs
# from the family's floor (BenchFamily::n_floor(): 1 for hidden-counter, else 2)
# to 6 for the slippery and co-generated families, 12 for the rest. Worst case
# per task: 17 subjects x 2 variants x 3 repeats x 20 s = 34 min, far below 12 h.
#
#SBATCH --job-name=ek-sweep
#SBATCH --partition=work
#SBATCH --account=rg-fried
#SBATCH --array=0-97
#SBATCH --nodes=1
#SBATCH --ntasks=1
#SBATCH --cpus-per-task=2
#SBATCH --constraint=gold6130
#SBATCH --exclude=cn[31-44],gpu[1-4],gpu[6-8]
#SBATCH --mem=16G
#SBATCH --time=12:00:00
#SBATCH --output=%x-%A_%a.log
set -euo pipefail

# Task -> (family, n): families in this order, each from its floor to its N_MAX.
# The three slippery arms are separate tasks; the report groups them as one family.
task_family=()
task_n=()
add_family() {  # NAME FLOOR N_MAX
  local n
  for ((n = $2; n <= $3; n++)); do task_family+=("$1"); task_n+=("$n"); done
}
for f in slippery-binary slippery-onehot slippery-binary-compact co-generated; do add_family "$f" 2 6; done
for f in cons-prunes cons-inert knowledge-chain knowledge-chain-inert mirror-small mirror-degenerate; do add_family "$f" 2 12; done
add_family hidden-counter 1 12
task="${SLURM_ARRAY_TASK_ID:?run under sbatch --array}"
if [[ ! "$task" =~ ^[0-9]+$ || -z "${task_family[$task]:-}" ]]; then
  echo "sweep.sbatch: no (family, n) for task $task" >&2
  exit 1
fi
families="${task_family[$task]}"
n="${task_n[$task]}"
subjects="otf-mtdfa-product,otf-mtdfa-product-otfsolve,otf-mtdfa-product-otfsolve-simp,otf-mtdfa-product-as-formula,otf-mtdfa-product-as-formula-otfsolve,otf-mtdfa-product-as-formula-otfsolve-simp,dfa-product,dfa-product-unpruned,dfa-product-as-formula,knowledge-sizes,nfa-product,mtdfa-product,mtnfa-product,nfa-product-as-formula,mtdfa-product-as-formula,mtnfa-product-as-formula"

image="${EK_IMAGE:-$HOME/ltlf-ek.sif}"
out_dir="${EK_OUT:-$HOME/ek-sweep/${SLURM_ARRAY_JOB_ID:-local}}"
part="part-${SLURM_ARRAY_TASK_ID}.json"

# ulimit and TMPDIR are set inside the container: a cap on apptainer itself
# would starve its Go runtime. --budget is set far above the bench's 2 h default
# so it never truncates the grid. The 8 GiB default cap is run-sweep.sh's.
# The bench refuses an --out outside the repository (/src in the image), so the
# part directory is bound under it.
inner="ulimit -v ${MEM_KIB:-8388608}; export TMPDIR=\$(mktemp -d);
/src/build/ltlf-ek-bench --families=$families --subjects=$subjects \
  --n-min=$n --n-max=$n --repeat=3 --timeout=20 --budget=4000000000 \
  --ltlfsynt=\$(readlink -f /usr/local/bin/ltlfsynt) --out=/src/sweep-out/$part.new"

cmd=(apptainer exec --cleanenv --bind "$out_dir:/src/sweep-out" "$image" bash -c "$inner")
if [[ -n "${EK_DRY_RUN:-}" ]]; then
  echo "${cmd[*]}"
  exit 0
fi

# The sweep is CPU-only: refuse a GPU node of the shared partition.
if scontrol show node "${SLURMD_NODENAME:?run under sbatch}" | grep -qi 'Gres=.*gpu'; then
  echo "sweep.sbatch: $SLURMD_NODENAME has GPUs; keep the --exclude list, or pass a CPU-only gold6130 node to sbatch -w" >&2
  exit 1
fi
mkdir -p "$out_dir"
# The gold6130 tag is a label, not hardware proof: record what actually ran.
hostname
lscpu
# Exit 3 is a finished sweep with a verdict finding, exit 4 one with a `fail`-kind
# cell and no finding: the part is kept and the task ends 0, so Slurm records
# COMPLETED and the finding is the FINDING line in the log, not an infrastructure
# failure. Any other non-zero status (1 is an internal error), or a part that does
# not parse, aborts with the bench's status. The bench writes to a
# fresh path moved over the part only for a finished sweep, so a requeue never
# loses an earlier part.
new_part="$out_dir/$part.new"
rm -f -- "$new_part"
bench_rc=0
"${cmd[@]}" || bench_rc=$?
if [[ $bench_rc -ne 0 ]] && { [[ $bench_rc -ne 3 && $bench_rc -ne 4 ]] || ! python3 -c 'import json,sys; json.load(open(sys.argv[1]))' "$new_part" 2>/dev/null; }; then
  echo "sweep.sbatch: bench exited $bench_rc without a finished sweep" >&2
  rm -f -- "$new_part"
  exit "$bench_rc"
fi
mv -f -- "$new_part" "$out_dir/$part"
echo "part: $out_dir/$part"
if [[ $bench_rc -ne 0 ]]; then
  case $bench_rc in
    3) kind="verdict finding" ;;
    *) kind="fail-kind cell" ;;
  esac
  echo "sweep.sbatch: FINDING: bench exited $bench_rc ($kind); the part is complete" >&2
fi
