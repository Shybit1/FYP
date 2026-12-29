import http.client
import socket
import struct
import threading
import time
import unittest
import sys
from pathlib import Path
from http.server import ThreadingHTTPServer

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "demo"))
from backend import server  # noqa: E402
from backend.webots_diagnostic import DiagnosticProviderClient
from diagnostic_protocol import (
    FIELD_KEYS,
    REQUIRED_FEATURES,
    ConfigurationError,
    DiagnosticConfig,
    FrameDecoder,
    ProtocolError,
    encode_frame,
    make_envelope,
    recv_message,
)


def make_diagnostic_config(port=9102):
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
        freshness_timeout_s=0.25,
        reconnect_backoff_s=0.05,
    )


def state_message(config, session, sequence=1, sim_time=1.0):
    fields = {
        key: {
            "value": None,
            "unit": None,
            "reference": None,
            "validity": "UNAVAILABLE",
            "provenance": {
                "kind": "unavailable",
                "backend": "kinematic",
                "source_id": "not-provided",
            },
            "source_sequence": None,
            "source_simulation_time_s": None,
            "diagnostic_raw_value": None,
        }
        for key in FIELD_KEYS
    }
    fields["north_m"] = {
        "value": 1.0,
        "unit": "m",
        "reference": f"local_ned:{config.local_frame_id}",
        "validity": "VALID",
        "provenance": {
            "kind": "simulator_world",
            "backend": "kinematic",
            "source_id": "test-world-position",
        },
        "source_sequence": sequence,
        "source_simulation_time_s": sim_time,
        "diagnostic_raw_value": None,
    }
    return make_envelope(
        "STATE",
        f"state-{sequence}",
        config,
        deployment_id=config.deployment_id,
        vehicle_id=config.vehicle_id,
        bridge_run_id="run-test",
        provider_session_id=session["provider_session_id"],
        session_challenge=session["session_challenge"],
        source_sequence=sequence,
        simulation_time_s=sim_time,
        frame=config.frame_metadata("run-test"),
        payload={
            "backend": {"name": "kinematic", "version": "1"},
            "fields": fields,
            "command_correlations": {
                "active_command_id": None,
                "active_sequence_id": None,
            },
        },
    )


def welcome_message(config, session, watermark=0):
    return make_envelope(
        "WELCOME",
        "welcome-test",
        config,
        deployment_id=config.deployment_id,
        vehicle_id=config.vehicle_id,
        bridge_run_id="run-test",
        provider_session_id=session["provider_session_id"],
        session_challenge=session["session_challenge"],
        source_sequence=watermark,
        frame=config.frame_metadata("run-test"),
        payload={
            "accepted": True,
            "reason_code": None,
            "selected_protocol_version": "1.0",
            "accepted_features": list(REQUIRED_FEATURES),
            "rejected_features": [],
            "backend": {"name": "kinematic", "version": "1"},
            "source_sequence_watermark": watermark,
            "capabilities": {
                name: {"supported": supported, "configured": supported}
                for name, supported in (
                    ("local_ned_position", True),
                    ("local_ned_velocity", True),
                    ("heading", True),
                    ("geodetic_position", False),
                    ("altitude_agl", False),
                    ("altitude_amsl", False),
                    ("airspeed", False),
                    ("fuel_or_energy", False),
                )
            },
        },
    )


