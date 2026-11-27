import io
import os
import sys
import unicodedata

# Read-only static gate: reject emoji in shipped sources. CJK (4E00-9FFF) and
# FontAwesome PUA (E000-F8FF) are explicitly allowed.
ROOTS = ["src", "editor_avalonia", "engine/src/Editor", "engine/include/Engine"]
EXTENSIONS = {".cs", ".axaml", ".xaml", ".cpp", ".h", ".hpp", ".c", ".cc", ".json", ".resx"}
RANGES = [(0x1F000, 0x1FAFF), (0x2600, 0x27BF), (0x2B00, 0x2BFF), (0xFE0F, 0xFE0F), (0x200D, 0x200D)]

def is_emoji(cp):
    return any(lo <= cp <= hi for lo, hi in RANGES)

hits = []
for root in ROOTS:
    if not os.path.isdir(root):
        continue
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = [d for d in dirnames if d not in ("bin", "obj", ".git", ".cache")]
        for name in filenames:
            if os.path.splitext(name)[1].lower() not in EXTENSIONS:
                continue
            path = os.path.join(dirpath, name)
            try:
                text = io.open(path, encoding="utf-8", errors="replace", newline="").read()
            except OSError:
                continue
            for lineno, line in enumerate(text.splitlines(), 1):
                for col, ch in enumerate(line, 1):
                    cp = ord(ch)
                    if is_emoji(cp):
                        hits.append("%s:%s:%s U+%04X %s" % (
                            path.replace("\\", "/"), lineno, col, cp,
                            unicodedata.name(ch, "?")))

if hits:
    print("emoji gate: found %d emoji code point(s)" % len(hits))
    for hit in hits[:50]:
        print("  " + hit)
    sys.exit(1)

print("emoji gate: clean")
sys.exit(0)
