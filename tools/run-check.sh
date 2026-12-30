#!/bin/sh

set -eu

PG_CONFIG=${PG_CONFIG:-pg_config}
MAKE=${MAKE:-make}
KEEP_CHECK_ARTIFACTS=${KEEP_CHECK_ARTIFACTS:-0}

repo_root=$(CDPATH='' cd -- "$(dirname "$0")/.." && pwd)
pg_bindir=$("$PG_CONFIG" --bindir)
pg_sharedir=$("$PG_CONFIG" --sharedir)
pg_pkglibdir=$("$PG_CONFIG" --pkglibdir)
pg_major=$("$PG_CONFIG" --version | sed -n "s/.*PostgreSQL \([0-9][0-9]*\).*/\1/p")
pg_user=${PGUSER:-$(id -un)}
port=$((49152 + ($$ % 10000)))

if [ -z "$pg_major" ]; then
    echo "Could not determine PostgreSQL major version from $PG_CONFIG." >&2
    exit 1
fi

if [ "$pg_major" -lt 18 ]; then
    cat >&2 <<EOF
make check needs PostgreSQL 18+ so it can point a temporary cluster at the
freshly built extension with extension_control_path.

On older PostgreSQL versions, use:
  make install
  make installcheck
EOF
    exit 1
fi

install_root=$(mktemp -d "${TMPDIR:-/tmp}/address-standardizer-install.XXXXXX")
pgdata=$(mktemp -d "${TMPDIR:-/tmp}/address-standardizer-pgdata.XXXXXX")
sockdir=$(mktemp -d "${TMPDIR:-/tmp}/address-standardizer-pgsock.XXXXXX")
logfile="$pgdata/postgresql.log"
sharedir="$install_root$pg_sharedir"
pkglibdir="$install_root$pg_pkglibdir"

cleanup() {
    status=$?

    if [ -f "$pgdata/postmaster.pid" ]; then
        "$pg_bindir/pg_ctl" -D "$pgdata" -m fast stop >/dev/null 2>&1 || true
    fi

    if [ "$status" -ne 0 ] || [ "$KEEP_CHECK_ARTIFACTS" = "1" ]; then
        echo "Temporary install root: $install_root" >&2
        echo "Temporary data dir: $pgdata" >&2
        echo "Temporary socket dir: $sockdir" >&2
        echo "PostgreSQL log: $logfile" >&2
    fi

    if [ "$status" -eq 0 ] && [ "$KEEP_CHECK_ARTIFACTS" != "1" ]; then
        rm -rf "$install_root" "$pgdata" "$sockdir"
    fi

    trap - EXIT HUP INT TERM
    exit "$status"
}

trap cleanup EXIT HUP INT TERM

"$MAKE" -C "$repo_root" -f Makefile install DESTDIR="$install_root"

"$pg_bindir/initdb" -D "$pgdata" --locale=C --encoding=UTF8 --auth=trust --no-instructions >/dev/null

cat >> "$pgdata/postgresql.auto.conf" <<EOF
listen_addresses = ''
unix_socket_directories = '$sockdir'
port = $port
extension_control_path = '$sharedir:\$system'
dynamic_library_path = '$pkglibdir:\$libdir'
EOF

if ! "$pg_bindir/pg_ctl" -D "$pgdata" -l "$logfile" -w start >/dev/null; then
    cat "$logfile" >&2 || true
    exit 1
fi

export PATH="$pg_bindir:$PATH"
export PGHOST="$sockdir"
export PGPORT="$port"
export PGUSER="$pg_user"

createdb contrib_regression
"$MAKE" -C "$repo_root" -f Makefile installcheck

createdb --template=template0 --encoding=LATIN1 --lc-collate=C --lc-ctype=C latin1_c_locale
psql --no-psqlrc --quiet --dbname=latin1_c_locale --set=ON_ERROR_STOP=1 \
    --file="$repo_root/test/sql/latin1_c_locale.sql"

as_version=$(grep default "$repo_root/address_standardizer.control" | cut -f2 -d'=' | tr -d "' ")
extdir="$sharedir/extension"
for ext in address_standardizer address_standardizer_data_us; do
    for ver in 2.2.0 3.6.3 3.6.4 3.7 3.7.0; do
        test -f "$extdir/${ext}--${ver}--ANY.sql"
    done
done

# Simulate upgrading a database created from PostGIS 3.6.3 bundled scripts.
{
    cat "$repo_root/sql/01_types.sql"
    sed -e '/CREATE OR REPLACE FUNCTION strip_explicit_country/,$d' \
        -e "s|MODULE_PATHNAME|$pkglibdir/address_standardizer|g" \
        "$repo_root/sql/12_functions.sql"
} > "$extdir/address_standardizer--3.6.3.sql"