class FramedTransportTests(unittest.TestCase):
    def test_partial_reads_and_multiple_frames(self):
        first = encode_frame({"message_type": "HELLO", "value": "a"}, 1024)
        second = encode_frame({"message_type": "STATE", "value": "b"}, 1024)
        decoder = FrameDecoder(1024)
        decoder.feed(first[:2])
        self.assertIsNone(decoder.pop())
        decoder.feed(first[2:] + second)
        self.assertEqual(decoder.pop()["message_type"], "HELLO")
        self.assertEqual(decoder.pop()["message_type"], "STATE")
        self.assertIsNone(decoder.pop())

    def test_rejects_invalid_frames(self):
        invalid_frames = (
            (struct.pack("!I", 0), 1024),
            (struct.pack("!I", 5) + b"{}{}", 4),
            (struct.pack("!I", 1) + b"\xff", 1024),
            (struct.pack("!I", 1) + b"[", 1024),
            (struct.pack("!I", 7) + b"{bad!!!", 1024),
            (struct.pack("!I", 13) + b'{"a":1,"a":2}', 1024),
        )
        for frame, limit in invalid_frames:
            with self.subTest(frame=frame), self.assertRaises(ProtocolError):
                FrameDecoder(limit).feed(frame)

    def test_rejects_truncated_frame_on_eof(self):
        decoder = FrameDecoder(1024)
        decoder.feed(struct.pack("!I", 4) + b"{}")
        with self.assertRaisesRegex(ProtocolError, "truncated"):
            decoder.finish()

    def test_missing_and_invalid_configuration_fail_closed(self):
        with self.assertRaises(ConfigurationError) as missing:
            DiagnosticConfig.from_env({})
        self.assertEqual(missing.exception.reason_code, "CONFIGURATION_MISSING")
        values = {
            "WEBOTS_DIAGNOSTIC_PORT": "9102",
            "WEBOTS_DIAGNOSTIC_DEPLOYMENT_ID": "deployment",
            "WEBOTS_DIAGNOSTIC_VEHICLE_ID": "vehicle",
            "WEBOTS_DIAGNOSTIC_WORLD_FRAME_ID": "world",
            "WEBOTS_DIAGNOSTIC_LOCAL_FRAME_ID": "ned",
            "WEBOTS_DIAGNOSTIC_ORIGIN_ID": "origin",
            "WEBOTS_DIAGNOSTIC_MAX_FRAME_BYTES": "65536",
            "WEBOTS_DIAGNOSTIC_FRAME_TIMEOUT_S": "1",
            "WEBOTS_DIAGNOSTIC_HANDSHAKE_TIMEOUT_S": "1",
            "WEBOTS_DIAGNOSTIC_FRESHNESS_TIMEOUT_S": "nan",
            "WEBOTS_DIAGNOSTIC_RECONNECT_BACKOFF_S": "1",
        }
        with self.assertRaises(ConfigurationError) as invalid:
            DiagnosticConfig.from_env(values)
        self.assertEqual(invalid.exception.reason_code, "CONFIGURATION_INVALID")


