"""d3d11 puts its own functions back into a context's method table (the grey ground of 2026-12-26), on the stand-in.

On Windows on ARM the composite points the entries of each context's own method table at its detours (hook_route=slot). In
the game d3d11 once wrote its functions back over OMSetRenderTargets, FinishCommandList, ExecuteCommandList, VSSetShader,
PSSetShader, Map and Unmap of the immediate context at one time. The composite re-armed only the two clears, and only from
the detours just lost: no world was inserted any more, and a load afterwards never got its height field.

test_host --table-wipe S writes the same functions into the same entries. Checked: the world is back within the next
frames, also after 300 wiped frames in a row and with the deferred contexts wiped as well; a load after the wipe copies its
field; another program's hook over the same entries stays where it is and the composite still sees every frame.
"""
import re

import pytest

import shellrun
import tapcheck
from test_composite_tap_gate import GAME_HOST, LATE, RELOAD_GATE, counts, started_line
from test_composite_tap_gate import taprun  # noqa: F401 (fixture)
from test_tagged import GAME, check_units_and_ui, free_area
from test_tap import finish

BACK = re.compile(r"hook route slot: d3d11 put its own functions back into the table of (the immediate|deferred) "
                  r"context ([0-9A-F]+): (.*); (\d+) re-armed at this Present \(event (\d+)")
ENTRIES = {"ExecuteCommandList", "OMSetRenderTargets", "FinishCommandList", "VSSetShader", "PSSetShader", "Map", "Unmap"}
SLOT = dict(mode="composite", insert="tagged", tag_rule="after", hook_route="slot", trace_frames="0", stats_ms="500")


def wiped_run(run, host_extra, seconds=9, wait=r"table: wipe"):
    """The rows of the stats and the picture from the last seconds of a run whose event came at 4 s."""
    run.set_ini(**SLOT)
    run.start_server("--rate", "60", seconds=seconds + 15)
    run.start_host(*GAME, *host_extra, seconds=seconds)
    run.wait_log(wait, which="host", timeout_s=20)
    n0 = len(run.log_lines())
    run.wait_log(r" stats ", timeout_s=10, start=n0)
    n1 = len(run.log_lines())
    run.wait_log(r" stats ", timeout_s=10, start=n1)
    img = shellrun.Image(run.shot())
    assert run.host.wait(seconds + 20) == 0, shellrun.tail(run.host_log, 10)
    rows = shellrun.stats(run.log_lines()[n1:])
    assert len(rows) >= 3, shellrun.tail(run.composite_log, 10)
    assert not any(r["disabled"] for r in rows)
    return img, rows


def assert_world_back(img, rows):
    assert sum(r["frames"] for r in rows) > 50
    assert sum(r["missed_ins"] for r in rows) == 0, [(r["missed_ins"], r["frames"]) for r in rows]
    srv, grey = free_area(img)
    assert srv > 0.9 and grey < 0.01, (srv, grey)
    check_units_and_ui(img)


def test_the_world_comes_back(run):
    img, rows = wiped_run(run, ("--table-wipe", "4"))
    assert_world_back(img, rows)
    back = [m for m in map(BACK.search, run.log_lines()) if m]
    # d3d11 may do it itself as well; the wipe is the event with every entry
    assert any(m.group(1) == "the immediate" and set(m.group(3).split(", ")) == ENTRIES for m in back), [m.group(0) for m in back]
    # one wiped frame: at most two without the world (the wipe comes at a frame's start)
    rows = shellrun.stats(run.log_lines())[1:]
    assert sum(r["missed_ins"] for r in rows) <= 2, [r["missed_ins"] for r in rows]


def test_the_deferred_contexts_too(run):
    img, rows = wiped_run(run, ("--table-wipe", "4", "--table-wipe-deferred", "1"))
    assert_world_back(img, rows)
    assert any(m and m.group(1) == "deferred" for m in map(BACK.search, run.log_lines()))


def test_many_wipes_in_a_row(run):
    """300 frames in a row are wiped: the log stays short, and the world is back when it ends."""
    img, rows = wiped_run(run, ("--table-wipe", "4", "--table-wipe-frames", "300"), seconds=16, wait=r"table: wipe 300 of 300")
    assert_world_back(img, rows)
    assert 10 <= len([1 for ln in run.log_lines() if BACK.search(ln)]) <= 20


def test_a_load_after_the_wipe_gets_its_field(run, taprun):  # noqa: F811
    """Load 1 is copied, the wipe comes, then a new load (tap_test_load): its copy needs 30 scene-clear frames, which only
    the re-armed ExecuteCommandList counts (NO_FIELD in the game)."""
    t = taprun(dict(RELOAD_GATE, tap_test="synth", hook_route="slot", **LATE), seconds=30,
               host=GAME_HOST + ("--table-wipe", "8"))
    t.wait_state("READY", load=1)
    assert tapcheck.consume(run.section, wait_s=5).code == 0
    t.wait_state("RELEASED", load=1)
    run.wait_log(r"table: wipe", which="host", timeout_s=20)
    run.set_ini(tap_test_load="1")
    t.wait_state("READY", load=2, copy=2)
    ok, scene = counts(started_line(run, 2, 2, timeout_s=2))
    assert ok >= 30 and scene >= 30
    assert tapcheck.consume(run.section, wait_s=5).code == 0
    t.wait_state("RELEASED", load=2)
    finish(run, seconds=60, composite=False)


@pytest.mark.parametrize("wipe", [0, 1])
def test_another_programs_hook_stays(run, wipe):
    """This program hooks two entries over the composite's detours: they are left alone and still lead to the composite.
    With a wipe a second before, the hook lies over the re-armed detours."""
    img, rows = wiped_run(run, (("--table-wipe", "3") if wipe else ()) + ("--table-hook", "4"), wait=r"table: this program hooked")
    assert_world_back(img, rows)
    end = [ln for ln in run.log_lines("host") if "table: at exit" in ln]
    assert len(end) == 1 and end[0].count("still hooked by this program") == 2, end
    calls = [int(n) for n in re.findall(r"\((\d+) calls\)", end[0])]
    assert min(calls) > 50, end


def test_nothing_happens_without_an_event(run):
    """The negative: a plain run says nothing of a whole table and misses no frame."""
    run.set_ini(**SLOT)
    run.start_host(*GAME, seconds=7)
    assert run.host.wait(30) == 0
    assert not [ln for ln in run.log_lines() if BACK.search(ln)]
    assert sum(r["missed_ins"] for r in shellrun.stats(run.log_lines())[1:]) == 0
