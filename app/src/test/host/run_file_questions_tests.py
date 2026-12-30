# EmuCoreV project
# Copyright (C) 2026 EmuCoreV team

"""A file or folder of a game the system refuses to look at must not close the emulator: the parts of the core that walk through the folders
of a game ask about files with an error_code or through fs_utils, never with the form of boost::filesystem that throws."""

import re
import sys
from pathlib import Path

CORE = Path(__file__).resolve().parents[4] / "app/src/main/cpp/emucorev/ECV/ECV"
PARTS = ["io", "modules", "codec", "np", "patch", "cheat", "overlay", "renderer", "ngs", "ime", "camera", "audio", "http"]  # an installation catches what it meets
QUESTION = re.compile(r"\bfs::(exists|is_directory|is_regular_file|is_empty|file_size|last_write_time|directory_iterator|recursive_directory_iterator)\s*[({]")


def arguments(text: str, start: int) -> list[str]:
    """What stands between the bracket at start and its partner, cut at the commas outside other brackets."""
    depth, parts, piece = 0, [], ""
    for c in text[start:]:
        if c in "([{":
            depth += 1
            if depth == 1:
                continue
        elif c in ")]}":
            depth -= 1
            if not depth:
                break
        if c == "," and depth == 1:
            parts.append(piece)
            piece = ""
        else:
            piece += c
    return [p.strip() for p in parts + [piece] if p.strip()]


def throwing(text: str) -> list[tuple[int, str]]:
    text = re.sub(r"//[^\n]*", "", text)
    found = []
    for m in QUESTION.finditer(text):
        given = arguments(text, m.end() - 1)
        # with an error_code there are two; a status already asked for does not throw; the switches of debug builds lie in a folder of ours
        if len(given) == 1 and given[0] != "status" and not re.search(r'"(dbg|lab|ecv|vk|native-ui)-', given[0]) and given[0] != "directory":
            found.append((text.count("\n", 0, m.start()) + 1, m.group(0) + given[0]))
    return found


def main() -> int:
    assert throwing("if (fs::exists(path))") and throwing("fs::file_size(a / b(c, d))") and throwing("for (auto &e : fs::directory_iterator(p))")
    assert not throwing("fs::exists(path, error)") and not throwing("fs_utils::is_there(path)") and not throwing("// fs::exists(path)") and not throwing("fs::is_directory(status)")
    files = [f for part in PARTS for kind in ("*.cpp", "*.h") for f in (CORE / part).rglob(kind)]
    assert len(files) > 250, f"the core was not found: {len(files)} files"
    bad = [f"{f.relative_to(CORE)}:{line}: {what}" for f in files for line, what in throwing(f.read_text(encoding="utf-8", errors="replace"))]
    print(f"{len(files)} files, {len(bad)} questions that throw")
    print("\n".join(bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