class ProviderValidationTests(unittest.TestCase):
    def setUp(self):
        self.config = make_diagnostic_config()
        self.provider = DiagnosticProviderClient(self.config)
        self.session = {
            "provider_session_id": "provider-session",
            "session_challenge": "fresh-challenge",
        }
        self.provider._session = self.session
        self.provider._accept_welcome(welcome_message(self.config, self.session, watermark=7), self.session)

    def test_watermark_validity_freshness_and_duplicate_rejection(self):
        first = state_message(self.config, self.session, sequence=8, sim_time=2.0)
        self.provider._accept_message(first)
        before = self.provider.snapshot()
        self.assertEqual(before["provider_status"], "AVAILABLE_TELEMETRY")
        self.assertEqual(before["source_sequence"], 8)
        self.assertFalse(before["planning_ready"])
        self.assertFalse(before["execution_authorized"])
        with self.assertRaises(ProtocolError):
            self.provider._accept_message(first)
        after = self.provider.snapshot()
        self.assertEqual(after["provider_receive_monotonic_s"], before["provider_receive_monotonic_s"])
        self.provider._received_monotonic -= 1
        self.assertEqual(self.provider.snapshot()["provider_status"], "STALE")

    def test_repeated_simulation_time_does_not_refresh_receipt_freshness(self):
        self.provider._accept_message(state_message(self.config, self.session, sequence=8, sim_time=2.0))
        before = self.provider.snapshot()
        repeated = state_message(self.config, self.session, sequence=9, sim_time=2.0)
        with self.assertRaises(ProtocolError) as duplicate:
            self.provider._accept_message(repeated)
        self.assertEqual(duplicate.exception.reason_code, "DUPLICATE_SAMPLE")
        after = self.provider.snapshot()
        self.assertEqual(after["source_sequence"], before["source_sequence"])
        self.assertEqual(after["provider_receive_monotonic_s"], before["provider_receive_monotonic_s"])

    def test_rejects_watermark_sequence_and_simulation_rewind(self):
        with self.assertRaises(ProtocolError):
            self.provider._accept_message(state_message(self.config, self.session, sequence=7, sim_time=1.0))
        self.provider._accept_message(state_message(self.config, self.session, sequence=8, sim_time=2.0))
        with self.assertRaises(ProtocolError) as rewind:
            self.provider._accept_message(state_message(self.config, self.session, sequence=9, sim_time=1.0))
        self.assertEqual(rewind.exception.reason_code, "SIMULATION_TIME_REWIND")
        with self.assertRaises(ProtocolError):
            self.provider._accept_message(state_message(self.config, self.session, sequence=6, sim_time=3.0))

    def test_invalid_sample_does_not_refresh_receipt_freshness(self):
        sample = state_message(self.config, self.session, sequence=8, sim_time=2.0)
        sample["payload"]["fields"]["north_m"] = {
            "value": None,
            "unit": "m",
            "reference": f"local_ned:{self.config.local_frame_id}",
            "validity": "INVALID",
            "provenance": {
                "kind": "simulator_world",
                "backend": "kinematic",
                "source_id": "failed-world-position-read",
            },
            "source_sequence": 8,
            "source_simulation_time_s": 2.0,
            "diagnostic_raw_value": None,
        }
        self.provider._accept_message(sample)
        snapshot = self.provider.snapshot()
        self.assertEqual(snapshot["provider_status"], "INVALID_SAMPLE")
        self.assertIsNone(snapshot["provider_receive_monotonic_s"])
        self.assertFalse(snapshot["available"])

    def test_mismatched_session_and_invalid_field_semantics_rejected(self):
        mismatch = state_message(self.config, self.session)
        mismatch["session_challenge"] = "other"
        with self.assertRaises(ProtocolError):
            self.provider._accept_message(mismatch)
        invalid = state_message(self.config, self.session)
        invalid["payload"]["fields"]["north_m"]["value"] = None
        invalid["payload"]["fields"]["north_m"]["validity"] = "VALID"
        with self.assertRaises(ProtocolError):
            self.provider._accept_message(invalid)

    def test_backend_and_field_reference_cannot_change_or_be_fabricated(self):
        changed_backend = state_message(self.config, self.session)
        changed_backend["payload"]["backend"]["name"] = "pid"
        with self.assertRaises(ProtocolError):
            self.provider._accept_message(changed_backend)
        wrong_reference = state_message(self.config, self.session)
        wrong_reference["payload"]["fields"]["north_m"]["reference"] = "local_ned:other-run"
        with self.assertRaises(ProtocolError):
            self.provider._accept_message(wrong_reference)

    def test_tcp_handshake_coalesced_messages_and_shutdown_invalidation(self):
        listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        listener.bind(("127.0.0.1", 0))
        listener.listen(1)
        listener.settimeout(3)
        config = make_diagnostic_config(listener.getsockname()[1])
        provider = DiagnosticProviderClient(config)
        errors = []

        def fake_bridge():
            try:
                connection, _ = listener.accept()
                with connection:
                    decoder = FrameDecoder(config.max_frame_bytes)
                    hello = recv_message(connection, decoder, 2)
                    session = {
                        "provider_session_id": hello["provider_session_id"],
                        "session_challenge": hello["session_challenge"],
                    }
                    response = (
                        encode_frame(welcome_message(config, session, watermark=4), config.max_frame_bytes)
                        + encode_frame(state_message(config, session, sequence=5), config.max_frame_bytes)
                    )
                    connection.sendall(response)
                    time.sleep(0.1)
            except Exception as error:  # noqa: BLE001
                errors.append(error)

        worker = threading.Thread(target=fake_bridge, daemon=True)
        worker.start()
        provider.start()
        deadline = time.monotonic() + 2
        while time.monotonic() < deadline and provider.snapshot()["provider_status"] != "AVAILABLE_TELEMETRY":
            time.sleep(0.01)
        self.assertEqual(provider.snapshot()["provider_status"], "AVAILABLE_TELEMETRY")
        provider.stop()
        snapshot = provider.snapshot()
        listener.close()
        worker.join(timeout=1)
        self.assertFalse(errors)
        self.assertEqual(snapshot["provider_status"], "DISCONNECTED")
        self.assertIsNone(snapshot["fields"])
        self.assertFalse(snapshot["available"])

    def test_disconnect_invalidates_cache_and_reconnect_establishes_new_session(self):
        listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        listener.bind(("127.0.0.1", 0))
        listener.listen(2)
        listener.settimeout(3)
        config = make_diagnostic_config(listener.getsockname()[1])
        provider = DiagnosticProviderClient(config)
        first_session_closed = threading.Event()
        allow_second_session = threading.Event()
        close_second_session = threading.Event()
        bridge_sessions = []
        errors = []

        def fake_bridge():
            try:
                for index in range(2):
                    connection, _ = listener.accept()
                    with connection:
                        decoder = FrameDecoder(config.max_frame_bytes)
                        hello = recv_message(connection, decoder, 2)
                        session = {
                            "provider_session_id": hello["provider_session_id"],
                            "session_challenge": hello["session_challenge"],
                        }
                        bridge_sessions.append(session)
                        welcome = welcome_message(config, session, watermark=index * 10)
                        state = state_message(config, session, sequence=index * 10 + 1)
                        connection.sendall(
                            encode_frame(welcome, config.max_frame_bytes)
                            + encode_frame(state, config.max_frame_bytes)
                        )
                        if index == 1 and not close_second_session.wait(2):
                            raise TimeoutError("test did not close second session")
                    if index == 0:
                        first_session_closed.set()
                        if not allow_second_session.wait(2):
                            raise TimeoutError("test did not release second session")
            except Exception as error:  # noqa: BLE001
                errors.append(error)

        worker = threading.Thread(target=fake_bridge, daemon=True)
        worker.start()
        provider.start()
        try:
            deadline = time.monotonic() + 2
            while time.monotonic() < deadline:
                if (
                    first_session_closed.is_set()
                    and provider.snapshot()["provider_status"] == "DISCONNECTED"
                ):
                    break
                time.sleep(0.01)
            disconnected = provider.snapshot()
            self.assertEqual(disconnected["provider_status"], "DISCONNECTED")
            self.assertIsNone(disconnected["fields"])
            self.assertIsNone(disconnected["provider_session_id"])

            allow_second_session.set()
            deadline = time.monotonic() + 3
            while time.monotonic() < deadline and provider.snapshot()["provider_status"] != "AVAILABLE_TELEMETRY":
                time.sleep(0.01)
            reconnected = provider.snapshot()
            self.assertEqual(reconnected["provider_status"], "AVAILABLE_TELEMETRY")
            self.assertEqual(len(bridge_sessions), 2)
            self.assertNotEqual(
                bridge_sessions[0]["provider_session_id"],
                bridge_sessions[1]["provider_session_id"],
            )
            self.assertNotEqual(
                bridge_sessions[0]["session_challenge"],
                bridge_sessions[1]["session_challenge"],
            )
            self.assertEqual(reconnected["provider_session_id"], bridge_sessions[1]["provider_session_id"])
        finally:
            allow_second_session.set()
            provider.stop()
            close_second_session.set()
            listener.close()
            worker.join(timeout=1)
        self.assertFalse(errors)


