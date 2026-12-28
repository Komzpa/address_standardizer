INSERT INTO us_lex (seq, word, stdword, token)
VALUES (1, 'ZZCUSTOMUPG', 'ZZCUSTOMUPG', 1);

ALTER EXTENSION address_standardizer UPDATE TO "ANY";
ALTER EXTENSION address_standardizer UPDATE;

ALTER EXTENSION address_standardizer_data_us UPDATE TO "ANY";
ALTER EXTENSION address_standardizer_data_us UPDATE;

ALTER EXTENSION address_standardizer_data_br UPDATE TO "ANY";
ALTER EXTENSION address_standardizer_data_br UPDATE;

SELECT word, stdword, token, is_custom
FROM us_lex
WHERE word = 'ZZCUSTOMUPG';

SELECT count(*) > 0 AS has_shipped_us_lex
FROM us_lex
WHERE is_custom = false;

SELECT house_num, name, suftype, city, state
FROM standardize_address('us_lex', 'us_gaz', 'us_rules', '1 MAIN ST', 'BOSTON MA');

DELETE FROM us_lex WHERE word = 'ZZCUSTOMUPG';
