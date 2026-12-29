CREATE TEMP TABLE scanner_lex (
	id integer,
	seq integer,
	word text,
	stdword text,
	token integer
);

INSERT INTO scanner_lex VALUES (1, 1, 'ST', 'STREET', 2);

CREATE TEMP TABLE scanner_gaz (
	id integer,
	seq integer,
	word text,
	stdword text,
	token integer
);

CREATE TEMP TABLE scanner_rules (
	id integer,
	rule text
);

INSERT INTO scanner_rules VALUES (1, '0 1 -1 1 5 -1 1 7');

-- A caller may supply its own temporary lexicon. Reject an input token equal
-- to the allocated gamma row count before it can index the transducer.
INSERT INTO scanner_lex VALUES (2, 1, 'ST', 'STREET', 2147483647);
DO $lexicon_token_bounds$
BEGIN
	PERFORM standardize_address(
		'scanner_lex', 'scanner_gaz', 'scanner_rules', '1 ST', '');
END
$lexicon_token_bounds$;
DELETE FROM scanner_lex WHERE id = 2;

DO $scanner_bounds$
DECLARE
	standardized stdaddr;
BEGIN
	standardized := standardize_address(
		'scanner_lex', 'scanner_gaz', 'scanner_rules',
		'1 ' || repeat('A', 254), '');
	IF standardized IS NULL
	   OR standardized.house_num IS DISTINCT FROM '1'
	   OR standardized.name IS DISTINCT FROM repeat('A', 254) THEN
		RAISE EXCEPTION 'scanner changed a 254-byte token';
	END IF;

	standardized := standardize_address(
		'scanner_lex', 'scanner_gaz', 'scanner_rules',
		'1 ' || repeat('A', 255), '');
	IF standardized IS NULL
	   OR standardized.house_num IS DISTINCT FROM '1'
	   OR standardized.name IS DISTINCT FROM repeat('A', 255) THEN
		RAISE EXCEPTION 'scanner changed a 255-byte token';
	END IF;

	standardized := standardize_address(
		'scanner_lex', 'scanner_gaz', 'scanner_rules',
		'1 ' || repeat('A', 256), '');
	IF NOT (standardized IS NULL) THEN
		RAISE EXCEPTION 'scanner accepted a 256-byte token';
	END IF;

	standardized := standardize_address(
		'scanner_lex', 'scanner_gaz', 'scanner_rules',
		'1 ' || repeat('A', 300), '');
	IF NOT (standardized IS NULL) THEN
		RAISE EXCEPTION 'scanner accepted a 300-byte token';
	END IF;

	standardized := standardize_address(
		'scanner_lex', 'scanner_gaz', 'scanner_rules',
		'1 MAIN' || repeat(' ', 300), '');
	IF standardized IS NULL
	   OR standardized.house_num IS DISTINCT FROM '1'
	   OR standardized.name IS DISTINCT FROM 'MAIN' THEN
		RAISE EXCEPTION 'scanner changed an address with trailing spaces';
	END IF;

	-- NFC can expand some combining characters; a fitting expansion survives.
	standardized := standardize_address(
		'scanner_lex', 'scanner_gaz', 'scanner_rules',
		'1 ABC' || repeat(U&'\0344', 40), '');
	IF standardized IS NULL
	   OR standardized.house_num IS DISTINCT FROM '1'
	   OR octet_length(standardized.name) IS DISTINCT FROM 163 THEN
		RAISE EXCEPTION 'scanner changed a fitting NFC expansion';
	END IF;

	-- The same character can expand past MAXSTRLEN after scanning. Reject it
	-- instead of silently truncating the normalized token.
	BEGIN
		PERFORM standardize_address(
			'scanner_lex', 'scanner_gaz', 'scanner_rules',
			'1 ABC' || repeat(U&'\0344', 100), '');
		RAISE EXCEPTION 'scanner accepted an oversized NFC expansion';
	EXCEPTION
		WHEN OTHERS THEN
			IF SQLERRM <> 'normalized token exceeds maximum length' THEN
				RAISE;
			END IF;
	END;
END
$scanner_bounds$;

SELECT 'scanner_bounds_ok';

CREATE TEMP TABLE t_long_rule(id serial, rule text);
INSERT INTO t_long_rule(rule)
SELECT string_agg('1', ' ')
FROM generate_series(1, 130);

DO $$
DECLARE
	rejected boolean := false;
