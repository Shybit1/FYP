import pytest

from cfr_builder import CFRBuildError, build_cfr_from_command


@pytest.mark.parametrize("command", [
    "go to waypoint alpha if battery is low",
    "return home after 5 minutes",
    "formation wedge then climb to 100 meters AGL",
    "abort if battery is low",
    "climb to 100 meters AGL unless windy",
    "hold position for 2 minutes then land",
])
def test_leftover_words_are_rejected(command):
    with pytest.raises(CFRBuildError):
        build_cfr_from_command(command)


@pytest.mark.parametrize("command", [
    "return home",
    "abort mission now",
    "climb to 35 feet AGL",
    "go to waypoint alpha immediately",
    "form up in wedge formation",
    "hold position for 2 minutes",
])
def test_plain_commands_still_build(command):
    assert build_cfr_from_command(command)["intent"]


@pytest.mark.parametrize("command", [
    "loiter for 30 seconds at 100 meters AGL",
    "loiter at 100 meters AGL for 30 seconds",
])
def test_loiter_keeps_altitude_in_either_order(command):
    parameters = build_cfr_from_command(command)["parameters"]
    assert parameters["altitude"]["value"] == 100
    assert parameters["duration"]["value"] == 30
