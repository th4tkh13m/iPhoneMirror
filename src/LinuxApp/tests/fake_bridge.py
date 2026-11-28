# SPDX-License-Identifier: GPL-3.0-only
"""Stand-in for the touch bridge: reports ready, then records what it is sent.

usage: fake_bridge.py <scenario> <record-file> [bridge arguments ignored]
"""
import json
import struct
import sys

scenario, record = sys.argv[1], sys.argv[2]


def emit(**event):
    print(json.dumps(event), flush=True)


emit(event="status", code="connecting_device")
if scenario == "developer_mode":
    emit(event="user_action_required", code="developer_mode_revealed")
    sys.exit(0)
if scenario == "crash":
    emit(event="error", code="boom")
    sys.exit(1)
emit(event="ready", protocol=2, gateOpen=True, generation=1)
with open(record, "a", encoding="utf-8") as output:
    output.write(json.dumps({"argv": sys.argv[3:]}) + "\n")
    output.flush()
    while True:
        header = sys.stdin.buffer.read(4)
        if len(header) < 4:
            break
        body = sys.stdin.buffer.read(struct.unpack("<I", header)[0])
        output.write(body.decode("utf-8") + "\n")
        output.flush()
        message = json.loads(body)
        if message.get("kind") == "hub_request":
            if scenario == "old_ios":
                emit(event="hub_result", requestId=message["requestId"],
                     success=False, code="COREDEVICE_MIRROR_UNSUPPORTED")
            else:
                emit(event="hub_result", requestId=message["requestId"],
                     success=True)
    output.write(json.dumps({"closed": True}) + "\n")
