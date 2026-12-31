#!/usr/bin/env python3
# EmuCoreV project
# Copyright (C) 2026 EmuCoreV team
# SPDX-License-Identifier: GPL-2.0-or-later
"""A game started from its page finds no application event, as measured on the console. An event at the start means a link or an invitation:
PixelJunk Shooter went online with nobody on the other side and stopped. Compiles the bodies of the two calls that tell of events."""
from pathlib import Path
import os, shutil, subprocess
root = Path(__file__).resolve().parents[4]
core = root / 'app/src/main/cpp/emucorev/ECV/ECV'
out = root / 'app/build/app-event-probe'; out.mkdir(parents=True, exist_ok=True)
if os.name == 'nt': os.environ['PATH'] = 'C:/msys64/ucrt64/bin;' + os.environ['PATH']


def block(path, marker):
    s = path.read_text(encoding='utf-8'); assert s.count(marker) == 1, marker
    start = s.index(marker); depth = 0
    for end in range(s.index('{', start), len(s)):
        depth += (s[end] == '{') - (s[end] == '}')
        if not depth: return s[start:end + 1]
    raise AssertionError(marker)


receive = block(core / 'modules/SceAppUtil/SceAppUtil.cpp', 'EXPORT(int, sceAppUtilReceiveAppEvent,')
state = block(core / 'modules/SceAppMgr/SceAppMgr.cpp', 'EXPORT(SceInt32, __sceAppMgrGetAppState,')
(out / 'test.cpp').write_text(r'''
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
using SceInt32 = int32_t; using SceUInt32 = uint32_t;
struct SceAppUtilAppEventParam { SceInt32 type; uint8_t dat[1024]; };
struct SceAppMgrAppState { SceUInt32 systemEventNum, appEventNum; bool isSystemUiOverlaid; uint8_t reserved[119]; };
struct Env { struct { struct { std::mutex mutex; bool apputil_inited = false; } services; } app; struct { std::string title_id = "PCSB00548"; } io; };
constexpr uint32_t SCE_APPMGR_ERROR_NO_EVENT = 0x80802015, SCE_APPUTIL_ERROR_PARAMETER = 0x80100600, SCE_APPUTIL_ERROR_NOT_INITIALIZED = 0x80100601, SCE_APPMGR_ERROR_NULL_POINTER = 0x80802016;
#define EXPORT(type, name, ...) type name(Env &emuenv, __VA_ARGS__)
#define TRACY_FUNC(...)
#define RET_ERROR(value) static_cast<int>(value)
''' + receive + '\n' + state + r'''
static void same(uint32_t got, uint32_t wanted, const char *what) { if (got != wanted) { std::printf("%s: %08X instead of %08X\n", what, got, wanted); std::exit(1); } }
int main() {
    Env env; SceAppUtilAppEventParam event; SceAppMgrAppState now;
    same(sceAppUtilReceiveAppEvent(env, &event), 0x80100601, "before the library is started");
    env.app.services.apputil_inited = true;
    for (int i = 0; i < 3; i++) {
        std::memset(&now, 0xEE, sizeof(now)); same(__sceAppMgrGetAppState(env, &now, sizeof(now), 0x3550011), 0, "state");
        same(now.systemEventNum, 0, "system events"); same(now.appEventNum, 0, "application events"); same(now.isSystemUiOverlaid, 0, "system over the game");
        std::memset(&event, 0xEE, sizeof(event)); same(sceAppUtilReceiveAppEvent(env, &event), 0x80802015, "no event");
        for (size_t k = 0; k < sizeof(event); k++) same(reinterpret_cast<uint8_t *>(&event)[k], 0, "the event is empty");
    }
    same(sceAppUtilReceiveAppEvent(env, nullptr), 0x80100600, "no place for the event");
    std::puts("application events: OK");
}
''', encoding='utf-8')
compiler = shutil.which('g++') or shutil.which('clang++')
subprocess.check_call([compiler, '-std=c++20', '-O1', str(out / 'test.cpp'), '-o', str(out / 'test.exe')])
subprocess.check_call([str(out / 'test.exe')])
