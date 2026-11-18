"""Read a selected Growtopia process's code/constant sections for offline analysis.

Uses ordinary Windows read permissions. Never changes page protection or target
memory. The output is a derived analysis image, not a runnable replacement EXE.
"""
import argparse
import ctypes as c
from ctypes import wintypes as w
import hashlib
import json
from pathlib import Path
import struct
from datetime import datetime, timezone


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("pid", type=int)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--include-globals", action="store_true", help="Also retain module global data; never captures the heap.")
    args = parser.parse_args()
    if args.output.exists() or args.output.with_suffix(".provenance.json").exists():
        raise RuntimeError("Choose a new output path; snapshots are immutable.")
    kernel = c.WinDLL("kernel32", use_last_error=True)
    kernel.OpenProcess.argtypes = [w.DWORD, w.BOOL, w.DWORD]
    kernel.OpenProcess.restype = w.HANDLE
    kernel.CloseHandle.argtypes = [w.HANDLE]
    kernel.QueryFullProcessImageNameW.argtypes = [w.HANDLE, w.DWORD, w.LPWSTR, c.POINTER(w.DWORD)]
    kernel.ReadProcessMemory.argtypes = [w.HANDLE, c.c_void_p, c.c_void_p, c.c_size_t, c.POINTER(c.c_size_t)]
    kernel.CreateToolhelp32Snapshot.argtypes = [w.DWORD, w.DWORD]
    kernel.CreateToolhelp32Snapshot.restype = w.HANDLE
    class Module(c.Structure):
        _fields_ = [("size", w.DWORD), ("module_id", w.DWORD), ("pid", w.DWORD),
                    ("global_count", w.DWORD), ("process_count", w.DWORD),
                    ("base", c.c_void_p), ("base_size", w.DWORD), ("module", w.HMODULE),
                    ("name", w.WCHAR * 256), ("path", w.WCHAR * 260)]
    kernel.Module32FirstW.argtypes = [w.HANDLE, c.POINTER(Module)]
    process = kernel.OpenProcess(0x0010 | 0x1000, False, args.pid)
    if not process:
        raise c.WinError(c.get_last_error())
    try:
        name = c.create_unicode_buffer(32768)
        count = w.DWORD(len(name))
        if not kernel.QueryFullProcessImageNameW(process, 0, name, c.byref(count)):
            raise c.WinError(c.get_last_error())
        if Path(name.value).resolve() != args.source.resolve() or args.source.name.lower() != "growtopia.exe":
            raise RuntimeError("The selected PID does not match the selected Growtopia executable.")
        snapshot = kernel.CreateToolhelp32Snapshot(0x08 | 0x10, args.pid)
        if snapshot == c.c_void_p(-1).value:
            raise c.WinError(c.get_last_error())
        try:
            module = Module()
            module.size = c.sizeof(module)
            if not kernel.Module32FirstW(snapshot, c.byref(module)):
                raise c.WinError(c.get_last_error())
            base = module.base
        finally:
            kernel.CloseHandle(snapshot)
        def read(address, size):
            buffer = c.create_string_buffer(size)
            received = c.c_size_t()
            if not kernel.ReadProcessMemory(process, address, buffer, size, c.byref(received)) or received.value != size:
                raise RuntimeError(f"Incomplete read at {address:#x}, {received.value}/{size} bytes; no snapshot written.")
            return buffer.raw
        source = args.source.read_bytes()
        nt = struct.unpack_from("<I", source, 0x3c)[0]
        optional = nt + 24
        if source[:2] != b"MZ" or source[nt:nt+4] != b"PE\0\0" or struct.unpack_from("<H", source, optional)[0] != 0x20b:
            raise RuntimeError("Expected a PE32+ source.")
        section_count = struct.unpack_from("<H", source, nt + 6)[0]
        section_table = optional + struct.unpack_from("<H", source, nt + 20)[0]
        header_size = struct.unpack_from("<I", source, optional + 60)[0]
        result = bytearray(source[:header_size])
        chosen = []
        for index in range(section_count):
            offset = section_table + index * 40
            header = bytearray(source[offset:offset+40])
            section_name = header[:8].rstrip(b"\0").decode("ascii")
            if section_name not in (".text", ".rdata", ".pdata", ".xps0") and not (args.include_globals and section_name == ".data"):
                continue
            virtual_size, rva = struct.unpack_from("<II", header, 8)
            if not virtual_size or virtual_size > 64 * 1024 * 1024 or rva + virtual_size > module.base_size:
                raise RuntimeError("Invalid section range.")
            data = read(base + rva, virtual_size)
            if section_name == ".text" and not any(data):
                raise RuntimeError("Code is not loaded yet; retry after the game reaches its menu.")
            raw_offset = (len(result) + 511) & ~511
            raw_size = (len(data) + 511) & ~511
            result.extend(b"\0" * (raw_offset + raw_size - len(result)))
            result[raw_offset:raw_offset+len(data)] = data
            struct.pack_into("<II", header, 16, raw_size, raw_offset)
            chosen.append({"name": section_name, "rva": rva, "runtime_address": base+rva,
                           "bytes": len(data), "file_offset": raw_offset,
                           "sha256": hashlib.sha256(data).hexdigest(), "header": header})
        if not {".text", ".rdata", ".pdata"}.issubset({row['name'] for row in chosen}):
            raise RuntimeError("Required sections were not found.")
        struct.pack_into("<H", result, nt+6, len(chosen))
        struct.pack_into("<Q", result, optional+24, base)
        struct.pack_into("<I", result, optional+16, 0)  # original packed entry is intentionally excluded
        struct.pack_into("<I", result, optional+64, 0)  # no signed/checksummed identity is asserted
        directories = struct.unpack_from("<I", result, optional+108)[0]
        for index in range(directories):
            if index != 3:  # retain the captured exception table only
                struct.pack_into("<II", result, optional+112+index*8, 0, 0)
        result[section_table:section_table+section_count*40] = b"\0" * (section_count*40)
        for index, section in enumerate(chosen):
            result[section_table+index*40:section_table+(index+1)*40] = section.pop("header")
        provenance = {"kind": "derived-runtime-code-analysis-image", "pid": args.pid,
            "captured_utc": datetime.now(timezone.utc).isoformat(), "source": str(args.source),
            "source_sha256": hashlib.sha256(source).hexdigest(), "runtime_base": base,
            "sha256": hashlib.sha256(result).hexdigest(), "sections": chosen,
            "limitations": ["Read sequentially while process runs; not an atomic process snapshot.",
                "Code, constants, unwind data, and optional module globals are captured. No heap is captured.",
                "File layout and image base are reconstructed for analysis; not a runnable original.",
                "No disk patching, memory writes, protection changes, or access-control bypass."]}
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_bytes(result)
        args.output.with_suffix(".provenance.json").write_text(json.dumps(provenance, indent=2), encoding="utf-8")
        print(json.dumps(provenance, indent=2))
    finally:
        kernel.CloseHandle(process)


if __name__ == "__main__":
    main()
