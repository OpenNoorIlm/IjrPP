#!/usr/bin/env python3
"""Check the generated C++ runtime against the documented runtime ABI.

Compiles tests/runtime_abi/main.ijr (a program that uses every runtime
feature) with --keep-cpp, then:
  * parses the names declared between the runtime ABI markers,
  * compares them with the inventory block in docs/runtime_abi.md,
  * checks every `ijr::name` used elsewhere in the file is documented,
  * checks every emitted `IJR_*` macro is documented,
  * checks the ABI version in the doc, the generated macro and the embed
    header agree.
"""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DOC = ROOT / "docs" / "runtime_abi.md"
EMBED = ROOT / "src" / "embed" / "ijr_embed.h"
PROG = ROOT / "tests" / "runtime_abi" / "main.ijr"


def fail(msg):
    print("RUNTIME ABI: FAIL: " + msg)
    sys.exit(1)


# ---------------------------------------------------------------- C++ scan

KEYWORDS = {
    "if", "for", "while", "switch", "return", "catch", "sizeof", "decltype",
    "alignof", "static_assert", "assert", "defined", "template", "typename",
    "throw", "new", "delete", "do", "else",
}


def strip_literals(line):
    """Drop string/char literals and // comments so braces and parens in them
    do not confuse the scanner."""
    out = []
    i = 0
    while i < len(line):
        c = line[i]
        if c in "\"'":
            q = c
            i += 1
            while i < len(line):
                if line[i] == "\\":
                    i += 2
                    continue
                if line[i] == q:
                    i += 1
                    break
                i += 1
            out.append(" ")
            continue
        if c == "/" and i + 1 < len(line) and line[i + 1] == "/":
            break
        out.append(c)
        i += 1
    return "".join(out)


def strip_template_prefix(text):
    t = text.lstrip()
    if not t.startswith("template"):
        return text
    i = t.find("<")
    if i < 0:
        return text
    depth = 0
    for j in range(i, len(t)):
        if t[j] == "<":
            depth += 1
        elif t[j] == ">":
            depth -= 1
            if depth == 0:
                return t[j + 1:]
    return text


def declared_names(line):
    names = set()
    t = strip_template_prefix(line).strip()
    if not t:
        return names
    m = re.search(r"\bstruct\s+([A-Za-z_]\w*)", t)
    if m:
        names.add(m.group(1))
    m = re.search(r"\bclass\s+([A-Za-z_]\w*)", t)
    if m:
        names.add(m.group(1))
    m = re.search(r"\busing\s+([A-Za-z_]\w*)\s*=", t)
    if m:
        names.add(m.group(1))
    m = re.search(r"\boperator\s*([^\s(]+)\s*\(", t)
    if m:
        names.add("operator" + m.group(1))
    else:
        m = re.search(r"([A-Za-z_]\w*)\s*\(", t)
        if m and m.group(1) not in KEYWORDS:
            names.add(m.group(1))
    return names


def scan_runtime(region):
    """Names declared at namespace-ijr scope (or global scope) in the runtime
    region, plus the macros it defines."""
    names, macros = set(), set()
    scopes = []          # ('ns', name) or ('block', '')
    buf = ""
    for raw in region.splitlines():
        line = strip_literals(raw)
        stripped = line.strip()
        if not stripped:
            continue
        if stripped.startswith("#"):
            if stripped.startswith("#define") and not scopes:
                m = re.match(r"#define\s+([A-Za-z_]\w*)", stripped)
                if m:
                    macros.add(m.group(1))
            continue
        # declarations only at namespace ijr scope or global scope
        if not scopes or (len(scopes) == 1 and scopes[0] == ("ns", "ijr")):
            names |= declared_names(line)
        buf = ""
        for ch in line:
            if ch == "{":
                m = re.search(r"namespace\s+([A-Za-z_]\w*)\s*$", buf)
                scopes.append(("ns", m.group(1)) if m else ("block", ""))
                buf = ""
            elif ch == "}":
                if scopes:
                    scopes.pop()
                buf = ""
            else:
                buf += ch
    return names, macros


