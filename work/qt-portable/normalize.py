# SPDX-License-Identifier: MIT
"""Normalize absolute GCC header diagnostics in our unsigned, stripped QtCore build."""
from pathlib import Path
import re
import struct
import pefile


def normalize(dll: Path, sdk: Path):
    data = bytearray(dll.read_bytes())
    with pefile.PE(data=bytes(data), fast_load=True) as pe:
        if pe.OPTIONAL_HEADER.DATA_DIRECTORY[4].Size:
            raise ValueError("Expected our unsigned build")
        section, = (s for s in pe.sections if s.Name.rstrip(b"\0") == b".rdata")
        start = section.PointerToRawData
        end = start + section.SizeOfRawData
        checksum = pe.OPTIONAL_HEADER.get_field_absolute_offset("CheckSum")
    # Maintain all section offsets, string lengths and any shared string tails.
    prefix = sdk.resolve().as_posix().encode()
    replacement = b"/sdk".ljust(len(prefix), b"_")
    head = re.compile(rb"(?i)" + re.escape(prefix) + rb"(?=/include/(?:c\+\+|winrt)/)")
    data[start:end], count = head.subn(replacement, bytes(data[start:end]))
    if prefix.lower() in data.lower():
        raise ValueError("Unexpected SDK path in release image")
    if count:
        with pefile.PE(data=bytes(data), fast_load=True) as pe:
            struct.pack_into("<I", data, checksum, pe.generate_checksum())
        dll.write_bytes(data)
    print(f"Normalized {count} compiler header paths")
