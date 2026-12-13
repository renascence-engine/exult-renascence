#!/usr/bin/env bash
# check-feature.sh: checklist items 1-4 of the SIR engineering policy.
#
#   tools/sir/check-feature.sh <branch> [base] [--feature NAME|any] [--registry FILE] [--no-whole]
#
# Compares <branch> with <base> (default origin/master) as base...branch and
# reads everything from git objects, so it never touches a worktree. Run it
# from any worktree of the engine repository.
#
#   1. build files   every new .cc/.h is listed in the autotools, Makefile.common
#                    (or module.mk wildcard), Makefile.mingw, msvc and iOS files
#   2. clang-format  clang-format --dry-run (version 19, as upstream CI) is clean
#                    on the lines the branch changed; whole-file counts are
#                    printed for information
#   3. exultmsg ids  ids added to data/exultmsg.txt lie in the feature's block in
#                    docs/sir/registry.md, collide with nothing, change no stock id
#   4. identity      author and committer of every commit is the noreply identity
#
# Exit status: 0 all pass, 1 any check fails, 2 usage or environment error.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
command -v python3 >/dev/null || { echo "check-feature.sh: python3 is required" >&2; exit 2; }
export CHECK_FEATURE_SCRIPT_DIR="$SCRIPT_DIR"
exec python3 - "$@" <<'PY'
import concurrent.futures as cf
import fnmatch
import os
import re
import shutil
import subprocess
import sys
import tempfile

NOREPLY_NAME = "lucky-git-repo"
NOREPLY_MAIL = "354001971+lucky-git-repo@users.noreply.github.com"
SRC_EXT = (".cc", ".cpp", ".h", ".hpp")
# Not part of the Exult/exult_studio-independent build lists checked here.
SKIP_BUILD_PREFIX = ("tools/", "android/", "ios/", "msvcstuff/", "content/", "docs/", "data/", ".github/", "mapedit/")


def usage(msg=None):
    if msg:
        print("check-feature.sh: " + msg, file=sys.stderr)
    print("usage: check-feature.sh <branch> [base=origin/master] [--feature NAME|any] [--registry FILE] [--no-whole]",
          file=sys.stderr)
    sys.exit(2)


def parse_args(argv):
    pos, opt = [], {"feature": None, "registry": None, "whole": True}
    it = iter(argv)
    for a in it:
        if a == "--feature":
            opt["feature"] = next(it, None) or usage("--feature needs a value")
        elif a == "--registry":
            opt["registry"] = next(it, None) or usage("--registry needs a value")
        elif a == "--no-whole":
            opt["whole"] = False
        elif a.startswith("-"):
            usage("unknown option " + a)
        else:
            pos.append(a)
    if not 1 <= len(pos) <= 2:
        usage()
    return pos[0], (pos[1] if len(pos) > 1 else "origin/master"), opt


def git(*args, check=True, text=True):
    r = subprocess.run(["git", *args], capture_output=True, text=text)
    if check and r.returncode:
        print("git %s failed: %s" % (" ".join(args), r.stderr.strip()), file=sys.stderr)
        sys.exit(2)
    return r.stdout


def am_listing(ref, path):
    """Names of the Makefile.am variables that list <path>, searching its own
    folder's Makefile.am first and then each parent folder's, by relative path."""
    parts = path.split("/")
    for i in range(len(parts) - 1, -1, -1):
        am = show(ref, "/".join(parts[:i] + ["Makefile.am"])) or ""
        rel = re.escape("/".join(parts[i:]))
        found = []
        for m in re.finditer(r"^([A-Za-z_][\w]*)\s*[+:]?=((?:[^\n]*\\\n)*[^\n]*)", am.replace("\r", ""), re.M):
            if re.search(r"(?<![\w.])" + rel + r"(?![\w.])", m.group(2)):
                found.append(m.group(1))
        if found:
            return found
    return []


_blob = {}


def show(ref, path):
    key = (ref, path)
    if key not in _blob:
        r = subprocess.run(["git", "show", "%s:%s" % (ref, path)], capture_output=True)
        _blob[key] = r.stdout.decode("utf-8", "replace") if r.returncode == 0 else None
    return _blob[key]


def hexrange_list(s):
    out = []
    for part in re.split(r"[,\s]+", s.strip()):
        if not part:
            continue
        m = re.fullmatch(r"(0x[0-9a-fA-F]+)(?:-(0x[0-9a-fA-F]+))?", part)
        if not m:
            continue
        lo = int(m.group(1), 16)
        out.append((lo, int(m.group(2), 16) if m.group(2) else lo))
    return out


