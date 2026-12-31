#!/usr/bin/env python3
# EmuCoreV project
# Copyright (C) 2026 EmuCoreV team
# SPDX-License-Identifier: GPL-2.0-or-later
"""A scene is gone through as soon as it is given to the renderer when nobody looks at its picture any more, in a game that keeps its pace too.
The GPU of the console reads the vertices at once and lets only the pixels wait for the screen. Nun Attack has one buffer for the vertices of all
frames: read after the wait they belonged to the next frame, and pictures were exchanged in every fight. Compiles the rule of the render thread."""
from pathlib import Path
import os, shutil, subprocess
root = Path(__file__).resolve().parents[4]
core = root / 'app/src/main/cpp/emucorev/ECV/ECV'
out = root / 'app/build/scene-start-probe'; out.mkdir(parents=True, exist_ok=True)
if os.name == 'nt': os.environ['PATH'] = 'C:/msys64/ucrt64/bin;' + os.environ['PATH']
text = (core / 'renderer/src/batch.cpp').read_text(encoding='utf-8')
marker = 'state.picture_is_free = [&state, &display]'
assert text.count(marker) == 1
start = text.index(marker); depth = 0
for end in range(text.index('{', start), len(text)):
    depth += (text[end] == '{') - (text[end] == '}')
    if not depth: break
rule = text[start:end + 1] + ';'
(out / 'test.cpp').write_text(r'''
#include <renderer/free_picture.h>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <mutex>
#include <vector>
using Address = uint32_t;
struct Picture { Address at = 0; Address address() const { return at; } };
struct Display { std::mutex display_info_mutex; struct { Picture base; } next_rendered_frame; };
struct State { FreePicture free_picture; std::function<bool(Address)> picture_is_free; };
int main() {
    State state; Display display;
    ''' + rule + r'''
    // two pictures in turn, two frames in the queue; the game writes the vertices of the next frame once a frame has been queued
    int buffer = 0, wrong = 0; std::vector<std::pair<Address, int>> scenes; // picture and frame of the scenes not gone through yet
    for (int frame = 1; frame <= 60; ++frame) {
        const Address picture = frame % 2 ? 0x60000000 : 0x60300000;
        buffer = frame; scenes.push_back({ picture, frame });
        if (state.picture_is_free(picture)) { wrong += buffer != frame; scenes.clear(); }
        else if (frame > 8) { std::printf("the scene of frame %d waits for the screen\n", frame); return 1; }
        display.next_rendered_frame.base.at = picture; state.free_picture.queued(picture);
    }
    // what the screen shows is never drawn over
    if (state.picture_is_free(0x60300000) || wrong) { std::puts("the shown picture was given away"); return 1; }
    std::puts("scene start: OK");
}
''', encoding='utf-8')
compiler = shutil.which('g++') or shutil.which('clang++')
subprocess.check_call([compiler, '-std=c++20', '-O1', '-I', str(core / 'renderer/include'), str(out / 'test.cpp'), '-o', str(out / 'test.exe')])
subprocess.check_call([str(out / 'test.exe')])
