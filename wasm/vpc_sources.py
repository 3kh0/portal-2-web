#!/usr/bin/env python3
"""Print the .c/.cpp files (or --nut scripts) a .vpc project compiles, one per line, relative to the repo root."""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFINES = {"POSIX", "LINUX", "LINUXALL", "NO_STEAM", "NO_CEG"}
TOKEN = re.compile(r'"([^"]*)"|(\[[^\]]*\])|(\{)|(\})|([^\s"\[\]{}]+)')


def condition(text):
    expr = re.sub(r"\$(\w+)", lambda m: str(m[1].upper() in DEFINES), text[1:-1])
    return bool(eval(expr.replace("&&", " and ").replace("||", " or ").replace("!", " not ")))


def statements(path):
    """Yield (words, condition, bracket) where bracket is '{', '}' or None."""
    text = open(path, encoding="latin-1").read().replace("\r", "")
    text = re.sub(r"\\[ \t]*\n", " ", text)
    for line in text.split("\n"):
        line = re.sub(r"//.*", "", line)
        words, cond = [], True
        for quoted, cnd, opening, closing, bare in TOKEN.findall(line):
            if cnd:
                # inside a file list it applies to the file before it
                if len(words) > 2 and words[0].lower() == "$file":
                    if not condition(cnd):
                        words.pop()
                else:
                    cond = condition(cnd)
            elif opening or closing:
                if words:
                    yield words, cond, None
                    words, cond = [], True
                yield [], True, opening or closing
            else:
                words.append(quoted or bare)
        if words:
            yield words, cond, None


def collect(path, macros, files):
    stack, pending, excluding = [], True, None
    for words, cond, bracket in statements(path):
        if bracket == "{":
            stack.append(pending)
            pending = True
            continue
        if bracket == "}":
            stack.pop()
            pending = True
            continue
        live = cond and all(stack)
        key = words[0].lower()
        expand = lambda s: re.sub(r"\$(\w+)", lambda m: macros.get(m[1].upper(), m[0]), s).replace("\\", "/")
        pending = cond
        if key in ("$file", "-$file", "$dynamicfile", "$folder", "$project"):
            excluding = None
        if key == "$macro" and live:
            macros[words[1].upper()] = expand(words[2])
        elif key == "$include" and live:
            inc = os.path.join(os.path.dirname(path), expand(words[1]))
            if "vpc_scripts" not in inc:
                collect(inc, macros, files)
        elif key in ("$file", "-$file", "$dynamicfile") and live:
            for name in words[1:]:
                full = os.path.normpath(os.path.join(macros["PROJDIR"], expand(name)))
                if key == "-$file":
                    files.pop(full.lower(), None)
                else:
                    files[full.lower()] = full
                    excluding = full
        elif key == "$excludedfrombuild" and live and excluding and words[1].lower().startswith(("yes", "true")):
            files.pop(excluding.lower(), None)


def real_case(path):
    """Resolve windows-style case differences against the tree."""
    cur = ROOT
    for part in os.path.relpath(path, ROOT).split(os.sep):
        names = os.listdir(cur) if os.path.isdir(cur) else []
        cur = os.path.join(cur, next((n for n in names if n == part), next((n for n in names if n.lower() == part.lower()), part)))
    return cur


def main():
    nut = "--nut" in sys.argv
    vpc = os.path.abspath([a for a in sys.argv[1:] if not a.startswith("--")][0])
    files = {}
    collect(vpc, {"SRCDIR": ROOT, "PROJDIR": os.path.dirname(vpc)}, files)
    for full in files.values():
        if full.lower().endswith(".nut" if nut else (".cpp", ".c", ".cc", ".cxx")):
            print(os.path.relpath(real_case(full), ROOT))


main()
