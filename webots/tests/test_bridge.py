"""Pure-Python controller and fake-bridge tests; not simulator evidence."""

import json
import socket
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "controllers" / "bridge"))

from bridge import (  # noqa: E402
    BridgeProtocol,
    compass_heading_deg,
    horizontal_arrived,
    horizontal_attitude_setpoints,
    kinematic_heading_deg,
    kinematic_step,
    KINEMATIC_MAX_ACCEL_MPS2,
    KINEMATIC_MAX_HORIZONTAL_SPEED_MPS,
    KINEMATIC_MAX_VERTICAL_SPEED_MPS,
    MAX_NAV_TILT_RAD,
    ned_target_to_world_enu,
    parse_command,
    vertical_control_delta,
    world_enu_to_ned,
)


class MessageValidationTests(unittest.TestCase):
    def test_valid_goto(self):
        command = parse_command({
            "type": "goto", "command_id": "cmd-1", "sequence_id": "seq-1",
            "north_m": 2, "east_m": -1, "altitude_m": 1, "heading_deg": 45,
        })
        self.assertEqual(command["north_m"], 2.0)
        self.assertEqual(command["east_m"], -1.0)
        self.assertEqual(command["tolerance_m"], 0.5)

    def test_valid_hold(self):
        command = parse_command({"type": "hold", "command_id": "cmd-2", "sequence_id": "seq-2"})
        self.assertEqual(command["type"], "hold")
        self.assertIsNone(command["heading_deg"])

    def test_rejects_malformed_and_out_of_range_commands(self):
        with self.assertRaises(ValueError):
            parse_command(b"{not-json")
        with self.assertRaises(ValueError):
            parse_command([])
        base = {"type": "goto", "command_id": "c", "sequence_id": "s",
                "north_m": 0, "east_m": 0, "altitude_m": 1}
        invalid = (
            {**base, "heading_deg": 360},
            {**base, "north_m": float("nan")},
            {**base, "east_m": 100},
            {**base, "altitude_m": 0},
            {**base, "unexpected": 1},
            {**base, "type": []},
            {**base, "type": "fly"},
        )
        for message in invalid:
            with self.subTest(message=message), self.assertRaises(ValueError):
                parse_command(message)


class CoordinateConversionTests(unittest.TestCase):
    def test_world_enu_to_relative_ned(self):
        self.assertEqual(
            world_enu_to_ned((12, -4, 2), (4, 5, 6), (10, -7, 1)),
            (3, 2, -1, 5, 4, -6),
        )

    def test_ned_target_to_world_enu(self):
        self.assertEqual(ned_target_to_world_enu(3, 2, 1, (10, -7, 1)), (12, -4, 2))

    def test_compass_bearing_is_clockwise_from_north(self):
        self.assertAlmostEqual(compass_heading_deg((1, 0, 0)), 0)
        self.assertAlmostEqual(compass_heading_deg((0, 1, 0)), 90)
        self.assertAlmostEqual(compass_heading_deg((-1, 0, 0)), 180)
        self.assertAlmostEqual(compass_heading_deg((0, -1, 0)), 270)
        with self.assertRaises(ValueError):
            compass_heading_deg((0, 0, 1))

    def test_vertical_offset_preserves_requested_physical_altitude(self):
        self.assertAlmostEqual(vertical_control_delta(1.0, 1.0), 0.0)
        self.assertGreater(vertical_control_delta(1.0, 0.5), 0.0)
        self.assertLess(vertical_control_delta(1.0, 1.5), 0.0)


class HorizontalControllerMathTests(unittest.TestCase):
    def test_north_and_east_errors_have_forward_and_right_signs(self):
        north_roll, north_pitch = horizontal_attitude_setpoints(1, 0, 0, 0, 0, 0, 0)
        east_roll, east_pitch = horizontal_attitude_setpoints(0, 1, 0, 0, 0, 0, 0)
        self.assertGreater(north_pitch, 0)
        self.assertAlmostEqual(north_roll, 0)
        self.assertGreater(east_roll, 0)
        self.assertAlmostEqual(east_pitch, 0)

    def test_heading_rotation_and_velocity_damping(self):
        roll, pitch = horizontal_attitude_setpoints(1, 0, 0, 0, 0, 0, 90)
        self.assertLess(roll, 0)
        self.assertAlmostEqual(pitch, 0, places=7)

        roll, pitch = horizontal_attitude_setpoints(0, 0, 0, 0, 0.5, 0, 0)
        self.assertAlmostEqual(roll, 0)
        self.assertLess(pitch, 0)

    def test_tilt_setpoints_are_clamped(self):
        roll, pitch = horizontal_attitude_setpoints(20, 20, 0, 0, 0, 0, 0)
        self.assertAlmostEqual(roll, MAX_NAV_TILT_RAD)
        self.assertAlmostEqual(pitch, MAX_NAV_TILT_RAD)

    def test_arrival_requires_position_and_low_speed(self):
        self.assertTrue(horizontal_arrived(0.1, 0.1, 0.1, 0.1, 0.2))
        self.assertFalse(horizontal_arrived(0.3, 0, 0, 0, 0.2))
        self.assertFalse(horizontal_arrived(0, 0, 0.3, 0, 0.2))


