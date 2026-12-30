#!/usr/bin/env bash
set -euo pipefail

tools=$(cd "$(dirname "$0")" && pwd)
repo=$tools/..
jobs=

usage() {
	cat <<EOF
Usage: ${0##*/} [--repo PATH] [-j JOBS|--jobs JOBS] [--help]

Run cppcheck static analysis (including the noGoto, noStatementMacro,
noVolatile, noAsm, and noFloatBitCast addon rules) across address_standardizer
C sources.
EOF
}

die() {
	echo "ERROR: $2" >&2
	exit "$1"
}

while (($#)); do
	case $1 in
		--repo)     (( $# > 1 )) || die 2 "$1 requires a path argument"; repo=$2; shift ;;
		--repo=*)   repo=${1#*=} ;;
		-j|--jobs)  (( $# > 1 )) || die 2 "$1 requires a job count"; jobs=$2; shift ;;
		-j*)        jobs=${1#-j} ;;
		--jobs=*)   jobs=${1#*=} ;;
		-h|--help)  usage; exit 0 ;;
		*)          echo "ERROR: unknown option: $1" >&2; usage >&2; exit 2 ;;
	esac
	shift
done

for tool in cppcheck python3; do
	command -v "$tool" >/dev/null || die 1 "$tool not found in PATH"
done

cd "$repo"
jobs=${jobs:-$(nproc 2>/dev/null || echo 1)}
cfg=$tools/cppcheck

cppflags=(
	--library="$cfg/address_standardizer.cfg"
	-UWIN32
	-U_WIN32
	-Isrc
)
printf -v ADDRSTD_CPPCHECK_FLAGS '%s\n' "${cppflags[@]}"
export ADDRSTD_CPPCHECK_FLAGS

exec cppcheck \
	-j"$jobs" \
	--quiet \
	--max-configs=12 \
	"${cppflags[@]}" \
	--addon="$cfg/address_standardizer.py" \
	--enable=warning,performance,portability,information \
	--inline-suppr \
	--suppressions-list="$cfg/suppressions.txt" \
	--error-exitcode=1 \
	src \
	test/rules_api_test.c
