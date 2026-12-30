"""Compare the tactical dispatch log with actual BattleJoined events from stack_preview.lua."""
import csv
from pathlib import Path
import re
import sys


def check(run):
    logs = run / "Logs" if (run / "Logs").is_dir() else run / "run" / "Logs"
    files = {path.name.lower(): path for path in logs.iterdir()}
    log = files["lua.log"].read_text(errors="replace")
    checks = re.findall(r"CHECK preview (\w+)((?: \d+){6})", log)
    damage = dict(re.findall(r"CHECK damage (\w+)((?: \d+){3})", log))
    assert sorted(name for name, _ in checks) in (["counter", "ranged", "stack"], ["counter", "flank", "river"]), checks
    if "CHECK smart war off" in log:
        preview = files.get("spunitpreview.csv")
        assert not preview or not preview.read_bytes().strip(), "Smart War issued a preview while disabled"
        tactics = files["playertacticalailog.csv"].read_text(errors="replace")
        for name, data in checks:
            if name in ("stack", "ranged"):
                _, x, y, head, actual, _ = map(int, data.split())
                assert head != actual
                assert re.search(rf"Looking at killing [^,]*LONGSWORDSMAN, X: {x}, Y: {y},", tactics), name
        print("Smart War off: no dispatch previews and legacy target selection preserved")
        return
    assert "CHECK smart war on" in log
    with files["spunitpreview.csv"].open() as stream:
        rows = [list(map(int, row)) for row in csv.reader(stream) if row]
    for name, data in checks:
        actor, x, y, head, actual, attack = map(int, data.split())
        hits = [r for r in rows if r[:5] == [0, 1, actor, x, y] and r[9] == 0]
        assert len(hits) == 1, (name, hits)
        hit = hits[0]
        assert hit[5:9] == [2, head, 2, actual], (name, hit)
        assert hit[10] == int(name == "ranged") and hit[17] > 0, (name, hit)
        expected = list(map(int, damage[name].split()))
        assert hit[16:19] == expected, (name, hit, expected)
        if name != "ranged":
            assert hit[15] == attack and hit[16] > 0, (name, hit, attack)
        if name == "counter":
            assert hit[15] > hit[14], hit
        if name in ("stack", "ranged"):
            assert actual != head, hit
        print(f"{name}: first={head} predicted=actual={actual} strength={hit[14]}->{hit[15]}")


if __name__ == "__main__":
    check(Path(sys.argv[1]))
