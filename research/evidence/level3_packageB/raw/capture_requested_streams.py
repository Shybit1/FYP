from pymavlink import mavutil
import collections
import json
import time

base = "/workspaces/FYP/research/evidence/level3_packageB/raw"
capture_path = base + "/passive_requested_mavlink.jsonl"
counts = collections.Counter()
identities = collections.Counter()
intervals = collections.defaultdict(list)
last_receive = {}
start_wall = time.time()
start_mono = time.monotonic()
connection = mavutil.mavlink_connection("tcp:127.0.0.1:5760", autoreconnect=True, timeout=1)
stream_requested = False


def json_safe(value):
    if isinstance(value, (bytes, bytearray)):
        return value.hex()
    if isinstance(value, dict):
        return {str(key): json_safe(item) for key, item in value.items()}
    if isinstance(value, (list, tuple)):
        return [json_safe(item) for item in value]
    return value

with open(capture_path, "w", encoding="utf-8") as output:
    while time.monotonic() - start_mono < 65:
        receive_epoch = time.time()
        receive_mono = time.monotonic()
        message = connection.recv_match(blocking=True, timeout=1)
        if message is None:
            continue
        message_type = message.get_type()
        source_system = message.get_srcSystem()
        source_component = message.get_srcComponent()
        counts[message_type] += 1
        identities[(source_system, source_component, message_type)] += 1
        if message_type in last_receive:
            intervals[message_type].append(receive_mono - last_receive[message_type])
        last_receive[message_type] = receive_mono
        record = {
            "receive_epoch_s": receive_epoch,
            "receive_monotonic_s": receive_mono - start_mono,
            "message_type": message_type,
            "source_system": source_system,
            "source_component": source_component,
            "fields": json_safe(message.to_dict()),
        }
        output.write(json.dumps(record, sort_keys=True) + "\n")
        output.flush()
        if message_type == "HEARTBEAT" and not stream_requested:
            connection.mav.request_data_stream_send(
                source_system, source_component, 0, 10, 1
            )
            stream_requested = True

metrics = {
    "capture_wall_seconds": time.time() - start_wall,
    "capture_monotonic_seconds": time.monotonic() - start_mono,
    "stream_request": {"data_stream": "ALL", "interval_us": 200000, "start": stream_requested},
    "message_counts": dict(counts),
    "identities": {str(key): value for key, value in identities.items()},
    "inter_arrival_seconds": {
        name: {
            "count": len(values),
            "mean": sum(values) / len(values) if values else None,
            "min": min(values) if values else None,
            "max": max(values) if values else None,
            "frequency_hz": len(values) / sum(values) if values and sum(values) else None,
        }
        for name, values in intervals.items()
    },
}
with open("/workspaces/FYP/research/evidence/level3_packageB/runtime_metrics.json", "w", encoding="utf-8") as output:
    json.dump(metrics, output, indent=2, sort_keys=True)
with open("/workspaces/FYP/research/evidence/level3_packageB/telemetry_metrics_requested.json", "w", encoding="utf-8") as output:
    json.dump(metrics, output, indent=2, sort_keys=True)
