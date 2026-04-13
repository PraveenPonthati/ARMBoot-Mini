#!/usr/bin/env python3
"""
sign_image.py — Bootloader firmware signing tool
=================================================

Takes a raw ARM binary (.bin), wraps it in a signed image header, and
appends an HMAC-SHA256 authentication tag.  The output is ready to be
flashed at the application base address (default: 0x08010000).

Signed image layout:
    Offset  Size  Field
    ------  ----  -----
    0       4     Magic = 0xB007AB1E  (big-endian)
    4       4     Version             (big-endian u32)
    8       4     Image length        (big-endian u32, bytes of raw binary)
    12      4     CRC-32 of raw binary (big-endian u32)
    16      N     Raw binary image
    16+N    32    HMAC-SHA256(key, header || raw binary)

The CRC-32 uses the IEEE 802.3 polynomial (same as binutils/zlib).
The HMAC key must match BL_HMAC_KEY in bootloader/src/bootloader.c.

Usage:
    python3 sign_image.py --input hello_app.bin --output hello_app_signed.bin
    python3 sign_image.py --input app.bin --output signed.bin --version 2 --key mykey.bin

Options:
    --input   PATH     Raw input binary (required)
    --output  PATH     Signed output binary (required)
    --version INT      Firmware version number (default: 1)
    --key     PATH     32-byte raw key file (default: use built-in test key)
    --verify           Verify an existing signed image without re-signing
    --verbose          Print detailed info

Only stdlib modules: hashlib, hmac, struct, argparse, sys, os, pathlib.
"""

import argparse
import hashlib
import hmac as hmac_lib
import struct
import sys
import os
from pathlib import Path

# ─────────────────────────────────────────────────────────────────────────────
# Constants (must match bootloader.h / bootloader.c)
# ─────────────────────────────────────────────────────────────────────────────
MAGIC          = 0xB007AB1E
HEADER_FMT     = "<IIII"          # little-endian: magic, version, length, crc32 (ARM native)
HEADER_SIZE    = struct.calcsize(HEADER_FMT)   # = 16 bytes
HMAC_TAG_SIZE  = 32               # SHA-256 output length
MAX_IMAGE_SIZE = 960 * 1024       # 960KB maximum app image

# Default HMAC key — MUST match BL_HMAC_KEY in bootloader.c
DEFAULT_KEY = bytes([
    0xDE, 0xAD, 0xBE, 0xEF, 0xCA, 0xFE, 0xBA, 0xBE,
    0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF,
    0xFE, 0xDC, 0xBA, 0x98, 0x76, 0x54, 0x32, 0x10,
    0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88,
])

# ─────────────────────────────────────────────────────────────────────────────
# CRC-32 (IEEE 802.3 polynomial, same as zlib.crc32)
# Implemented manually to avoid importing zlib.
# ─────────────────────────────────────────────────────────────────────────────
_CRC32_TABLE = None

def _build_crc32_table():
    global _CRC32_TABLE
    if _CRC32_TABLE is not None:
        return
    table = []
    for i in range(256):
        crc = i
        for _ in range(8):
            if crc & 1:
                crc = (crc >> 1) ^ 0xEDB88320
            else:
                crc >>= 1
        table.append(crc)
    _CRC32_TABLE = table

def crc32(data: bytes) -> int:
    """Compute CRC-32 (IEEE 802.3) of data. Returns u32."""
    _build_crc32_table()
    crc = 0xFFFFFFFF
    for byte in data:
        crc = _CRC32_TABLE[(crc ^ byte) & 0xFF] ^ (crc >> 8)
    return (crc ^ 0xFFFFFFFF) & 0xFFFFFFFF

# ─────────────────────────────────────────────────────────────────────────────
# HMAC-SHA256
# ─────────────────────────────────────────────────────────────────────────────
def hmac_sha256(key: bytes, data: bytes) -> bytes:
    """Compute HMAC-SHA256(key, data). Returns 32-byte digest."""
    return hmac_lib.new(key, data, hashlib.sha256).digest()

# ─────────────────────────────────────────────────────────────────────────────
# Sign
# ─────────────────────────────────────────────────────────────────────────────
def sign_image(raw_binary: bytes, version: int, key: bytes,
               verbose: bool = False) -> bytes:
    """
    Build a signed image from raw_binary.

    Returns the complete signed image bytes:
        header (16) + raw_binary (N) + hmac_tag (32)
    """
    img_len = len(raw_binary)

    if img_len == 0:
        raise ValueError("Input binary is empty")
    if img_len > MAX_IMAGE_SIZE:
        raise ValueError(
            f"Image too large: {img_len} bytes (max {MAX_IMAGE_SIZE})"
        )
    if len(key) != 32:
        raise ValueError(f"HMAC key must be exactly 32 bytes, got {len(key)}")

    # Compute CRC-32 over raw binary
    img_crc = crc32(raw_binary)

    # Build header
    header = struct.pack(HEADER_FMT, MAGIC, version, img_len, img_crc)
    assert len(header) == HEADER_SIZE

    # Compute HMAC-SHA256 over header + raw binary
    hmac_input = header + raw_binary
    tag = hmac_sha256(key, hmac_input)
    assert len(tag) == HMAC_TAG_SIZE

    signed = header + raw_binary + tag

    if verbose:
        print(f"  Magic:      0x{MAGIC:08X}")
        print(f"  Version:    {version}")
        print(f"  Length:     {img_len} bytes (0x{img_len:X})")
        print(f"  CRC-32:     0x{img_crc:08X}")
        print(f"  HMAC-SHA256: {tag.hex()}")
        print(f"  Total size: {len(signed)} bytes")

    return signed