# ---------------------------------------------------------------- the check

def main():
    doc = DOC.read_text()
    m = re.search(r"Version:\s*\*\*(\d+)\*\*", doc)
    if not m:
        fail("docs/runtime_abi.md has no 'Version: **N**' line")
    doc_version = int(m.group(1))
    m = re.search(r"<!-- runtime-abi:begin -->(.*?)<!-- runtime-abi:end -->", doc, re.S)
    if not m:
        fail("docs/runtime_abi.md has no runtime-abi inventory block")
    inventory = {ln.strip() for ln in m.group(1).splitlines() if ln.strip()}

    tmp = Path(tempfile.mkdtemp(prefix="ijr_abi_", dir="/tmp/opencode" if Path("/tmp/opencode").is_dir() else None))
    binary = tmp / "prog"
    out = subprocess.run(
        [str(ROOT / "ijr-compile"), str(PROG), "-o", str(binary), "--no-cache", "--keep-cpp"],
        cwd=ROOT, capture_output=True, text=True)
    if out.returncode != 0:
        print(out.stdout + out.stderr)
        fail("could not compile tests/runtime_abi/main.ijr")
    km = re.search(r"kept (\S+)", out.stdout)
    if not km:
        fail("--keep-cpp did not report the generated C++ file")
    cpp = Path(km.group(1)).read_text()

    run = subprocess.run([str(binary)], capture_output=True, text=True)
    if run.returncode != 0:
        fail("the runtime coverage program returned %d" % run.returncode)

    # 1. the runtime region declares exactly the documented inventory
    cm = re.search(r"// ==== Ijr\+\+ runtime ABI (\d+): begin ====\n(.*?)// ==== Ijr\+\+ runtime ABI \d+: end ====", cpp, re.S)
    if not cm:
        fail("the generated C++ has no runtime ABI marker/region")
    cpp_version = int(cm.group(1))
    region = cm.group(2)
    emitted, macros = scan_runtime(region)
    surface = emitted | macros

    extra = surface - inventory
    if extra:
        fail("documented inventory is missing runtime names: " + ", ".join(sorted(extra)))
    absent = inventory - surface
    if absent:
        fail("runtime coverage program does not emit documented names: " + ", ".join(sorted(absent)))

    # 2. every ijr:: name used anywhere is documented
    used = set(re.findall(r"\bijr::([A-Za-z_]\w*)", "\n".join(strip_literals(l) for l in cpp.splitlines())))
    undoc = used - inventory
    if undoc:
        fail("generated code uses undocumented ijr:: names: " + ", ".join(sorted(undoc)))

    # 3. every IJR_* macro is documented
    all_macros = set(re.findall(r"^#define\s+(IJR_\w+)", cpp, re.M))
    undoc_macros = (all_macros | macros) - inventory
    if undoc_macros:
        fail("generated code defines undocumented macros: " + ", ".join(sorted(undoc_macros)))
    missing_macros = macros - all_macros
    if missing_macros:
        fail("runtime macros not visible in the file: " + ", ".join(sorted(missing_macros)))

    # 4. versions agree: doc, generated code, embed header
    em = re.search(r"#define\s+IJR_RUNTIME_ABI\s+(\d+)", EMBED.read_text())
    if not em:
        fail("src/embed/ijr_embed.h does not define IJR_RUNTIME_ABI")
    embed_version = int(em.group(1))
    if not (doc_version == cpp_version == embed_version):
        fail("ABI version mismatch: doc=%d generated=%d embed=%d"
             % (doc_version, cpp_version, embed_version))
    gm = re.search(r"#define\s+IJR_RUNTIME_ABI\s+(\d+)", cpp)
    if not gm or int(gm.group(1)) != doc_version:
        fail("generated IJR_RUNTIME_ABI macro does not match the doc")

    print("RUNTIME ABI OK (version %d: %d documented names)"
          % (doc_version, len(inventory)))


if __name__ == "__main__":
    main()
