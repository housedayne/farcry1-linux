#!/usr/bin/env python3
"""Rewrite #include paths in the Far Cry tree so they resolve on a case-sensitive
file system: backslashes become '/', and each path component is changed to the
case of the file that really exists. Only includes that resolve to a file inside
the tree are touched; system headers are left alone.

usage: fix_includes.py <tree root> [--dry-run]
"""
import os, re, sys

ROOT = os.path.abspath(sys.argv[1])
DRY = "--dry-run" in sys.argv
SKIP_DIRS = {"STLPORT", "Editor", "ResourceCompiler", "ResourceCompilerPC",
             "ResourceCompilerImage", "AMD64_ProjectFiles_VS2005", "FreeType2",
             "LinuxPort", ".git", "BinkSDK", "Ubisoft.com", "Win32APIWrapper", "FarCry_WinSV"}
EXTS = (".h", ".hpp", ".cpp", ".c", ".inl", ".cxx")
SYS_DIRS = ["/usr/include", "/usr/include/c++/13", "/usr/include/x86_64-linux-gnu",
            "/usr/include/x86_64-linux-gnu/c++/13"]
INC = re.compile(r'^(\s*#\s*include\s*)([<"])([^>"]+)([>"])', re.M)

_listing = {}
def listdir_ci(d):
    if d not in _listing:
        try:
            _listing[d] = {n.lower(): n for n in os.listdir(d)}
        except OSError:
            _listing[d] = {}
    return _listing[d]

def resolve_ci(base, rel):
    """Return the real-case relative path if base/rel exists ignoring case."""
    cur, out = base, []
    for part in rel.split("/"):
        if part in ("", "."):
            continue
        if part == "..":
            cur = os.path.dirname(cur); out.append(".."); continue
        real = listdir_ci(cur).get(part.lower())
        if real is None:
            return None
        cur = os.path.join(cur, real); out.append(real)
    return "/".join(out) if os.path.isfile(cur) else None

def is_system(rel):
    return any(os.path.isfile(os.path.join(d, rel)) for d in SYS_DIRS)

def module_root(path):
    relp = os.path.relpath(path, ROOT).split(os.sep)
    return os.path.join(ROOT, relp[0])

changed_files, unresolved = 0, {}
for dp, dns, fns in os.walk(ROOT):
    dns[:] = [d for d in dns if d not in SKIP_DIRS]
    for fn in fns:
        if not fn.lower().endswith(EXTS):
            continue
        path = os.path.join(dp, fn)
        with open(path, "rb") as f:
            raw = f.read()
        text = raw.decode("latin-1")
        search = [dp, os.path.join(ROOT, "CryCommon"), module_root(path)]

        def fix(m):
            pre, op, inc, cl = m.groups()
            norm = inc.replace("\\", "/")
            if op == "<" and is_system(norm):
                return m.group(0)
            for base in search:
                exact = os.path.join(base, norm)
                if os.path.isfile(exact):
                    return pre + op + norm + cl
                r = resolve_ci(base, norm)
                if r:
                    return pre + op + r + cl
            if norm != inc:          # at least fix the slashes
                unresolved.setdefault(inc, path)
                return pre + op + norm + cl
            unresolved.setdefault(inc, path)
            return m.group(0)

        new = INC.sub(fix, text)
        if new != text:
            changed_files += 1
            if not DRY:
                with open(path, "wb") as f:
                    f.write(new.encode("latin-1"))

print(f"files changed: {changed_files}")
sysish = {k: v for k, v in unresolved.items() if not is_system(k.replace('\\', '/'))}
print(f"unresolved includes (not in tree, not system): {len(sysish)}")
for k, v in sorted(sysish.items()):
    print(f"  {k}    (first seen in {os.path.relpath(v, ROOT)})")