def load_registry(path):
    """Machine-readable block: a ```sir-registry fence of 'name | branches | exultmsg ranges | depends' rows."""
    feats = {}
    if not path or not os.path.isfile(path):
        return feats
    inside = False
    for line in open(path, encoding="utf-8"):
        line = line.rstrip("\n")
        if line.startswith("```sir-registry"):
            inside = True
            continue
        if inside and line.startswith("```"):
            inside = False
            continue
        if not inside or not line.strip() or line.lstrip().startswith("#"):
            continue
        cols = [c.strip() for c in line.split("|")]
        if len(cols) < 3:
            continue
        feats[cols[0]] = {"branches": [b.strip() for b in cols[1].split(",") if b.strip()],
                          "blocks": hexrange_list(cols[2]),
                          "depends": [d.strip() for d in (cols[3] if len(cols) > 3 else "").split(",") if d.strip()]}
    return feats


def find_clang_format():
    cands = [os.environ.get("CLANG_FORMAT"), shutil.which("clang-format-19"),
             "/opt/homebrew/opt/llvm@19/bin/clang-format", "/usr/local/opt/llvm@19/bin/clang-format",
             shutil.which("clang-format")]
    for c in cands:
        if c and os.path.exists(c):
            v = subprocess.run([c, "--version"], capture_output=True, text=True).stdout
            return c, v.strip()
    return None, ""


def changed_ranges(base, branch, path):
    out = git("diff", "-U0", "%s...%s" % (base, branch), "--", path, check=False)
    rng = []
    for m in re.finditer(r"^@@ -\S+ \+(\d+)(?:,(\d+))? @@", out, re.M):
        start, n = int(m.group(1)), int(m.group(2) if m.group(2) is not None else 1)
        if n:
            rng.append((start, start + n - 1))
    return rng


