# EmuCoreV project
# Copyright (C) 2026 EmuCoreV team

"""Every way a game may open or continue the save window of the system has its place in the core. The window "could not save" had one only when
it came into an open dialog: a game that opened its dialog with it (Uncharted) got a black window without a button and waited for ever."""

import re
import sys
from pathlib import Path

CORE = Path(__file__).resolve().parents[4] / "app/src/main/cpp/emucorev/ECV/ECV"


def body(text: str, name: str) -> str:
    """The function EXPORT(int, name, ...) from its first bracket to the partner."""
    start = text.index("{", text.index(f"EXPORT(int, {name},"))
    depth = 0
    for i in range(start, len(text)):
        depth += {"{": 1, "}": -1}.get(text[i], 0)
        if not depth:
            return text[start:i]
    raise ValueError(name)


def missing(source: str, modes: list[str], name: str) -> list[str]:
    part = body(source, name)
    return [m for m in modes if not re.search(rf"\bcase {m}\b", part)]


def main() -> int:
    types = (CORE / "dialog/include/dialog/types.h").read_text(encoding="utf-8")
    source = (CORE / "modules/SceCommonDialog/SceCommonDialog.cpp").read_text(encoding="utf-8")
    modes = re.findall(r"^\s*(SCE_SAVEDATA_DIALOG_MODE_\w+) = [1-9]", types, re.M)
    assert len(modes) == 6, modes
    # the check itself: it has to see a mode that is not there
    assert missing("EXPORT(int, f, int a) {\n case A: { }\n} case B:", ["A", "B"], "f") == ["B"]
    bad = {name: gone for name in ("sceSaveDataDialogInit", "sceSaveDataDialogContinue") if (gone := missing(source, modes, name))}
    for name, gone in bad.items():
        print(f"{name} does not know {', '.join(gone)}")
    print("dialog modes:", "BAD" if bad else "good")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
