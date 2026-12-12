"""Offline truth table and overlap fixture. Does not claim OAR runtime selection."""
import itertools
import json
from pathlib import Path

BASE = Path(__file__).resolve().parents[2] / "assets/animations/1p_dagger"
PHONE = ("ScalerPhone.esp", "800")
PLAYER = ("Skyrim.esm", "14")


def match(cfg, actor, left, right):
    fields = cfg["conditions"]
    assert len(fields) == 3
    for field in fields:
        form = field["Form"]
        key = form["pluginName"], form["formID"]
        if field["condition"] == "IsForm":
            assert key == PLAYER
            value = actor
        else:
            assert field["condition"] == "IsEquipped" and key == PHONE
            value = left if field["Left hand"] else right
        if (value == key) == field.get("negated", False):
            return False
    return True


def test_selection():
    config = [json.loads(next(BASE.rglob("1P_" + s + "_Dagger/config.json")).read_text("utf-8"))
              for s in ("Left", "Right")]
    assert [cfg["priority"] for cfg in config] == [101, 240000006]
    assert all(cfg["interruptible"] and cfg["replaceOnLoop"] for cfg in config)
    other = [None, ("Test.esp", "800"), ("Sword", "1"), ("Spell", "1"), ("Dagger", "2")]
    choices = other + [PHONE]
    count = 0
    for actor, left, right in itertools.product([PLAYER, ("NPC", "1")], choices, choices):
        hits = [i for i, cfg in enumerate(config) if match(cfg, actor, left, right)]
        expected = [] if actor != PLAYER or (left == PHONE) == (right == PHONE) else [0 if left == PHONE else 1]
        assert hits == expected, (actor, left, right, hits)
        count += 1
    rows = json.loads((BASE / "derived.json").read_text("utf-8"))
    overlap = {"1hm_idle", "dw1hm1hmidle", "1hm_1stp_walk", "1hm_1stp_run",
               "1hm_1stp_turnleft", "1hm_1stp_turnright", "dag_unequip", "dag_equip"}
    for leaf in overlap:
        competing = 230000006 if leaf == "dag_equip" else 210000005
        assert "R/" + leaf in rows and 100 < competing < config[1]["priority"]
    for side in "LR":
        for name in ("mt_sprintforwardsword", "dw_sprintforwardsword", "dag_equip",
                     "dag_unequip", "1hm_idle", "1hm_1stp_walk", "1hm_1stp_run"):
            row = rows[side + "/" + name]
            assert len(row["indices"]) == 21 and row["max_other"] < 1e-5
            assert (42 if side == "L" else 43) in row["indices"]
            assert row["stock"] != row["result"]
    assert len(rows) == 37
    print("PASS", count, "equipment states; 8 dispatch overlaps; 14 bilateral clip contracts")


if __name__ == "__main__":
    test_selection()