def main():
    branch, base, opt = parse_args(sys.argv[1:])
    for ref in (branch, base):
        if subprocess.run(["git", "rev-parse", "--verify", "-q", ref + "^{commit}"], capture_output=True).returncode:
            usage("unknown revision " + ref)
    top = git("rev-parse", "--show-toplevel").strip()
    os.chdir(top)
    script_dir = os.environ["CHECK_FEATURE_SCRIPT_DIR"]
    registry_path = opt["registry"] or os.path.join(script_dir, "..", "..", "docs", "sir", "registry.md")
    registry = load_registry(registry_path)
    short = lambda r: git("rev-parse", "--short", r + "^{commit}").strip()
    print("check-feature: %s (%s) against %s (%s)" % (branch, short(branch), base, short(base)))
    nahead = git("rev-list", "--count", "%s..%s" % (base, branch)).strip()
    mb = git("merge-base", base, branch).strip()
    print("merge-base %s, %s commits not in base" % (mb[:9], nahead))

    results = []   # (number, title, ok, detail)
    details = []   # text blocks

    # ---- 1. build files -------------------------------------------------
    added = [f for f in git("diff", "--name-only", "--diff-filter=A", "%s...%s" % (base, branch)).split("\n")
             if f.endswith(SRC_EXT) and not f.startswith(SKIP_BUILD_PREFIX)]
    vcx, flt, pbx, mingw, common = (show(branch, p) or "" for p in (
        "msvcstuff/vs2019/Exult.vcxproj", "msvcstuff/vs2019/Exult.vcxproj.filters",
        "ios/Exult.xcodeproj/project.pbxproj", "Makefile.mingw", "Makefile.common"))
    rows, bad = [], 0
    for f in sorted(added):
        d, b = os.path.split(f)
        stem = f.rsplit(".", 1)[0]
        is_cc = f.endswith((".cc", ".cpp"))
        is_test = re.search(r"_test\.(cc|h)$", f) is not None
        mk = show(branch, os.path.join(d, "module.mk")) or ""
        o_re = re.compile(r"(^|[\s\\])" + re.escape(stem) + r"\.o(\s|\\|$)", re.M)
        r = {}
        # The file may be listed by the Makefile.am of its own folder or of any
        # parent folder (e.g. imagewin/Makefile.am lists gpuworld/x.cc).
        am_vars = am_listing(branch, f)
        r["am"] = bool(am_vars)
        # A header listed only in EXTRA_DIST is distributed data (e.g. a
        # generator's input), not a build source: no IDE project rows needed.
        dist_only = bool(am_vars) and not is_cc and all(v == "EXTRA_DIST" for v in am_vars)
        if is_test or dist_only:
            r.update({"mk": None, "mingw": None, "vcx": None, "flt": None, "pbx": None})
        else:
            wild = "wildcard" in mk and not re.search(r"filter-out[^\n]*" + re.escape(b), mk)
            if is_cc:
                r["mk"] = bool(o_re.search(common) or o_re.search(mk) or (wild and f.endswith(".cc")))
                r["mingw"] = bool(o_re.search(common) or o_re.search(mingw))
            else:
                r["mk"], r["mingw"] = None, None
            vpath = "..\\..\\" + f.replace("/", "\\")
            r["vcx"] = ('Include="%s"' % vpath) in vcx
            r["flt"] = ('Include="%s"' % vpath) in flt
            r["pbx"] = (" /* %s */ = {isa = PBXFileReference" % b) in pbx
        missing = [k for k, v in r.items() if v is False]
        bad += bool(missing)
        rows.append((f, r, missing))
    cell = lambda v: "-" if v is None else ("ok" if v else "MISSING")
    if rows:
        w = max(len(f) for f, _, _ in rows)
        t = ["%-*s  %-7s %-7s %-7s %-7s %-7s %-7s" % (w, "new file", "am", "mk/.o", "mingw", "vcxproj", "filters", "pbxproj")]
        for f, r, miss in rows:
            if miss or len(rows) <= 12:
                t.append("%-*s  %-7s %-7s %-7s %-7s %-7s %-7s" % (
                    w, f, cell(r["am"]), cell(r["mk"]), cell(r["mingw"]), cell(r["vcx"]), cell(r["flt"]), cell(r["pbx"])))
        details.append("1. Build files (rows shown for files with a gap, or all when 12 or fewer)\n" + "\n".join(
            "   " + x for x in t))
    results.append((1, "build files", bad == 0, "%d new source files, %d with gaps" % (len(rows), bad)))

    # ---- 2. clang-format -------------------------------------------------
    cf_bin, cf_ver = find_clang_format()
    touched = [f for f in git("diff", "--name-only", "--diff-filter=ACMR", "%s...%s" % (base, branch)).split("\n")
               if f.endswith(SRC_EXT)]
    ignore = [l.strip() for l in (show(base, ".clang-format-ignore") or "").splitlines()
              if l.strip() and not l.startswith("#")]
    touched = [f for f in touched if not any(fnmatch.fnmatch(f, p) for p in ignore)]
    if not cf_bin:
        results.append((2, "clang-format", False, "clang-format not found (brew install llvm@19, or set CLANG_FORMAT)"))
    else:
        style_txt = show(base, ".clang-format") or show(branch, ".clang-format")
        tmp = tempfile.mkdtemp(prefix="sir-cf-")
        style = os.path.join(tmp, ".clang-format")
        open(style, "w").write(style_txt)
        newfiles = set(added) | set(
            f for f in git("diff", "--name-only", "--diff-filter=A", "%s...%s" % (base, branch)).split("\n"))

        def run(f, lines):
            src = show(branch, f)
            cmd = [cf_bin, "--style=file:" + style, "--assume-filename=" + f, "--dry-run"]
            for lo, hi in lines or []:
                cmd.append("--lines=%d:%d" % (lo, hi))
            r = subprocess.run(cmd, input=src, capture_output=True, text=True)
            return len(re.findall(r": (?:warning|error): code should be clang-formatted", r.stderr))

        def work(f):
            rng = None if f in newfiles else changed_ranges(base, branch, f)
            if rng is not None and not rng:
                return f, 0, None
            ch = run(f, rng)
            whole = run(f, None) if opt["whole"] else None
            return f, ch, whole

        with cf.ThreadPoolExecutor(max_workers=max(2, (os.cpu_count() or 4))) as ex:
            res = sorted(ex.map(work, touched))
        shutil.rmtree(tmp, ignore_errors=True)
        viol = [(f, c, w) for f, c, w in res if c]
        tot = sum(c for _, c, _ in viol)
        whole_files = [(f, w) for f, _, w in res if w]
        if viol:
            details.append("2. clang-format violations on changed lines (%s)\n" % cf_ver + "\n".join(
                "   %5d  %s" % (c, f) for f, c, _ in viol[:60]) + ("\n   ... %d more files" % (len(viol) - 60)
                                                               if len(viol) > 60 else ""))
        if opt["whole"]:
            details.append("2b. information only: whole-file violations in touched files (includes upstream's own): "
                           "%d in %d of %d files" % (sum(w for _, w in whole_files), len(whole_files), len(res)))
        results.append((2, "clang-format", tot == 0, "%d violations on changed lines in %d of %d touched files%s" % (
            tot, len(viol), len(res), "" if "19." in cf_ver else " (WARNING: not clang-format 19: %s)" % cf_ver)))

    # ---- 3. exultmsg ids ----------------------------------------------------
    feat_arg = opt["feature"]
    if feat_arg is None:
        for name, info in registry.items():
            if branch in info["branches"]:
                feat_arg = name
                break
        else:
            feat_arg = re.sub(r"^(feature|pr|fix|sifixes)[-/]", "", branch)
    if feat_arg == "any":
        blocks = [r for info in registry.values() for r in info["blocks"]]
    else:
        # the feature's own block plus the blocks of its declared dependencies (a branch cut from a dependency's branch)
        blocks, seen, todo = [], set(), [feat_arg]
        while todo:
            name = todo.pop()
            if name in seen or name not in registry:
                continue
            seen.add(name)
            blocks += registry[name]["blocks"]
            todo += registry[name]["depends"]
    diff = git("diff", "-U0", "%s...%s" % (base, branch), "--", "data/exultmsg.txt", check=False)
    plus_rows = {(int(m.group(1), 16), m.group(2)) for m in re.finditer(r"^\+0x([0-9a-fA-F]+):(.*)$", diff, re.M)}
    minus_rows = {(int(m.group(1), 16), m.group(2)) for m in re.finditer(r"^-0x([0-9a-fA-F]+):(.*)$", diff, re.M)}
    # a row removed and re-added unchanged (a missing final newline, say) is not a change
    plus = [i for i, t in plus_rows if (i, t) not in minus_rows]
    minus = {i for i, t in minus_rows if (i, t) not in plus_rows}
    base_ids = {int(m.group(1), 16) for m in re.finditer(r"^0x([0-9a-fA-F]+):", show(base, "data/exultmsg.txt") or "", re.M)}
    base_ids_all = base_ids
    new_ids = [i for i in plus if i not in minus]
    modified = sorted(set(plus) & minus)
    removed = sorted(minus - set(plus))
    collide = sorted({i for i in new_ids if i in base_ids_all})
    dup = sorted({i for i in new_ids if new_ids.count(i) > 1})
    outside = sorted({i for i in new_ids if not any(lo <= i <= hi for lo, hi in blocks)})
    problems = []
    if new_ids and not blocks:
        problems.append("no registry block for feature '%s' (registry: %s)" % (feat_arg, "found" if registry else "NOT FOUND"))
    elif outside:
        problems.append("%d ids outside the block: %s" % (len(outside), " ".join("0x%X" % i for i in outside[:12])
                                                       + (" ..." if len(outside) > 12 else "")))
    if modified:
        problems.append("%d stock ids changed" % len(modified))
    if removed:
        problems.append("%d stock ids removed" % len(removed))
    if collide:
        problems.append("%d ids already used in base: %s" % (len(collide), " ".join("0x%X" % i for i in collide[:8])))
    if dup:
        problems.append("%d ids defined twice: %s" % (len(dup), " ".join("0x%X" % i for i in dup[:8])))
    if new_ids and problems:
        details.append("3. exultmsg ids (feature '%s', block %s)\n   " % (
            feat_arg, ", ".join("0x%X-0x%X" % b for b in blocks) or "none") + "\n   ".join(problems))
    results.append((3, "exultmsg ids", not problems, "%d ids added for feature '%s'%s" % (
        len(new_ids), feat_arg, ("; " + "; ".join(problems)) if problems else "; all inside its block" if new_ids else "")))

    # ---- 4. identity ----------------------------------------------------------
    log = git("log", "--format=%h|%an|%ae|%cn|%ce|%s", "%s..%s" % (base, branch))
    commits = [l.split("|", 5) for l in log.splitlines() if l]
    badc = [c for c in commits if not (c[1] == NOREPLY_NAME and c[2] == NOREPLY_MAIL
                                       and c[3] == NOREPLY_NAME and c[4] == NOREPLY_MAIL)]
    if badc:
        who = {}
        for c in badc:
            who[(c[2], c[4])] = who.get((c[2], c[4]), 0) + 1
        details.append("4. identity: commits not authored and committed as the noreply identity\n" + "\n".join(
            "   %s  %s <%s> / %s <%s>  %s" % (c[0], c[1], c[2], c[3], c[4], c[5][:60]) for c in badc[:10])
            + ("\n   ... %d more" % (len(badc) - 10) if len(badc) > 10 else "") + "\n   by (author, committer) email:\n"
            + "\n".join("   %4d  %s / %s" % (n, a, c) for (a, c), n in sorted(who.items(), key=lambda x: -x[1])))
    results.append((4, "identity", not badc, "%d of %d commits flagged" % (len(badc), len(commits))))

    # ---- report -----------------------------------------------------------------
    print()
    print("%-3s %-14s %-6s %s" % ("#", "check", "result", "detail"))
    print("%-3s %-14s %-6s %s" % ("-", "-" * 14, "-" * 6, "-" * 40))
    for n, title, ok, det in results:
        print("%-3d %-14s %-6s %s" % (n, title, "PASS" if ok else "FAIL", det))
    if details:
        print()
        print("\n\n".join(details))
    failed = [r for r in results if not r[2]]
    print()
    print("RESULT: %s" % ("PASS" if not failed else "FAIL (%s)" % ", ".join(str(r[0]) for r in failed)))
    sys.exit(1 if failed else 0)


main()
PY
