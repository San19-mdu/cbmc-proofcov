# Combines the per-test output of `cbmc --proof-coverage --proof-coverage-mcdc <mode>` into MC/DC.
# Reads the `MCDC:` lines of one or more CBMC outputs (files, or stdin) and reports, per decision,
# which condition outcomes were seen independent (gcc's masking-MC/DC accounting: a condition is
# covered when it has been independent both true and false over all tests).
# A condition masked only because flipping it would run a loop past --unwind ("masked-bound", result
# mode) is counted as masked, but listed so the bound can be raised.
#   python3 scripts/proof_coverage_mcdc_merge.py out1.txt out2.txt ...
import collections, re, sys

LINE = re.compile(r"^MCDC: (\w+) (\S+) c(\d+) value=([01-]) outcome=([01]) (independent|masked-bound|masked) (.*)$")

def merge(texts):
    seen = collections.OrderedDict()   # decision -> condition index -> {"text", "outcomes": set}
    modes = set()
    for text in texts:
        for line in text.splitlines():
            m = LINE.match(line.strip())
            if not m:
                continue
            mode, decision, k, value, _, kind, cond = m.groups()
            modes.add(mode)
            c = seen.setdefault(decision, {}).setdefault(int(k), {"text": cond, "outcomes": set(), "bound": set()})
            if kind == "independent":
                c["outcomes"].add(value == "1")
            elif kind == "masked-bound":
                c["bound"].add(value == "1")
    return modes, seen

def report(modes, seen):
    total = covered = 0
    out = [f"MC/DC ({', '.join(sorted(modes)) or '-'} mode), combined over the tests"]
    for decision, conds in seen.items():
        n = sum(len(c["outcomes"]) for c in conds.values())
        full = sum(len(c["outcomes"]) == 2 for c in conds.values())
        out.append(f"{decision}: condition outcomes {n}/{2 * len(conds)}, conditions with MC/DC {full}/{len(conds)}")
        for k in sorted(conds):
            c = conds[k]
            o = " ".join(v for v, b in (("true", True), ("false", False)) if b in c["outcomes"]) or "none"
            note = "" if len(c["outcomes"]) == 2 else "   <- not covered"
            if c["bound"] - c["outcomes"]:
                note += " (masked by the loop bound? raise --unwind)"
            out.append(f"  c{k} {c['text']}: {o}{note}")
        total += 2 * len(conds)
        covered += n
    out.append(f"total condition outcomes covered: {covered}/{total}")
    return "\n".join(out)

if __name__ == "__main__":
    texts = [open(f).read() for f in sys.argv[1:]] if len(sys.argv) > 1 else [sys.stdin.read()]
    print(report(*merge(texts)))
