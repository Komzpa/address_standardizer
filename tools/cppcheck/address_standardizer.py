"""Project-specific static analysis rules for address_standardizer."""

from functools import lru_cache
import os
import re
import shlex
import subprocess
from types import SimpleNamespace

import cppcheck
import cppcheckdata

# Skip quoted semicolons, including those in character literals.
_LITERAL = re.compile(r'"(?:[^"\\]|\\.)*"' r"|'(?:[^'\\]|\\.)*'")
_DEFINE = re.compile(r"^#\s*define\s+\w+(?:\([^)]*\))?\s*(.*)")
_CONTROL_FLOW = re.compile(r"\b(?:do|if|for|while|switch|return|break|continue)\b")

_VOLATILE = {"volatile", "__volatile", "__volatile__"}
_ASM = {"asm", "__asm", "__asm__"}
_IDENTIFIER_RE = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
_KEYWORD_RE = re.compile(r"\b(?:" + "|".join(_VOLATILE | _ASM) + r")\b")
_TOKEN_RE = re.compile(
    r'//(?:\\\n|[^\n])*|/\*.*?\*/|"(?:[^"\\]|\\.)*"|\'(?:[^\'\\]|\\.)*\'|##|%:%:|\w+|\S',
    re.DOTALL,
)
_DECL_SPECIFIERS = _VOLATILE | {"static", "extern", "const", "_Atomic", "sig_atomic_t"}
_FLOAT_TYPES = {"float", "double", "long double"}
_INT_SCALAR_TYPES = {"short", "int", "long", "long long"}


def _is_signal_flag(words, i):
    # Words have empty sentinels at both ends. Check the whole declaration:
    # a later pointer, array, or _Atomic qualifier must not share a scalar flag's exception.
    start = i
    while words[start - 1] in _DECL_SPECIFIERS:
        start -= 1
    while words[i] in _DECL_SPECIFIERS:
        i += 1
    if (
        "sig_atomic_t" not in words[start:i]
        or "_Atomic" in words[start:i]
        or words[start - 1] in ("typedef", "struct", "union", "enum")
    ):
        return False
    while True:
        if _IDENTIFIER_RE.fullmatch(words[i]):
            i += 1
        elif words[i] == "(" and _IDENTIFIER_RE.fullmatch(words[i + 1]) and words[i + 2] == ")":
            i += 3
        else:
            return False
        if words[i] == "=":
            depth = 0
            i += 1
            while words[i] and (depth or words[i] not in (",", ";")):
                if words[i] in ("(", "[", "{"):
                    depth += 1
                elif words[i] in (")", "]", "}"):
                    depth -= 1
                    if depth < 0:
                        return False
                i += 1
        if words[i] != ",":
            return words[i] == ";"
        i += 1


@cppcheck.checker
def no_statement_macro(cfg, data):
    for directive in cfg.directives:
        match = _DEFINE.match(directive.str)
        if not match:
            continue
        body = match.group(1)
        if body.startswith("typedef "):
            continue
        stripped = _LITERAL.sub("", body)
        if _CONTROL_FLOW.search(stripped) or ";" in stripped:
            cppcheck.reportError(
                directive,
                "error",
                "Avoid function-like statement or control-flow macros; "
                "use a static inline helper function instead.",
                "noStatementMacro",
            )


@cppcheck.checker
def no_goto(cfg, data):
    for token in cfg.tokenlist:
        if token.str == "goto":
            cppcheck.reportError(
                token,
                "error",
                "Avoid goto statements; use structured control flow or "
                "helper functions instead.",
                "noGoto",
            )


@lru_cache()
def _header_tokens(path):
    if not os.path.isfile(path):
        return ()
    with open(path, encoding="utf-8", errors="replace") as header:
        return _source_tokens(path, header.read())


