#!/usr/bin/env python3
# EmuCoreV project
# Copyright (C) 2026 EmuCoreV team
"""An installed title is decrypted where it lies (1 Jan 2027: a second copy on the disk made PKGj refuse a 3 GB game).

The file functions of psvpfsparser with source root == destination root: nothing may be cut off, copied over itself
or created; with two different roots they still make a new tree. The whole decryption is compared old against new on
real games with tools/oracles/install.
"""
from pathlib import Path
import os
import shutil
import subprocess

root = Path(__file__).resolve().parents[4]
src = root / "app/src/main/cpp/emucorev/ECV/external/psvpfstools/psvpfsparser"
out = root / "app/build/pfs-in-place-probe"
out.mkdir(parents=True, exist_ok=True)
probe = out / "probe.cpp"
probe.write_text(r"""
#include "Utils.h"
#include <iostream>
#include <iterator>
#include <string>
namespace fs = std::filesystem;
static int checks = 0, failures = 0;
static void expect(bool ok, const char *name) { ++checks; if (!ok) { ++failures; std::cerr << "FAIL " << name << "\n"; } }
static std::string read(const fs::path &p) { std::ifstream in(p, std::ios::binary); return { std::istreambuf_iterator<char>(in), {} }; }
int main(int, char **argv) {
    const fs::path base = fs::path(argv[1]) / "tree"; fs::remove_all(base);
    const fs::path title = base / "title", other = base / "other", file = title / "data" / "a.bin";
    fs::create_directories(file.parent_path());
    const std::string sealed = "SEALED--SEALED--SEALED--";
    { std::ofstream(file, std::ios::binary) << sealed; }
    sce_junction j(fs::path("data/a.bin")); j.link_to_real(sce_junction(file));
    expect(j.get_real() == file, "the real path");
    {   // block by block over the encrypted file, as PfsFile does
        std::ofstream to; expect(j.open_output_file(title, title, to), "opens the file itself");
        expect(fs::file_size(file) == sealed.size(), "nothing is cut off");
        std::ifstream from; expect(j.open(from), "opens for reading");
        for (int i = 0; i < 3; i++) { char b[8]; from.read(b, 8); expect(std::string(b, 8) == "SEALED--", "the next block is still encrypted"); to.write("plain---", 8); to.flush(); }
        to.close(); expect(bool(to), "written");
    }
    expect(read(file) == "plain---plain---plain---", "decrypted in place");
    expect(j.copy_existing_file(title, title, 10) && read(file) == "plain---pl", "a plain file stays and is trimmed");
    expect(j.copy_existing_file(title, other, 5) && read(other / "data/a.bin") == "plain" && read(file) == "plain---pl", "another root gets a copy");
    { std::ofstream to; expect(j.open_output_file(title, other, to), "another root gets a new file"); }
    expect(fs::file_size(other / "data/a.bin") == 0 && read(file) == "plain---pl", "new file is empty, the source is untouched");
    sce_junction gone(fs::path("data/b.bin")); gone.link_to_real(sce_junction(title / "data/b.bin"));
    { std::ofstream to; expect(!gone.open_output_file(title, title, to) && !fs::exists(title / "data/b.bin"), "a missing file is an error, not a new one"); }
    expect(!gone.copy_existing_file(title, title), "a missing plain file is an error");
    fs::remove_all(base);
    std::cout << checks << " checks; " << failures << " failures\n";
    return failures != 0;
}
""", encoding="utf-8")
compiler = shutil.which("g++") or "C:/msys64/ucrt64/bin/g++.exe"
env = os.environ.copy()
env["PATH"] = str(Path(compiler).parent) + os.pathsep + env["PATH"]
exe = out / "probe.exe"
subprocess.run([compiler, "-std=c++20", "-O0", "-I", str(src), str(probe), str(src / "Utils.cpp"), "-o", str(exe)], check=True, env=env)
subprocess.run([str(exe), str(out)], check=True, env=env)
