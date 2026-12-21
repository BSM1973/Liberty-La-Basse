"""G4.9 AU packaging contract only; this does not launch a physical AU host."""
import pathlib
import plistlib
import sys

bundle = pathlib.Path(sys.argv[1])
with (bundle / "Contents" / "Info.plist").open("rb") as f:
    data = plistlib.load(f)
assert data["CFBundleIdentifier"] == "com.libertymusicsoftware.labasse", "unexpected AU bundle identifier"
exe = bundle / "Contents" / "MacOS" / data["CFBundleExecutable"]
assert exe.is_file() and exe.stat().st_size > 0, "missing AU executable"
components = data["AudioComponents"]
assert any(c.get("type") == "aumu" and c.get("subtype") == "LaBs"
           and c.get("manufacturer") == "Lbty" for c in components), "unexpected AU component registration"
print("G4.9 AU bundle registration metadata: PASS (not host validation)")