class KinematicStepTests(unittest.TestCase):
    def test_speed_and_acceleration_are_capped(self):
        position, velocity, _ = kinematic_step((0, 0, 0), (0, 0, 0), (100, 0, -100), 0.1)
        self.assertLessEqual((velocity[0] ** 2 + velocity[1] ** 2) ** 0.5,
                             KINEMATIC_MAX_HORIZONTAL_SPEED_MPS)
        self.assertLessEqual(abs(velocity[2]), KINEMATIC_MAX_VERTICAL_SPEED_MPS)
        self.assertAlmostEqual(velocity[0], KINEMATIC_MAX_ACCEL_MPS2 * 0.1)
        self.assertAlmostEqual(velocity[2], -KINEMATIC_MAX_ACCEL_MPS2 * 0.1)
        self.assertNotEqual(position, (0, 0, 0))

    def test_reaches_target_without_overshoot(self):
        target = (0.5, 0.25, -0.2)
        position = (0.0, 0.0, 0.0)
        velocity = (0.0, 0.0, 0.0)
        arrived = False
        for _ in range(1000):
            position, velocity, arrived = kinematic_step(position, velocity, target, 0.1)
            self.assertLessEqual(position[0], target[0])
            self.assertLessEqual(position[1], target[1])
            self.assertGreaterEqual(position[2], target[2])
            if arrived:
                break
        self.assertTrue(arrived)
        self.assertEqual(position, target)
        self.assertEqual(velocity, (0.0, 0.0, 0.0))

    def test_heading_tracks_target_or_requested_heading(self):
        self.assertAlmostEqual(kinematic_heading_deg(0, 0, 2, 0, 90, None), 0)
        self.assertAlmostEqual(kinematic_heading_deg(0, 0, 0, 2, 90, None), 90)
        self.assertAlmostEqual(kinematic_heading_deg(0, 0, 2, 0, 90, 270), 270)


class FakeBridgeLoopbackTests(unittest.TestCase):
    def test_goto_hold_ack_and_state(self):
        receiver = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        receiver.bind(("127.0.0.1", 0))
        receiver.settimeout(1.0)
        bridge = BridgeProtocol(command_port=0, state_port=receiver.getsockname()[1])
        client = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        client.settimeout(1.0)
        try:
            goto = {"type": "goto", "command_id": "g", "sequence_id": "s1",
                    "north_m": 2, "east_m": 1, "altitude_m": 1}
            client.sendto(json.dumps(goto).encode(), bridge.command_address)
            commands = bridge.receive_commands()
            ack = json.loads(client.recvfrom(4096)[0])
            self.assertEqual(len(commands), 1)
            self.assertTrue(ack["accepted"])
            self.assertEqual(ack["command_id"], "g")

            hold = {"type": "hold", "command_id": "h", "sequence_id": "s2"}
            client.sendto(json.dumps(hold).encode(), bridge.command_address)
            commands = bridge.receive_commands()
            ack = json.loads(client.recvfrom(4096)[0])
            self.assertEqual(commands[0]["type"], "hold")
            self.assertTrue(ack["accepted"])

            bridge.publish_state(1, 0, 0, -1, 0, 0, 0, 0, "h", "s2")
            state = json.loads(receiver.recvfrom(4096)[0])
            self.assertEqual(state["type"], "state")
            self.assertEqual(state["msg_counter"], 1)
            self.assertEqual(state["active_command_id"], "h")
        finally:
            client.close()
            receiver.close()
            bridge.close()


if __name__ == "__main__":
    unittest.main()