def _source_tokens(path, text, first_line=1):
    if not _KEYWORD_RE.search(text):
        return ()

    tokens = []
    for m in _TOKEN_RE.finditer(text):
        word = m.group()
        tok = SimpleNamespace(str=word, file=path, originalName=None)
        if word in _VOLATILE or word in _ASM or word == "#":
            tok.linenr = first_line + text.count("\n", 0, m.start())
            tok.column = m.start() - text.rfind("\n", 0, m.start())
        tokens.append(tok)
    return tokens


def _paste_operator(text):
    if "##" in text or "%:%:" in text:
        words = _TOKEN_RE.findall(text)
        for op in ("%:%:", "##"):
            if op in words:
                return op
    return None


def _expanded_tokens(cfg, data):
    pasted = {(d.file, d.linenr): op for d in cfg.directives if (op := _paste_operator(d.str))}
    cmdline = _paste_operator(cfg.name)
    if not pasted and not cmdline:
        return ()

    columns = {}
    operators = set()
    for m in cfg.macro_usage:
        op = pasted.get((m.file, m.linenr), cmdline)
        if op:
            operators.add(op)
            columns.setdefault((m.usefile, int(m.useline)), set()).add(int(m.usecolumn))
    if not operators:
        return ()

    path = data.files[0]
    flags = os.environ.get("ADDRSTD_CPPCHECK_FLAGS", "").splitlines()
    cfg_defines = {}
    for define in cfg.name.split(";"):
        if define:
            name = define.split("=", 1)[0]
            cfg_defines[name] = define
    undefs = [f for f in flags if f.startswith("-U")]
    other_flags = [f for f in flags if not f.startswith(("-D", "-U"))]
    args = [*other_flags, *("-D" + d for d in cfg_defines.values()), *undefs]
    outputs = []
    if "##" in operators:
        proc = subprocess.run(
            ["cppcheck", "-E", "--quiet", "--max-configs=1", *args, path],
            encoding="utf-8",
            errors="replace",
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            check=True,
        )
        outputs.append(proc.stdout)
    if "%:%:" in operators:
        cc_args = []
        idx = 0
        while idx < len(args):
            arg = args[idx]
            if arg in ("-D", "-I", "-U") and idx + 1 < len(args):
                cc_args.extend([arg, args[idx + 1]])
                idx += 2
                continue
            if arg.startswith(("-D", "-I", "-U")) and len(arg) > 2:
                cc_args.append(arg)
            idx += 1
        cc_cmd = shlex.split(os.environ.get("CC", "cc"))
        proc = subprocess.run(
            [*cc_cmd, "-E", *cc_args, path],
            encoding="utf-8",
            errors="replace",
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            check=False,
        )
        if proc.returncode != 0:
            raise RuntimeError(proc.stderr or "preprocessor failed")
        outputs.append(proc.stdout)
    text = "\n".join(outputs)
    if not _KEYWORD_RE.search(text):
        return ()

    file_map = {os.path.normpath(p): p for p in data.files}
    tokens = []
    start, linenr = 0, 1
    cur = file_map.get(os.path.normpath(path))
    for marker in re.finditer(r'^#(?:line)? (\d+) "([^"]*)".*\n', text, re.MULTILINE):
        if cur:
            tokens.extend(_source_tokens(cur, text[start : marker.start()], linenr))
        cur = file_map.get(os.path.normpath(marker[2]))
        linenr = int(marker[1])
        start = marker.end()
    if cur:
        tokens.extend(_source_tokens(cur, text[start:], linenr))
    for tok in tokens:
        if tok.str in _VOLATILE or tok.str in _ASM:
            calls = columns.get((tok.file, tok.linenr), ())
            tok.column = next(iter(calls)) if len(calls) == 1 else 0
    return tokens


def _report_volatile_or_asm(tok, reported):
    if tok.str in _ASM:
        error_id = "noAsm"
        message = "Avoid inline assembly, including optimizer barriers."
    else:
        error_id = "noVolatile"
        message = "Avoid volatile except for scalar volatile sig_atomic_t signal flags."
    key = (tok.file, tok.linenr, error_id)
    if key not in reported:
        reported.add(key)
        cppcheck.reportError(tok, "error", message, error_id)


