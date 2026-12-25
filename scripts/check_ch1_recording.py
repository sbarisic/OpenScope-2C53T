#!/usr/bin/env python3
"""Read-only check of the raw CH1 recording and its JSON Lines index."""

import argparse
import json
from functools import lru_cache
from pathlib import Path


@lru_cache(maxsize=256)
def pattern(tag, source=1):
    if source == 5:
        return bytes((tag & 4) * 32 + 4 * min(n % 64, 63 - n % 64) + tag % 4 for n in range(512))
    if source == 4:
        return bytes((n >> 3) ^ tag for n in range(512))
    return bytes((n ^ tag ^ (n >> 8)) & 255 for n in range(512))


def check(path: Path, require_continuous=False):
    """Return statistics without loading a long capture into RAM."""
    offset = lost = gaps = 0
    run_offset = best_offset = best_count = best_first = 0
    position = header = end = None
    with path.with_suffix(".u8").open("rb") as raw, path.with_suffix(".jsonl").open(encoding="utf-8-sig") as index:
        for i, line in enumerate(index, 1):
            entry = json.loads(line)
            if not isinstance(entry, dict):
                raise ValueError(f"Line {i}: expected an index object")
            kind = entry["type"]
            if i == 1:
                d = entry.get("divisor", 50)
                protocol = entry.get("protocol", 1)
                if (kind != "session" or entry["format"] != "unsigned-8" or
                        type(protocol) is not int or protocol not in (1, 2) or
                        (protocol == 1 and d != 50) or
                        type(d) is not int or not 2 <= d <= 50 or
                        entry.get("clockHz", 12500000) != 12500000 or
                        entry["rate"] != 12500000 / d):
                    raise ValueError("Missing or unsupported stream header")
                header = entry
                position = entry.get('start')
                if (position is not None and (type(position) is not int or position < 0)) or type(entry["source"]) is not int:
                    raise ValueError("Invalid source or start position")
                continue
            if end is not None:
                raise ValueError(f"Line {i}: extra record after end")
            if kind == "end":
                end = entry
                if (type(end["next"]) is not int or type(end["queueDrops"]) is not int or
                        end["queueDrops"] < 0 or not isinstance(end["reason"], str) or position != end["next"]):
                    raise ValueError(f"Line {i}: wrong final position")
                continue
            first, count = entry["first"], entry["count"]
            if (type(first) is not int or type(count) is not int or count <= 0 or first < 0 or
                    (position is not None and first != position)):
                raise ValueError(f"Line {i}: unexpected source position or count")
            position = first + count
            if kind == "gap":
                lost += count
                gaps += 1
                run_offset = offset
                continue
            if kind != "data" or type(entry["offset"]) is not int or entry["offset"] != offset or count > 512:
                raise ValueError(f"Line {i}: bad data index")
            data = raw.read(count)
            if len(data) != count:
                raise ValueError(f"Line {i}: raw file truncated at byte {offset + len(data)}")
            if header["source"] in (1, 2, 4, 5, 6):
                block = first // 512
                tag = block & (7 if header["source"] == 5 else 255)
                expected = pattern(tag, header["source"])[:count]
                if data != expected:
                    raise ValueError(f"Line {i}: test pattern mismatch at block {block}")
            offset += count
            if offset - run_offset > best_count:
                best_count = offset - run_offset
                best_offset = run_offset
                best_first = position - best_count
        if not header or not end or not offset or raw.read(1):
            raise ValueError(f"Incomplete recording or unindexed tail. Verified {offset} sample bytes")
    interrupted = end["reason"].lower() in ("interrupted", "failed", "write failed")
    if require_continuous and (lost or end["queueDrops"] or interrupted):
        raise ValueError(f"Recording interrupted or incomplete, {lost} missing samples")
    return dict(samples=offset, missing=lost, gaps=gaps, duration_s=(offset+lost)/header["rate"],
                source=header["source"], close_reason=end["reason"], interrupted=interrupted,
                queue_drops=end["queueDrops"], rate=header["rate"], divisor=d,
                longest=dict(first=best_first, offset=best_offset, count=best_count,
                             duration_s=best_count/header["rate"]))


def check_analog(path: Path, longest=False):
    """Validate a recording before analyzing one contiguous run of ADC data."""
    meta = check(path, require_continuous=not longest)
    if meta['source'] != 0:
        raise ValueError("select an analog CH1 recording")
    if meta["interrupted"] or meta["queue_drops"] > meta["missing"]:
        raise ValueError("interrupted recording or unindexed queue losses")
    return meta


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path, help="Either member of a .u8 and .jsonl pair")
    parser.add_argument("--continuous", action="store_true", help="Reject interrupted or lossy captures")
    args = parser.parse_args()
    try:
        print(json.dumps(check(args.path, args.continuous), indent=2))
    except (OSError, ValueError, KeyError, TypeError) as error:
        parser.exit(1, f"FAIL: {error}\n")
