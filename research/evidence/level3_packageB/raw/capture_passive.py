from pymavlink import mavutil
import collections
import json
import time

capture_path = "/workspaces/FYP/research/evidence/level3_packageB/raw/passive_mavlink.jsonl"
counts = collections.Counter()
identities = collections.Counter()
intervals = collections.defaultdict(list)
last_receive = {}
duplicates = collections.Counter()
last_payload = {}
start_wall = time.time()
start_mono = time.monotonic()
connection = mavutil.mavlink_connection("tcp:127.0.0.1:5760", autoreconnect=True, timeout=1)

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
        payload = json_safe(message.to_dict())
        payload_key = json.dumps(payload, sort_keys=True)
        counts[message_type] += 1
        identities[(source_system, source_component, message_type)] += 1
        if message_type in last_receive:
            intervals[message_type].append(receive_mono - last_receive[message_type])
        last_receive[message_type] = receive_mono
        if last_payload.get(message_type) == payload_key:
            duplicates[message_type] += 1
        last_payload[message_type] = payload_key
        record = {
            "receive_epoch_s": receive_epoch,
            "receive_monotonic_s": receive_mono - start_mono,
            "message_type": message_type,
            "source_system": source_system,
            "source_component": source_component,
            "fields": payload,
        }
        output.write(json.dumps(record, sort_keys=True) + "\n")
        output.flush()

metrics = {
    "capture_wall_seconds": time.time() - start_wall,
    "capture_monotonic_seconds": time.monotonic() - start_mono,
    "message_counts": dict(counts),
    "identities": {str(key): value for key, value in identities.items()},
    "inter_arrival_seconds": {
        name: {
            "count": len(values),
            "mean": sum(values) / len(values) if values else None,
            "min": min(values) if values else None,
            "max": max(values) if values else None,
            "frequency_hz": 1.0 / (sum(values) / len(values)) if values and sum(values) else None,
        }
        for name, values in intervals.items()
    },
    "consecutive_duplicate_payload_counts": dict(duplicates),
    "unrecognized_or_rejected": "Not observable through pymavlink recv_match; parser discards invalid/unrecognized frames",
}
with open("/workspaces/FYP/research/evidence/level3_packageB/telemetry_metrics.json", "w", encoding="utf-8") as output:
    json.dump(metrics, output, indent=2, sort_keys=True)