cp "$repo_root/data/address_standardizer_data_us_core.sql" \
    "$extdir/address_standardizer_data_us--3.6.3.sql"

createdb upgrade_from_363
psql --no-psqlrc --quiet --dbname=upgrade_from_363 --set=ON_ERROR_STOP=1 <<EOF
CREATE EXTENSION address_standardizer VERSION '3.6.3';
CREATE EXTENSION address_standardizer_data_us VERSION '3.6.3';
INSERT INTO us_lex (seq, word, stdword, token) VALUES (1, 'ZZLEGACY363', 'ZZLEGACY363', 1);
ALTER EXTENSION address_standardizer UPDATE;
ALTER EXTENSION address_standardizer_data_us UPDATE;
DO \$\$
BEGIN
    IF (SELECT extversion FROM pg_extension WHERE extname = 'address_standardizer') <> '$as_version' THEN
        RAISE EXCEPTION 'address_standardizer did not upgrade to %', '$as_version';
    END IF;
    IF (SELECT extversion FROM pg_extension WHERE extname = 'address_standardizer_data_us') <> '$as_version' THEN
        RAISE EXCEPTION 'address_standardizer_data_us did not upgrade to %', '$as_version';
    END IF;
    IF to_regprocedure('strip_explicit_country(text)') IS NULL THEN
        RAISE EXCEPTION 'strip_explicit_country(text) missing after upgrade';
    END IF;
    IF NOT EXISTS (SELECT 1 FROM us_lex WHERE word = 'ZZLEGACY363' AND is_custom) THEN
        RAISE EXCEPTION 'custom us_lex row lost during upgrade';
    END IF;
    IF (SELECT name FROM standardize_address('us_lex', 'us_gaz', 'us_rules', '1 MAIN ST', 'BOSTON MA')) IS DISTINCT FROM 'MAIN' THEN
        RAISE EXCEPTION 'standardize_address failed after upgrade';
    END IF;
END
\$\$;
EOF

# Simulate upgrading a database created from standalone v3.7.0 (version '3.7').
{
    cat "$repo_root/sql/01_types.sql"
    sed -e '/CREATE OR REPLACE FUNCTION strip_explicit_country/,$d' \
        -e "s|MODULE_PATHNAME|$pkglibdir/address_standardizer|g" \
        -e 's|STABLE|IMMUTABLE|g' \
        "$repo_root/sql/12_functions.sql"
} > "$extdir/address_standardizer--3.7.sql"

cp "$repo_root/data/address_standardizer_data_us_core.sql" \
    "$extdir/address_standardizer_data_us--3.7.sql"

createdb upgrade_from_37
psql --no-psqlrc --quiet --dbname=upgrade_from_37 --set=ON_ERROR_STOP=1 <<EOF
CREATE EXTENSION address_standardizer VERSION '3.7';
CREATE EXTENSION address_standardizer_data_us VERSION '3.7';
INSERT INTO us_lex (seq, word, stdword, token) VALUES (1, 'ZZLEGACY37', 'ZZLEGACY37', 1);
ALTER EXTENSION address_standardizer UPDATE;
ALTER EXTENSION address_standardizer_data_us UPDATE;
DO \$\$
BEGIN
    IF (SELECT extversion FROM pg_extension WHERE extname = 'address_standardizer') <> '$as_version' THEN
        RAISE EXCEPTION 'address_standardizer did not upgrade from 3.7 to %', '$as_version';
    END IF;
    IF (SELECT extversion FROM pg_extension WHERE extname = 'address_standardizer_data_us') <> '$as_version' THEN
        RAISE EXCEPTION 'address_standardizer_data_us did not upgrade from 3.7 to %', '$as_version';
    END IF;
    IF (SELECT count(*) FROM pg_proc WHERE proname IN ('standardize_address', 'debug_standardize_address') AND provolatile <> 's') <> 0 THEN
        RAISE EXCEPTION 'standardize_address/debug_standardize_address not STABLE after 3.7 upgrade';
    END IF;
    IF to_regprocedure('strip_explicit_country(text)') IS NULL THEN
        RAISE EXCEPTION 'strip_explicit_country(text) missing after 3.7 upgrade';
    END IF;
    IF NOT EXISTS (SELECT 1 FROM us_lex WHERE word = 'ZZLEGACY37' AND is_custom) THEN
        RAISE EXCEPTION 'custom us_lex row lost during 3.7 upgrade';
    END IF;
    IF (SELECT name FROM standardize_address('us_lex', 'us_gaz', 'us_rules', '1 MAIN ST', 'BOSTON MA')) IS DISTINCT FROM 'MAIN' THEN
        RAISE EXCEPTION 'standardize_address failed after 3.7 upgrade';
    END IF;
END
\$\$;
EOF
