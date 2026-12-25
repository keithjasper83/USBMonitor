"""Check the native package, Start menu shortcut and system PATH authoring."""

import ctypes
from ctypes import wintypes
from pathlib import Path
import sys


def verify(path, arch):
    msi = ctypes.WinDLL("msi")
    uint = wintypes.UINT
    string = wintypes.LPCWSTR
    handle = ctypes.POINTER(uint)

    def call(name, argtypes, *args):
        fn = getattr(msi, name)
        fn.argtypes = argtypes
        return fn(*args)

    def checked(name, argtypes, *args):
        code = call(name, argtypes, *args)
        if code:
            raise RuntimeError(f"{name}: {code}")

    summary = uint()
    checked("MsiGetSummaryInformationW", [uint, string, uint, handle], 0, str(path), 0, ctypes.byref(summary))
    try:
        value_type = uint()
        number = ctypes.c_int()
        size = wintypes.DWORD(256)
        value = ctypes.create_unicode_buffer(256)
        args = [uint, uint, handle, ctypes.POINTER(ctypes.c_int), ctypes.c_void_p, wintypes.LPWSTR,
                ctypes.POINTER(wintypes.DWORD)]
        checked("MsiSummaryInfoGetPropertyW", args, summary, 7, ctypes.byref(value_type), ctypes.byref(number), None,
                value, ctypes.byref(size))
        assert value.value.split(";")[0].lower() == arch
        size.value = 256
        checked("MsiSummaryInfoGetPropertyW", args, summary, 14, ctypes.byref(value_type), ctypes.byref(number), None,
                value, ctypes.byref(size))
        assert number.value >= 500
    finally:
        checked("MsiCloseHandle", [uint], summary)

    database = uint()
    checked("MsiOpenDatabaseW", [string, string, handle], str(path), None, ctypes.byref(database))

    def rows(table, *columns):
        names = ",".join(chr(96) + col + chr(96) for col in columns)
        query = "SELECT " + names + " FROM " + chr(96) + table + chr(96)
        view = uint()
        checked("MsiDatabaseOpenViewW", [uint, string, handle], database, query, ctypes.byref(view))
        try:
            checked("MsiViewExecute", [uint, uint], view, 0)
            result = []
            while True:
                record = uint()
                status = call("MsiViewFetch", [uint, handle], view, ctypes.byref(record))
                if status == 259:
                    return result
                if status:
                    raise RuntimeError(f"MsiViewFetch: {status}")
                try:
                    fields = []
                    for index in range(1, len(columns) + 1):
                        size = wintypes.DWORD(1024)
                        field = ctypes.create_unicode_buffer(size.value)
                        checked("MsiRecordGetStringW", [uint, uint, wintypes.LPWSTR, ctypes.POINTER(wintypes.DWORD)],
                                record, index, field, ctypes.byref(size))
                        fields.append(field.value)
                    result.append(fields)
                finally:
                    checked("MsiCloseHandle", [uint], record)
        finally:
            checked("MsiCloseHandle", [uint], view)

    try:
        (name, value), = rows("Environment", "Name", "Value")
        assert name.endswith("PATH") and "*" in name and "-" in name, name
        assert value == "[~];[INSTALLFOLDER]", value
        properties = dict(rows("Property", "Property", "Value"))
        assert properties["ALLUSERS"] == "1"
        assert rows("Shortcut", "Name", "Arguments")[0][1] == "/GUI"
        components = rows("Component", "Attributes")
        assert components and all(int(attr) & 256 for (attr,) in components)
        files = rows("File", "FileName")
        assert any("msvcp140.dll" in name.lower() for name, in files)
        assert any("usb-monitor.exe" in name.lower() for name, in files)
        print(f"{arch}: {len(files)} files, machine-wide PATH append/removal, and Start menu shortcut.")
    finally:
        checked("MsiCloseHandle", [uint], database)


if __name__ == "__main__":
    verify(Path(sys.argv[1]).resolve(strict=True), sys.argv[2])
