#!/usr/bin/env python3
"""Turn the seed/ folder into a C array the firmware writes on a blank drive."""
import pathlib
import sys

seed = pathlib.Path(sys.argv[1])
out = pathlib.Path(sys.argv[2])
files = sorted(
    p for p in seed.iterdir() if p.is_file() and p.suffix.lower() in {".txt", ".bmp"}
)
version = (seed.parent / "VERSION").read_text().strip() + "\n"
lines = [
    "#include <stdint.h>\n",
    "typedef struct { const char *name; const uint8_t *data; unsigned len; } SeedFile;\n",
]
for i, path in enumerate(files):
    data = path.read_bytes()
    lines.append("static const uint8_t seed_%d[] = {\n" % i)
    for j in range(0, len(data), 12):
        chunk = data[j : j + 12]
        lines.append("  " + ",".join(str(b) for b in chunk) + ",\n")
    lines.append("};\n")
ver = len(files)
lines.append("static const uint8_t seed_version[] = {\n")
raw = version.encode()
for j in range(0, len(raw), 12):
    chunk = raw[j : j + 12]
    lines.append("  " + ",".join(str(b) for b in chunk) + ",\n")
lines.append("};\n")
lines.append("const SeedFile g_seed_files[] = {\n")
for i, path in enumerate(files):
    lines.append('  {"%s", seed_%d, sizeof seed_%d},\n' % (path.name, i, i))
lines.append('  {"version.txt", seed_version, sizeof seed_version},\n')
lines.append("};\nconst unsigned g_seed_count = %d;\n" % (ver + 1))
out.parent.mkdir(parents=True, exist_ok=True)
out.write_text("".join(lines))
