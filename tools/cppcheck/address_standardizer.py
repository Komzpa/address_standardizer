"""Project-specific checks for address_standardizer."""

import re

import cppcheck

# Skip quoted semicolons, including those in character literals.
_LITERAL = re.compile(r'"(?:[^"\\]|\\.)*"' r"|'(?:[^'\\]|\\.)*'")
_DEFINE = re.compile(r"^#\s*define\s+\w+(?:\([^)]*\))?\s*(.*)")
_CONTROL_FLOW = re.compile(r"\b(?:do|if|for|while|switch|return|break|continue)\b")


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
