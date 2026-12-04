import socket
import sys
import time
import unittest
from pathlib import Path

BRIDGE_DIR = Path(__file__).resolve().parents[1] / "controllers" / "bridge"
sys.path.insert(0, str(BRIDGE_DIR))

from bridge import DiagnosticTcpServer  # noqa: E402
from diagnostic_protocol import DiagnosticConfig, FrameDecoder, encode_frame, make_envelope, recv_message  # noqa: E402


def create_config(port):
    return DiagnosticConfig(
        port=port,
        deployment_id="deployment-test",
        vehicle_id="vehicle-test",
        world_frame_id="world-test",
        local_frame_id="local-ned-test",
        origin_id="origin-test",
        max_frame_bytes=65536,
        frame_timeout_s=1.0,
        handshake_timeout_s=1.0,
        freshness_timeout_s=1.0,
        reconnect_backoff_s=0.1,
    )


class DiagnosticTcpServerTests(unittest.TestCase):
    def setUp(self):
        reservation = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        reservation.bind(("127.0.0.1", 0))
        self.port = reservation.getsockname()[1]
        reservation.close()
        self.config = create_config(self.port)
        self.bridge = DiagnosticTcpServer(self.config, "kinematic")
        self.client = socket.create_connection(("127.0.0.1", self.port), timeout=1)
        self.client.settimeout(0.01)
        self.decoder = FrameDecoder(self.config.max_frame_bytes)
        self.bridge.poll()

    def tearDown(self):
        self.client.close()
        self.bridge.close()

    def receive(self):
        deadline = time.monotonic() + 1
        while time.monotonic() < deadline:
            self.bridge.poll()
            message = self.decoder.pop()
            if message is not None:
                return message
            try:
                chunk = self.client.recv(65536)
            except TimeoutError:
                continue
            if not chunk:
                self.fail("bridge closed the diagnostic connection")
            self.decoder.feed(chunk)
        self.fail("timed out waiting for bridge message")

    def test_handshake_and_state_keep_unavailable_values_explicit(self):
        session_id = "provider-session-test"
        challenge = "fresh-challenge-test"
        hello = make_envelope(
            "HELLO",
            "hello-test",
            self.config,
            deployment_id=self.config.deployment_id,
            vehicle_id=self.config.vehicle_id,
            provider_session_id=session_id,
            session_challenge=challenge,
            payload={
                "preferred_protocol_version": "1.0",
                "supported_protocol_versions": ["1.0"],
                "required_features": ["field-validity-v1", "run-identity-v1"],
                "optional_features": ["source-monotonic-time-v1"],
                "read_only": True,
            },
        )
        self.client.sendall(encode_frame(hello, self.config.max_frame_bytes))
        welcome = self.receive()
        self.assertEqual(welcome["message_type"], "WELCOME")
        self.assertTrue(welcome["payload"]["accepted"])
        self.assertEqual(welcome["source_sequence"], welcome["payload"]["source_sequence_watermark"])
        self.assertEqual(
            welcome["frame"]["origin_id"],
            f"{self.config.origin_id}:{self.bridge.bridge_run_id}",
        )

        self.bridge.publish_state(1.0, 1, 2, -3, 90, 4, 5, 6, None, None)
        state = self.receive()
        self.assertEqual(state["message_type"], "STATE")
        self.assertGreater(state["source_sequence"], welcome["source_sequence"])
        fields = state["payload"]["fields"]
        self.assertEqual(fields["north_m"]["validity"], "VALID")
        self.assertEqual(fields["airspeed_mps"]["validity"], "UNAVAILABLE")
        self.assertEqual(fields["world_height_m"]["validity"], "UNAVAILABLE")
        self.assertEqual(fields["altitude_agl_m"]["validity"], "UNAVAILABLE")
        self.assertEqual(fields["energy_state"]["validity"], "UNAVAILABLE")

    def test_reused_reading_keeps_its_original_sample_reference(self):
        hello = make_envelope(
            "HELLO",
            "hello-test",
            self.config,
            deployment_id=self.config.deployment_id,
            vehicle_id=self.config.vehicle_id,
            provider_session_id="provider-session-test",
            session_challenge="challenge-test",
            payload={
                "preferred_protocol_version": "1.0",
                "supported_protocol_versions": ["1.0"],
                "required_features": ["field-validity-v1", "run-identity-v1"],
                "optional_features": [],
                "read_only": True,
            },
        )
        self.client.sendall(encode_frame(hello, self.config.max_frame_bytes))
        self.assertTrue(self.receive()["payload"]["accepted"])
        self.bridge.publish_state(1.0, 1, 2, -3, 90, 4, 5, 6, None, None)
        first = self.receive()
        self.bridge.publish_state(1.1, 1, 2, -3, 90, 4, 5, 6, None, None, sample_valid=False)
        self.assertEqual(self.receive()["message_type"], "STATUS")
        reused = self.receive()
        field = reused["payload"]["fields"]["north_m"]
        self.assertEqual(field["validity"], "REUSED")
        self.assertEqual(field["source_sequence"], first["source_sequence"])
        self.assertEqual(field["source_simulation_time_s"], first["simulation_time_s"])

    def test_identity_mismatch_is_rejected(self):
        hello = make_envelope(
            "HELLO",
            "hello-test",
            self.config,
            deployment_id="wrong-deployment",
            vehicle_id=self.config.vehicle_id,
            provider_session_id="provider-session-test",
            session_challenge="challenge-test",
            payload={
                "preferred_protocol_version": "1.0",
                "supported_protocol_versions": ["1.0"],
                "required_features": ["field-validity-v1", "run-identity-v1"],
                "optional_features": [],
                "read_only": True,
            },
        )
        self.client.sendall(encode_frame(hello, self.config.max_frame_bytes))
        welcome = self.receive()
        self.assertFalse(welcome["payload"]["accepted"])
        self.assertEqual(welcome["payload"]["reason_code"], "IDENTITY_MISMATCH")

    def test_unsupported_version_and_required_feature_are_rejected(self):
        hello = make_envelope(
            "HELLO",
            "hello-test",
            self.config,
            deployment_id=self.config.deployment_id,
            vehicle_id=self.config.vehicle_id,
            provider_session_id="provider-session-test",
            session_challenge="challenge-test",
            payload={
                "preferred_protocol_version": "2.0",
                "supported_protocol_versions": ["2.0"],
                "required_features": ["field-validity-v2"],
                "optional_features": [],
                "read_only": True,
            },
        )
        self.client.sendall(encode_frame(hello, self.config.max_frame_bytes))
        welcome = self.receive()
        self.assertFalse(welcome["payload"]["accepted"])
        self.assertEqual(welcome["payload"]["reason_code"], "UNSUPPORTED_VERSION")

    def test_unsupported_required_feature_is_rejected(self):
        hello = make_envelope(
            "HELLO",
            "hello-test",
            self.config,
            deployment_id=self.config.deployment_id,
            vehicle_id=self.config.vehicle_id,
            provider_session_id="provider-session-test",
            session_challenge="challenge-test",
            payload={
                "preferred_protocol_version": "1.0",
                "supported_protocol_versions": ["1.0"],
                "required_features": ["field-validity-v2"],
                "optional_features": [],
                "read_only": True,
            },
        )
        self.client.sendall(encode_frame(hello, self.config.max_frame_bytes))
        welcome = self.receive()
        self.assertFalse(welcome["payload"]["accepted"])
        self.assertEqual(welcome["payload"]["reason_code"], "UNSUPPORTED_REQUIRED_FEATURE")

    def test_unhashable_error_code_is_rejected_as_protocol_error(self):
        self.bridge.session = {
            "provider_session_id": "provider-session-test",
            "session_challenge": "challenge-test",
        }
        message = make_envelope(
            "ERROR",
            "provider-error-test",
            self.config,
            deployment_id=self.config.deployment_id,
            vehicle_id=self.config.vehicle_id,
            bridge_run_id=self.bridge.bridge_run_id,
            provider_session_id="provider-session-test",
            session_challenge="challenge-test",
            frame=self.config.frame_metadata(self.bridge.bridge_run_id),
            payload={"reason_code": [], "details": "bad code", "retryable": False},
        )
        with self.assertRaises(ValueError):
            self.bridge._validate_session_message(message)

    def test_bridge_error_message_reports_invalid_provider_operation(self):
        hello = make_envelope(
            "HELLO",
            "hello-test",
            self.config,
            deployment_id=self.config.deployment_id,
            vehicle_id=self.config.vehicle_id,
            provider_session_id="provider-session-test",
            session_challenge="challenge-test",
            payload={
                "preferred_protocol_version": "1.0",
                "supported_protocol_versions": ["1.0"],
                "required_features": ["field-validity-v1", "run-identity-v1"],
                "optional_features": [],
                "read_only": True,
            },
        )
        self.client.sendall(encode_frame(hello, self.config.max_frame_bytes))
        welcome = self.receive()
        self.assertTrue(welcome["payload"]["accepted"])
        invalid_request = make_envelope(
            "STATE",
            "provider-state-forbidden",
            self.config,
            deployment_id=self.config.deployment_id,
            vehicle_id=self.config.vehicle_id,
            bridge_run_id=welcome["bridge_run_id"],
            provider_session_id=welcome["provider_session_id"],
            session_challenge=welcome["session_challenge"],
            source_sequence=0,
            frame=self.config.frame_metadata(welcome["bridge_run_id"]),
        )
        self.client.sendall(encode_frame(invalid_request, self.config.max_frame_bytes))
        error = self.receive()
        self.assertEqual(error["message_type"], "ERROR")
        self.assertEqual(error["payload"]["reason_code"], "INVALID_MESSAGE")

    def test_simulation_time_rewind_invalidates_run_and_cache(self):
        previous_run = self.bridge.bridge_run_id
        self.bridge.publish_state(4.0, 0, 0, 0, 0, 0, 0, 0, None, None)
        self.bridge.publish_state(0.0, 0, 0, 0, 0, 0, 0, 0, None, None)
        self.assertNotEqual(self.bridge.bridge_run_id, previous_run)
        self.assertEqual(self.bridge.source_sequence, 1)
        self.assertIsNone(self.bridge.session)


if __name__ == "__main__":
    unittest.main()
