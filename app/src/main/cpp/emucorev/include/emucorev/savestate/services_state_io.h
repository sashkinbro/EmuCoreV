// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.

#pragma once

// Optional save-state section (SectionId::Services): the small states of the system services a game talks to. None of them is
// in guest memory, so a state without this section loses them: an open dialog, the keyboard, the microphone ports, the trophy
// contexts, whether a library was initialised.
//
// Payload: blocks of (u32 tag, u32 size, bytes). An unknown tag is skipped, a missing one keeps its defaults. A block is written
// and read by one and the same description (services_state_io.cpp), the two cannot drift apart.

#include <emucorev/savestate/state_io.h>
#include <np/requests.h>
#include <np/voice.h>

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct EmuEnvState;

namespace emucorev::savestate {

struct ServicesSnapshot {
    bool present = false; // the state has the section

    // What a thread and an event flag were created with (the info calls report it, sceKernelStartThread goes back to it).
    struct ThreadStart {
        int32_t id = 0, priority = 0, affinity = 0;
    };
    struct EventFlagStart {
        int32_t id = 0;
        uint32_t pattern = 0;
    };
    std::vector<ThreadStart> threads;
    std::vector<EventFlagStart> event_flags;

    // Loads of a system module beyond the first one: the game unloads it as often as it loaded it
    struct ModuleLoads {
        uint32_t id = 0, extra = 0;
    };
    std::vector<ModuleLoads> module_loads;
    // How many entries of an open directory the game has read
    struct Directory {
        int32_t fd = 0;
        uint32_t read = 0;
    };
    std::vector<Directory> directories;

    struct App {
        bool apputil_inited = false, unused = false, photo_mounted = false, music_mounted = false; // unused: files of 0.3.5 to 0.3.7 hold a value there
        bool bgm_port_acquired = false, screenshot_enabled = true, screenshot_param_set = false;
        std::string photo_title, game_title, game_comment, overlay_path;
        int32_t overlay_x = 0, overlay_y = 0;
    } app;

    struct Dialog {
        int32_t type = 0, status = 0, substatus = 0, result = 0;
        int32_t stub_kind = 0, stub_status = 0, stub_result = 0;
        int32_t config_language = -1, config_enter = -1;
        bool config_set = false;

        std::string ime_title, ime_text;
        uint32_t ime_max_length = 0;
        bool ime_multiline = false, ime_cancelable = false, ime_uses_keyboard = false;
        uint32_t ime_result = 0; // guest address
        int32_t ime_status = 0;

        int32_t message_mode = 0;
        std::string message;
        uint32_t message_status = 0, message_percent = 0;
        bool message_progress = false;
        uint32_t message_button_count = 0;
        std::array<std::string, 3> message_buttons;
        std::array<uint32_t, 3> message_values{};

        int32_t netcheck_mode = -1;
        uint32_t trophy_ms_left = 0;

        struct Slot {
            uint32_t id = 0, exists = 0, empty_param = 0; // empty_param: guest address
            std::string title, subtitle, details;
            bool has_date = false;
            std::array<uint32_t, 7> date{};
            std::vector<uint8_t> icon;
        };
        std::vector<Slot> slots;
        uint32_t save_button_count = 0;
        std::array<std::string, 2> save_buttons;
        std::array<uint32_t, 2> save_values{};
        uint32_t save_button_id = 0, save_mode = 0, save_shown_mode = 0, save_type = 0, save_userdata = 0;
        std::string save_message, save_list_title;
        uint32_t save_percent = 0, save_list_size = 0, save_list_style = 0, save_selected = 0;
        bool save_progress = false, save_info_window = false;
    } dialog;

    struct Keyboard {
        bool open = false;
        std::array<uint32_t, 6> edit{}; // SceImeEditText
        uint32_t sdk = 0, method = 0;
        uint64_t languages = 0;
        uint32_t forced = 0, type = 0, option = 0, work = 0, arg = 0, handler = 0, filter = 0, initial_text = 0, max_length = 0, buffer = 0, enter = 0;
        std::string enter_label;
        std::vector<uint16_t> text;
        uint32_t caps = 0, caret = 0, event = 0;
        bool open_pending = false, close_pending = false;
    } keyboard;

