#!/usr/bin/env python3
"""Local-only metadata audit. Creation is not proof of Draw use or calibration."""
import argparse
import csv
import json
from pathlib import Path

PREFIX = "model2_d3d9_private_shader_"
LIMIT = 2048

def audit(path):
    ready = None
    records = {}
    failures = set()
    truncated = False
    previous = -1
    with Path(path).open(newline="", encoding="utf-8-sig") as stream:
        rows = csv.DictReader(stream)
        if not {"seq", "event", "a0", "a1", "a2", "a3"} <= set(rows.fieldnames or []):
            raise ValueError("missing capture fields")
        for row in rows:
            event = row["event"]
            if not event.startswith(PREFIX):
                continue
            seq = int(row["seq"])
            if seq <= previous:
                raise ValueError("out-of-order inventory")
            previous = seq
            ident, a, b, c = (int(row[f"a{i}"]) for i in range(4))
            if any(v < 0 or v >= 2**64 for v in (ident,a,b,c)):
                raise ValueError("invalid inventory argument")
            kind = event[len(PREFIX):]
            if kind == "inventory_ready":
                if ready is not None or ident not in (0,1) or a not in (0,1):
                    raise ValueError("invalid readiness")
                ready = [bool(ident),bool(a)]
                continue
            if kind == "inventory_truncated":
                truncated = True
                continue
            if kind == "inventory_read_failed":
                failures.add(ident)
                continue
            if not kind.startswith("created"):
                continue
            if not 1 <= ident <= LIMIT:
                raise ValueError("invalid shader identity")
            if kind == "created":
                if ident in records:
                    raise ValueError("duplicate creation")
                family,version = b>>32,b&0xffffffff
                if family not in (1,2) or not a or not 8 <= c <= 65536 or c%4:
                    raise ValueError("invalid creation")
                records[ident] = dict(caller_rva=a, family=family, version=version, bytes=c, opcodes={})
                continue
            if ident not in records or "complete" in records[ident]:
                raise ValueError("orphan or late metadata")
            rec = records[ident]
            if kind in ("created_digest_lo","created_digest_hi"):
                key = kind[-2:]
                if key in rec or (key=="lo" and c not in (0,1,2,3)) or (key=="hi" and c):
                    raise ValueError("invalid digest")
                rec[key] = [a,b]
                if key=="lo": rec["mode"] = c
            elif kind=="created_opcode":
                if a>=256 or not 0<b<=16384 or str(a) in rec["opcodes"] or c:
                    raise ValueError("invalid opcode histogram")
                rec["opcodes"][str(a)] = b
            elif kind=="created_complete":
                if b not in (0,1) or not c or "lo" not in rec or "hi" not in rec:
                    raise ValueError("invalid completion")
                if a!=sum(rec["opcodes"].values()) or (not b and (a or rec["mode"])):
                    raise ValueError("inconsistent instruction count")
                if (rec["family"]==1 and rec["mode"]==3) or (rec["family"]==2 and rec["mode"] in (1,2)):
                    raise ValueError("invalid shader family mode")
                rec["complete"]=True
                rec["token_inventory_valid"]=bool(b)
                rec["frame"]=c
                rec["sha256"]=b"".join(w.to_bytes(8,"little") for w in rec.pop("lo")+rec.pop("hi")).hex()
    complete=[v for k,v in records.items() if v.get("complete") and k not in failures]
    return dict(hooks=ready, truncated=truncated, read_failures=len(failures),
                incomplete_records=len(records)-len(complete),
                observed_creation_records=complete,
                unique_shader_count=len({v["sha256"] for v in complete}),
                capture_integrity_ok=ready==[True,True] and not truncated and not failures and len(complete)==len(records),
                scene_usage_proven=False, camera_calibration_proven=False)

if __name__ == "__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("csv")
    args=parser.parse_args()
    print(json.dumps(audit(args.csv),indent=2,sort_keys=True))