class DiagnosticEndpointTests(unittest.TestCase):
    def test_telemetry_endpoint_is_read_only_and_fails_closed_unconfigured(self):
        httpd = ThreadingHTTPServer(("127.0.0.1", 0), server.Handler)
        worker = threading.Thread(target=httpd.serve_forever, daemon=True)
        old_provider = server.DIAGNOSTIC_PROVIDER
        old_status = server.DIAGNOSTIC_CONFIGURATION_STATUS
        server.DIAGNOSTIC_PROVIDER = None
        server.DIAGNOSTIC_CONFIGURATION_STATUS = {
            "provider_status": "CONFIGURATION_MISSING",
            "reason_code": "CONFIGURATION_MISSING",
            "detail": "required settings missing",
            "available": False,
            "planning_ready": False,
            "execution_authorized": False,
        }
        worker.start()
        try:
            connection = http.client.HTTPConnection(*httpd.server_address, timeout=1)
            connection.request("GET", "/api/telemetry")
            response = connection.getresponse()
            payload = response.read()
            connection.close()
            self.assertEqual(response.status, 200)
            self.assertIn(b'"CONFIGURATION_MISSING"', payload)
            self.assertIn(b'"planning_ready": false', payload)
            self.assertIn(b'"execution_authorized": false', payload)
        finally:
            httpd.shutdown()
            httpd.server_close()
            worker.join(timeout=1)
            server.DIAGNOSTIC_PROVIDER = old_provider
            server.DIAGNOSTIC_CONFIGURATION_STATUS = old_status


if __name__ == "__main__":
    unittest.main()