def _check_keywords(tokens, reported, allowed, raw):
    if not any(t.str in _VOLATILE or t.str in _ASM for t in tokens):
        return
    tokens = [t for t in tokens if not t.str.startswith(("/*", "//"))]
    words = [""] + ["sig_atomic_t" if t.originalName == "sig_atomic_t" else t.str for t in tokens] + [""]
    directive = None
    is_define = False
    for i, tok in enumerate(tokens, 1):
        if tok.str == "#" and (tok.file, tok.linenr) != directive:
            directive = (tok.file, tok.linenr)
            is_define = words[i + 1] == "define"
        if tok.str not in _VOLATILE and tok.str not in _ASM:
            continue
        loc = (tok.file, tok.linenr, tok.column)
        if loc[:2] == directive and not is_define:
            continue
        if tok.str in _VOLATILE and loc[:2] != directive and _is_signal_flag(words, i):
            if raw:
                allowed.add(loc)
            if loc in allowed:
                continue
        _report_volatile_or_asm(tok, reported)


@cppcheck.checker
def no_volatile_or_asm(cfg, data):
    reported = set()
    allowed = set()
    _check_keywords(data.rawTokens, reported, allowed, raw=True)
    for path in data.files[1:]:
        if path.endswith((".h", ".hpp")):
            _check_keywords(_header_tokens(path), reported, allowed, raw=True)
    _check_keywords(_expanded_tokens(cfg, data), reported, allowed, raw=True)
    _check_keywords(cfg.tokenlist, reported, allowed, raw=False)


def _is_float_int_pair(type_a, type_b):
    return (type_a in _FLOAT_TYPES and type_b in _INT_SCALAR_TYPES) or (
        type_a in _INT_SCALAR_TYPES and type_b in _FLOAT_TYPES
    )


def _report_float_bit_cast(tok, reported, message):
    key = (tok.file, tok.linenr, "noFloatBitCast")
    if key not in reported:
        reported.add(key)
        cppcheck.reportError(tok, "error", message, "noFloatBitCast")


@cppcheck.checker
def no_float_bit_cast(cfg, data):
    reported = set()
    for scope in cfg.scopes:
        if scope.type != "Union" or not scope.bodyStart:
            continue
        has_float = False
        has_int = False
        for var in scope.varlist:
            if var.isPointer or not var.nameToken or not var.nameToken.valueType:
                continue
            vt = var.nameToken.valueType
            if vt.type in _FLOAT_TYPES:
                has_float = True
            elif vt.type in _INT_SCALAR_TYPES:
                has_int = True
        if has_float and has_int:
            _report_float_bit_cast(
                scope.bodyStart,
                reported,
                "Avoid union type-punning between floating-point and integer types; use frexp/ldexp or byte serialization.",
            )

    for tok in cfg.tokenlist:
        if tok.str in ("memcpy", "memmove") and tok.next and tok.next.str == "(":
            args = cppcheckdata.getArguments(tok)
            if len(args) >= 2:
                vt0 = args[0].valueType
                vt1 = args[1].valueType
                if (
                    vt0
                    and vt1
                    and vt0.pointer == 1
                    and vt1.pointer == 1
                    and _is_float_int_pair(vt0.type, vt1.type)
                ):
                    _report_float_bit_cast(
                        tok,
                        reported,
                        "Avoid memcpy/memmove bit-casting between floating-point and integer types; use frexp/ldexp or byte serialization.",
                    )
        elif tok.isCast and tok.valueType and tok.valueType.pointer == 1:
            op = tok.astOperand1 or tok.astOperand2
            if op and op.valueType and op.valueType.pointer == 1:
                if _is_float_int_pair(tok.valueType.type, op.valueType.type):
                    _report_float_bit_cast(
                        tok,
                        reported,
                        "Avoid pointer-cast type-punning between floating-point and integer types; use frexp/ldexp or byte serialization.",
                    )
