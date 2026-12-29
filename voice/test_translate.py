import os, sys
import pytest
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [HERE, os.path.join(HERE, "..", "CNL-Normalizer-main")]
from translate import translate
from cfr_builder.pipeline import build_cfr_from_command

@pytest.mark.parametrize("said,intent", [
    ("Okay, go back home.", "ABORT_RTL"),
    ("Abort mission now.", "ABORT_RTL"),
    ("Go to waypoint alpha.", "WAYPOINT_NAVIGATION"),
    ("Climb to 35 feet AGL.", "ALTITUDE_CHANGE"),
])
def test_accepted(said, intent):
    assert build_cfr_from_command(translate(said))["intent"] == intent

@pytest.mark.parametrize("said", [
    "Go to waypoint alpha if battery above 50 percent.",
    "Don't return home.",
    "Climb 35 feet.",
    "Kill the motors.",
    "Go to a height of 185 meters.",
])
def test_not_translated(said):
    assert translate(said) is None

@pytest.mark.parametrize("typed", ["GO TO HEIGHT OF 185 METERS", "go to altitude 50 meters AGL"])
def test_parser_height_fix(typed):
    with pytest.raises(Exception):
        build_cfr_from_command(typed)
