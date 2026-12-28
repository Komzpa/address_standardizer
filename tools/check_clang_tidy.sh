#!/usr/bin/env bash
set -euo pipefail

tools=$(cd "$(dirname "$0")" && pwd)
repo=$tools/..
jobs=
cdb=

usage() {
	cat <<EOF
Usage: ${0##*/} [--repo PATH] [-j JOBS|--jobs JOBS] [--cdb PATH] [--help]

Run clang-tidy and clang-analyzer checks over address_standardizer C sources.
If --cdb is omitted and compile_commands.json does not exist in --repo,
a temporary compilation database is generated via intercept-build.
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
		--cdb)      (( $# > 1 )) || die 2 "$1 requires a path argument"; cdb=$2; shift ;;
		--cdb=*)    cdb=${1#*=} ;;
		-h|--help)  usage; exit 0 ;;
		*)          echo "ERROR: unknown option: $1" >&2; usage >&2; exit 2 ;;
	esac
	shift
done

for tool in clang-tidy run-clang-tidy python3; do
	command -v "$tool" >/dev/null || die 1 "$tool not found in PATH"
done

cd "$repo"
jobs=${jobs:-$(nproc 2>/dev/null || echo 1)}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

if [[ -z $cdb ]]; then
	cdb=compile_commands.json
	if [[ ! -f $cdb ]]; then
		command -v intercept-build >/dev/null || die 1 "intercept-build not found in PATH"
		cdb=$tmp/raw.json
		make clean >/dev/null
		intercept-build --cdb "$cdb" make -j"$jobs" all test/rules_api_test >/dev/null
	fi
fi

# PGXS also compiles LLVM bitcode. Keep one native command per source.
python3 - "$cdb" "$tmp/compile_commands.json" <<'PYTHON'
import json
import shlex
import sys
from pathlib import Path

root = Path.cwd()
commands = {}
for entry in json.loads(Path(sys.argv[1]).read_text()):
    args = entry.get("arguments") or shlex.split(entry.get("command", ""))
    output = next(
        (args[i + 1] for i, a in enumerate(args[:-1]) if a == "-o"),
        "",
    )
    if "-emit-llvm" in args or output.endswith(".bc"):
        continue
    directory = Path(entry.get("directory", root)).resolve()
    source = (directory / entry["file"]).resolve()
    if source == root / "src/hash.c":
        continue
    if source == root / "test/rules_api_test.c" or (
        source.suffix == ".c" and root / "src" in source.parents
    ):
        commands.setdefault((directory, source), entry)

if not commands:
    sys.exit(f"ERROR: No address_standardizer C translation units found in {sys.argv[1]}")
Path(sys.argv[2]).write_text(json.dumps(list(commands.values())))
PYTHON

run-clang-tidy -j "$jobs" -quiet -p "$tmp"