BEGIN
	BEGIN
		PERFORM standardize_address('us_lex', 'us_gaz', 't_long_rule', '1 Main St', 'Boston, MA');
	EXCEPTION WHEN OTHERS THEN
		IF SQLERRM <> 'CreateStd: failed to load ''t_long_rule'' for rules' THEN
			RAISE;
		END IF;
		rejected := true;
		RAISE NOTICE 'long-rule: %', SQLERRM;
	END;

	IF NOT rejected THEN
		RAISE EXCEPTION 'oversized rule was accepted';
	END IF;
END
$$;

CREATE TEMP TABLE t_bad_rule_type(id serial, rule text);
INSERT INTO t_bad_rule_type(rule) VALUES ('1 -1 5 -1 5 0');
DO $$
DECLARE
	rejected boolean := false;
BEGIN
	BEGIN
		PERFORM standardize_address('us_lex', 'us_gaz', 't_bad_rule_type', '1 Main St', 'Boston, MA');
	EXCEPTION WHEN OTHERS THEN
		rejected := true;
		RAISE NOTICE 'bad-rule-type: %', SQLERRM;
	END;

	IF NOT rejected THEN
		RAISE EXCEPTION 'invalid rule type was accepted';
	END IF;
END
$$;

DO $long_house_number$
DECLARE
	standardized stdaddr;
BEGIN
	standardized := standardize_address(
		'us_lex', 'us_gaz', 'us_rules', repeat('0', 249) || ' Main St', 'Boston MA 02101');
	IF standardized IS NULL OR standardized.house_num IS DISTINCT FROM '0' THEN
		RAISE EXCEPTION 'long house number was not safely truncated: %', standardized;
	END IF;
END
$long_house_number$;

CREATE TEMP TABLE t_rule_128 AS SELECT id, rule FROM us_rules;
INSERT INTO t_rule_128(id, rule)
SELECT 99999, repeat('1 ', 62) || '-1 ' || repeat('5 ', 62) || '-1 2 7';

SELECT house_num
FROM standardize_address('us_lex', 'us_gaz', 't_rule_128', '1 Main St', 'Boston, MA');

SELECT house_num, suftype, city, state
FROM standardize_address(
    'us_lex', 'us_gaz', 'us_rules',
    '1 ' || repeat('MAIN ', 61) || 'ST', 'BOSTON MA');

SELECT house_num, unit, city, state
FROM standardize_address(
    'us_lex', 'us_gaz', 'us_rules',
    '1 ' || repeat('MAIN ', 60) || 'STE 9A', 'BOSTON MA');

SELECT standardize_address(
    'us_lex', 'us_gaz', 'us_rules',
    '1 ' || repeat('MAIN ', 62) || 'ST', 'BOSTON MA') IS NULL AS words_64_rejected;

SELECT standardize_address(
    'us_lex', 'us_gaz', 'us_rules',
    (SELECT string_agg(i::text, ' ') FROM generate_series(1, 64) i),
    'BOSTON MA') IS NULL AS numbers_64_rejected;

SET statement_timeout = '250ms';
DO $interrupt_check$
DECLARE
	t0 timestamptz := clock_timestamp();
	elapsed interval;
BEGIN
	PERFORM standardize_address(
		'us_lex', 'us_gaz', 'us_rules',
		'ONE YTIPMA0 YTPIMA ST STE ?9WEST VIRON, A=, PIMA ST STE ?9WEST VIRON00 YTPIMA ST STE ?9WESTONE YTIPMA0 YTPIMA ST STE ?9WEST VIRON, A=, PIMA ST STE ?9WEST VIRON00 YTPIMA ST STE ?9WEST VIRON, A=, PIMA ST STE ?9WEST VIRO VIRON, A=, PIMA ST STE ?9WEST VIRON\UCSON, A&');
	RAISE EXCEPTION 'expected statement_timeout cancellation';
EXCEPTION
	WHEN query_canceled THEN
		elapsed := clock_timestamp() - t0;
		IF elapsed > interval '5 seconds' THEN
			RAISE EXCEPTION 'interrupt cancellation took too long: %', elapsed;
		END IF;
END
$interrupt_check$;
RESET statement_timeout;

SELECT house_num, name, suftype
FROM standardize_address(
    'us_lex', 'us_gaz', 'us_rules', '1 MAIN ST', 'BOSTON MA');

SELECT 'security_bounds_ok';
-- End of security bounds regression.
