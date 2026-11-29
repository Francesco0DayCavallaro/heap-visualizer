#!/usr/bin/env python3
"""Validation script for heap-visualizer test suite - reads JSON from stdin"""

import json
import sys
import os

TEST_SPECS = {
    "basic_arena": {
        "expected": {
            "fastbin_0x20": 7,    # tcache entries
            "fastbin_0x40": 1,
            "unsorted": 1,
            "smallbin_256": 1,
            "smallbin_1024": 1,
            "largebin_2048": 1,
            "largebin_4096": 1,
        },
    },
    "thread_arenas": {
        "expected": {
            "arena_count": 5,  # 1 main + 4 threads
        },
    },
    "mmap_regions": {
        "expected": {
            "mmap_count": 3,
        },
    },
}

def validate_basic_arena(data):
    """Validate basic arena test output"""
    errors = []

    # Check fastbins
    fastbins = data.get("fastbins", {})
    if fastbins.get("0x20", 0) != 7:
        errors.append(f"fastbin 0x20: expected 7, got {fastbins.get('0x20', 0)}")
    if fastbins.get("0x40", 0) != 1:
        errors.append(f"fastbin 0x40: expected 1, got {fastbins.get('0x40', 0)}")

    # Check unsorted
    if data.get("unsorted_count", 0) != 1:
        errors.append(f"unsorted: expected 1, got {data.get('unsorted_count', 0)}")

    # Check smallbins
    smallbins = data.get("smallbins", {})
    if smallbins.get("256", 0) != 1:
        errors.append(f"smallbin 256: expected 1, got {smallbins.get('256', 0)}")
    if smallbins.get("1024", 0) != 1:
        errors.append(f"smallbin 1024: expected 1, got {smallbins.get('1024', 0)}")

    # Check largebins
    largebins = data.get("largebins", {})
    if largebins.get("2048", 0) != 1:
        errors.append(f"largebin 2048: expected 1, got {largebins.get('2048', 0)}")
    if largebins.get("4096", 0) != 1:
        errors.append(f"largebin 4096: expected 1, got {largebins.get('4096', 0)}")

    return errors

def validate_thread_arenas(data):
    errors = []
    if data.get("arena_count", 0) != 5:
        errors.append(f"arena_count: expected 5, got {data.get('arena_count', 0)}")
    return errors

def validate_mmap_regions(data):
    errors = []
    if data.get("mmap_count", 0) != 3:
        errors.append(f"mmap_count: expected 3, got {data.get('mmap_count', 0)}")
    return errors

VALIDATORS = {
    "basic_arena": validate_basic_arena,
    "thread_arenas": validate_thread_arenas,
    "mmap_regions": validate_mmap_regions,
}

def main():
    if len(sys.argv) < 2:
        print("Usage: validate.py <test_name> < input.json", file=sys.stderr)
        return 1

    test_name = sys.argv[1]
    if test_name not in TEST_SPECS:
        print(f"Unknown test: {test_name}", file=sys.stderr)
        return 1

    # Read JSON from stdin
    try:
        data = json.load(sys.stdin)
    except json.JSONDecodeError as e:
        print(f"FAIL: Invalid JSON input: {e}", file=sys.stderr)
        return 1

    validator = VALIDATORS.get(test_name)
    if not validator:
        print(f"No validator for {test_name}", file=sys.stderr)
        return 1

    errors = validator(data)
    if errors:
        print("FAIL:")
        for e in errors:
            print(f"  - {e}")
        return 1

    print("PASS")
    return 0

if __name__ == "__main__":
    sys.exit(main())