# ─────────────────────────────────────────────────────────────────────────────
# Verify
# ─────────────────────────────────────────────────────────────────────────────
def verify_image(signed_data: bytes, key: bytes,
                 verbose: bool = False) -> bool:
    """
    Verify a signed image.

    Returns True if authentic, False if tampered / corrupt.
    """
    if len(signed_data) < HEADER_SIZE + HMAC_TAG_SIZE:
        print("ERROR: Image too small to contain header and tag")
        return False

    # Parse header
    magic, version, img_len, stored_crc = struct.unpack_from(HEADER_FMT, signed_data, 0)

    if magic != MAGIC:
        print(f"ERROR: Bad magic: 0x{magic:08X}, expected 0x{MAGIC:08X}")
        return False

    if verbose:
        print(f"  Magic:   0x{magic:08X} OK")
        print(f"  Version: {version}")
        print(f"  Length:  {img_len} bytes")

    expected_total = HEADER_SIZE + img_len + HMAC_TAG_SIZE
    if len(signed_data) < expected_total:
        print(f"ERROR: Truncated image. Expected {expected_total} bytes, "
              f"got {len(signed_data)}")
        return False

    raw_binary = signed_data[HEADER_SIZE : HEADER_SIZE + img_len]
    stored_tag = signed_data[HEADER_SIZE + img_len : HEADER_SIZE + img_len + HMAC_TAG_SIZE]

    # Verify CRC-32
    computed_crc = crc32(raw_binary)
    if computed_crc != stored_crc:
        print(f"ERROR: CRC-32 mismatch: computed 0x{computed_crc:08X}, "
              f"stored 0x{stored_crc:08X}")
        return False
    if verbose:
        print(f"  CRC-32:  0x{computed_crc:08X} OK")

    # Verify HMAC
    header = signed_data[:HEADER_SIZE]
    hmac_input = header + raw_binary
    computed_tag = hmac_sha256(key, hmac_input)

    # Constant-time comparison via hmac.compare_digest
    if not hmac_lib.compare_digest(computed_tag, stored_tag):
        print("ERROR: HMAC-SHA256 mismatch — image may be tampered!")
        print(f"  Computed: {computed_tag.hex()}")
        print(f"  Stored:   {stored_tag.hex()}")
        return False

    if verbose:
        print(f"  HMAC:    {computed_tag.hex()} OK")

    return True

# ─────────────────────────────────────────────────────────────────────────────
# CLI
# ─────────────────────────────────────────────────────────────────────────────
def main():
    parser = argparse.ArgumentParser(
        description="Sign an ARM firmware binary with HMAC-SHA256",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=__doc__
    )
    parser.add_argument("--input",   "-i", required=True,
                        help="Input raw binary (.bin)")
    parser.add_argument("--output",  "-o", required=False, default=None,
                        help="Output signed binary (required when signing)")
    parser.add_argument("--version", "-v", type=int, default=1,
                        help="Firmware version (default: 1)")
    parser.add_argument("--key",     "-k", default=None,
                        help="32-byte raw key file (default: built-in test key)")
    parser.add_argument("--verify",  action="store_true",
                        help="Verify an existing signed image (--input is the signed file)")
    parser.add_argument("--verbose", action="store_true",
                        help="Print detailed signing information")

    args = parser.parse_args()

    # Load key
    if args.key:
        key_path = Path(args.key)
        if not key_path.exists():
            print(f"ERROR: Key file not found: {args.key}", file=sys.stderr)
            sys.exit(1)
        key = key_path.read_bytes()
        if len(key) != 32:
            print(f"ERROR: Key must be 32 bytes, got {len(key)}", file=sys.stderr)
            sys.exit(1)
        if args.verbose:
            print(f"Using key from: {args.key}")
    else:
        key = DEFAULT_KEY
        if args.verbose:
            print("Using built-in test key")

    # Load input
    in_path = Path(args.input)
    if not in_path.exists():
        print(f"ERROR: Input file not found: {args.input}", file=sys.stderr)
        sys.exit(1)

    input_data = in_path.read_bytes()

    if args.verify:
        # Verify mode
        print(f"Verifying: {args.input}")
        ok = verify_image(input_data, key, verbose=args.verbose)
        if ok:
            print("VERIFICATION PASSED — image is authentic")
            sys.exit(0)
        else:
            print("VERIFICATION FAILED")
            sys.exit(1)
    else:
        # Sign mode
        if args.output is None:
            print("ERROR: --output is required when signing", file=sys.stderr)
            sys.exit(1)
        print(f"Signing:  {args.input} ({len(input_data)} bytes)")

        try:
            signed = sign_image(input_data, args.version, key, verbose=args.verbose)
        except ValueError as e:
            print(f"ERROR: {e}", file=sys.stderr)
            sys.exit(1)

        out_path = Path(args.output)
        out_path.write_bytes(signed)

        print(f"Output:   {args.output} ({len(signed)} bytes)")
        print("Done.")

        # Immediately verify the output we just wrote
        if args.verbose:
            print("\nSelf-verification:")
            ok = verify_image(signed, key, verbose=True)
            if not ok:
                print("ERROR: Self-verification failed!", file=sys.stderr)
                sys.exit(1)
            print("Self-verification PASSED")


if __name__ == "__main__":
    main()