    struct Microphone {
        struct Port {
            int32_t slot = 0, len_bytes = 0, freq = 0;
        };
        std::vector<Port> ports;
        int32_t gain = 0, input = 0;
    } microphone;

    struct Handler {
        uint32_t pc = 0, arg = 0;
    };
    struct Net {
        bool inited = false;
        int32_t next_id = 0, next_epoll_id = 0, resolver_id = 0, memory_size = 0;
        std::vector<int32_t> epolls;
        bool ctl_inited = false;
        std::vector<Handler> ctl_inet, ctl_adhoc; // by slot
        int32_t ctl_inet_event = 0, ctl_adhoc_event = 0, ctl_adhoc_notified = 0;
    } net;

    struct HttpTemplate {
        int32_t id = 0;
        std::string agent;
        int32_t version = 0, auto_proxy = 0;
        uint32_t resolve_us = 0, connect_us = 0, send_us = 0, recv_us = 0, ssl_flags = 0;
        int32_t resolve_retry = 0;
        bool auto_redirect = true;
    };
    struct Http {
        bool inited = false, ssl_inited = false;
        int32_t header_size = 0, next_id = 1;
        uint32_t ssl_flags = 0;
        std::vector<HttpTemplate> templates;
    } http;

    struct TrophyContext {
        bool valid = false;
        std::array<uint8_t, 12> comm_id{};
        uint32_t lang = 1;
        int32_t file = 0; // descriptor of TROPHY.TRP among the open files of the state
    };
    struct AuthRequest {
        int32_t id = 0;
        uint32_t callback = 0, arg = 0;
    };
    struct NpRequests {
        bool inited = false;
        int32_t next_id = 1;
        std::vector<int32_t> contexts;
        std::vector<np::Requests::Request> requests;
    } np_score, np_tus, np_lookup, np_word_filter;
    struct StoreRequest {
        uint32_t id = 0;
        bool aborted = false;
    };
    std::vector<StoreRequest> store_requests; // of np.commerce2
    uint32_t store_next_request = 1;
    np::Voice voice;
    struct CodecPart {
        int32_t block = 0; // number of the codec engine block
        uint32_t start = 0, size = 0;
    };
    std::vector<CodecPart> codec_parts;
    struct Np {
        bool trophy_inited = false;
        std::vector<TrophyContext> trophies; // the handle is the position + 1
        bool basic_inited = false, activity_inited = false, score_inited = false, commerce2_inited = false;
        uint32_t basic_pc = 0, basic_arg = 0, commerce2_next = 1;
        std::vector<uint32_t> commerce2;
        int32_t auth_next = 1;
        std::vector<AuthRequest> auth;
    } np;

    std::vector<int32_t> power_callbacks;
    std::vector<uint8_t> shared_screen; // SceSharedFb: both infos as they are, they hold guest values only
};

void encode_services(ServicesSnapshot &services, BufferWriter &buffer);
// An empty payload is the absent section: defaults, success.
bool parse_services(const std::vector<uint8_t> &data, ServicesSnapshot &services, std::string &error);
// Every guest address the services will write to or call is in the saved memory.
bool validate_services(const ServicesSnapshot &services, const std::function<bool(uint32_t address, size_t size)> &valid, std::string &error);

// The world is stopped.
void capture_services(EmuEnvState &emuenv, ServicesSnapshot &services);
// Before the objects of the running game go: whatever it had open on the screen or at the microphone does not belong to the state.
void close_services(EmuEnvState &emuenv, const ServicesSnapshot &services);
// After the files (the trophy contexts read theirs), before a guest thread runs.
void restore_services(EmuEnvState &emuenv, const ServicesSnapshot &services);
// After the threads and the kernel objects.
void restore_kernel_starts(EmuEnvState &emuenv, const ServicesSnapshot &services);

} // namespace emucorev::savestate
