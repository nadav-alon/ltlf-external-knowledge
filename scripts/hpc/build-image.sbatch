#!/usr/bin/env bash
# The image build as a SLURM job, so the login node runs nothing heavier than git and
# sbatch. ek-hpc.sh build copies this and build-image.sh to ~/ on the cluster and runs:
#
#   sbatch --wait --exclude=... build-image.sbatch URL COMMIT
#
# The compile's job count is this job's CPUs (build-image.sh reads SLURM_CPUS_PER_TASK).
# No --exclusive: the cluster refuses it, as sweep.sbatch notes. The build log is
# ~/ltlf-ek-build.log, written by build-image.sh. $HOME must be shared between the login node
# and the compute nodes: ek-hpc.sh scp's the scripts to the former and this job runs them from the latter.
#SBATCH --job-name=ek-image
# One build at a time: a re-run after a dropped ssh session queues behind the first job
# (same name, same user) instead of building the same image beside it.
#SBATCH --dependency=singleton
#SBATCH --partition=work
#SBATCH --account=rg-fried
#SBATCH --nodes=1
#SBATCH --ntasks=1
#SBATCH --cpus-per-task=8
#SBATCH --mem=16G
#SBATCH --time=02:00:00
#SBATCH --output=%x-%j.log
set -euo pipefail
exec bash "$HOME/build-image.sh" "$@"
