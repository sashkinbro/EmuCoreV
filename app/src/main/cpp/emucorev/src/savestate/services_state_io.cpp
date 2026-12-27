// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.

// The description of the Services section: one function per block, used for writing and for reading.

#include <bit>
#include <emucorev/savestate/services_state_io.h>

#include <dialog/stub_dialog.h>

#include <type_traits>

namespace emucorev::savestate {
namespace {

// As many as the kernel part of a state may hold of one kind (kernel_state_io.h): Silent Hill keeps over 4096 event flags in a level
constexpr uint32_t max_items = 65536;
constexpr uint32_t max_text = 1u << 20;
constexpr uint32_t max_icon = 32u << 20;

struct WriteFields {
    BufferWriter &out;

    template <typename T>
    void operator()(T &value) {
        if constexpr (std::is_same_v<T, bool>)
            out.boolean(value);
        else if constexpr (std::is_integral_v<T>)
            out.append(&value, sizeof(T));
        else if constexpr (std::is_same_v<T, std::string>)
            out.str(value);
        else
            all(value);
    }
    template <typename T, size_t N>
    void all(std::array<T, N> &items) {
        for (T &item : items) (*this)(item);
    }
    template <typename T>
    void all(std::vector<T> &items) {
        out.u32(static_cast<uint32_t>(items.size()));
        if constexpr (std::is_same_v<T, uint8_t>)
            out.append(items.data(), items.size());
        else
            for (T &item : items) (*this)(item);
    }
    template <typename T, typename Fn>
    void each(std::vector<T> &items, Fn &&fields) {
        out.u32(static_cast<uint32_t>(items.size()));
        for (T &item : items) fields(*this, item);
    }
};

struct ReadFields {
    BufferReader &in;
    bool good = true;

    template <typename T>
    void operator()(T &value) {
        if constexpr (std::is_same_v<T, bool>) {
            value = in.boolean();
        } else if constexpr (std::is_integral_v<T>) {
            if (!in.bytes(&value, sizeof(T))) value = T{};
        } else if constexpr (std::is_same_v<T, std::string>) {
            value = in.str();
            good &= value.size() <= max_text;
        } else {
            all(value);
        }
    }
    template <typename T, size_t N>
    void all(std::array<T, N> &items) {
        for (T &item : items) (*this)(item);
    }
    bool count(uint32_t &amount, uint32_t limit) {
        amount = in.u32();
        good &= in.ok() && amount <= limit && amount <= in.remaining();
        return good;
    }
    template <typename T>
    void all(std::vector<T> &items) {
        uint32_t amount;
        if (!count(amount, std::is_same_v<T, uint8_t> ? max_icon : max_text)) return;
        items.resize(amount);
        if constexpr (std::is_same_v<T, uint8_t>) {
            if (amount) in.bytes(items.data(), amount);
        } else {
            for (T &item : items) (*this)(item);
        }
    }
    template <typename T, typename Fn>
    void each(std::vector<T> &items, Fn &&fields) {
        uint32_t amount;
        if (!count(amount, max_items)) return;
        items.resize(amount);
        for (T &item : items) fields(*this, item);
    }
};

template <typename F>
void kernel_fields(F &f, ServicesSnapshot &s) {
    f.each(s.threads, [](auto &g, auto &t) { g(t.id); g(t.priority); g(t.affinity); });
    f.each(s.event_flags, [](auto &g, auto &e) { g(e.id); g(e.pattern); });
}

template <typename F>
void module_fields(F &f, ServicesSnapshot &s) {
    f.each(s.module_loads, [](auto &g, auto &m) { g(m.id); g(m.extra); });
}

template <typename F>
void directory_fields(F &f, ServicesSnapshot &s) {
    f.each(s.directories, [](auto &g, auto &d) { g(d.fd); g(d.read); });
}

template <typename F>
void app_fields(F &f, ServicesSnapshot &s) {
    auto &a = s.app;
    f(a.apputil_inited); f(a.start_event_waiting); f(a.photo_mounted); f(a.music_mounted);
    f(a.bgm_port_acquired); f(a.screenshot_enabled); f(a.screenshot_param_set);
    f(a.photo_title); f(a.game_title); f(a.game_comment); f(a.overlay_path);
    f(a.overlay_x); f(a.overlay_y);
}

template <typename F>
void dialog_fields(F &f, ServicesSnapshot &s) {
    auto &d = s.dialog;
    f(d.type); f(d.status); f(d.substatus); f(d.result);
    f(d.stub_kind); f(d.stub_status); f(d.stub_result);
    f(d.config_language); f(d.config_enter); f(d.config_set);
    f(d.ime_title); f(d.ime_text); f(d.ime_max_length); f(d.ime_multiline); f(d.ime_cancelable); f(d.ime_uses_keyboard);
    f(d.ime_result); f(d.ime_status);
    f(d.message_mode); f(d.message); f(d.message_status); f(d.message_percent); f(d.message_progress);
    f(d.message_button_count); f(d.message_buttons); f(d.message_values);
    f(d.netcheck_mode); f(d.trophy_ms_left);
    f.each(d.slots, [](auto &g, auto &slot) {
        g(slot.id); g(slot.exists); g(slot.empty_param); g(slot.title); g(slot.subtitle); g(slot.details);
        g(slot.has_date); g(slot.date); g(slot.icon);
    });
    f(d.save_button_count); f(d.save_buttons); f(d.save_values);
    f(d.save_button_id); f(d.save_mode); f(d.save_shown_mode); f(d.save_type); f(d.save_userdata);
    f(d.save_message); f(d.save_list_title);
    f(d.save_percent); f(d.save_list_size); f(d.save_list_style); f(d.save_selected);
    f(d.save_progress); f(d.save_info_window);
}

template <typename F>
void keyboard_fields(F &f, ServicesSnapshot &s) {
    auto &k = s.keyboard;
    f(k.open); f(k.edit); f(k.sdk); f(k.method); f(k.languages); f(k.forced); f(k.type); f(k.option);
    f(k.work); f(k.arg); f(k.handler); f(k.filter); f(k.initial_text); f(k.max_length); f(k.buffer); f(k.enter);
    f(k.enter_label); f(k.text); f(k.caps); f(k.caret); f(k.event); f(k.open_pending); f(k.close_pending);
}

template <typename F>
void microphone_fields(F &f, ServicesSnapshot &s) {
    f.each(s.microphone.ports, [](auto &g, auto &p) { g(p.slot); g(p.len_bytes); g(p.freq); });
    f(s.microphone.gain); f(s.microphone.input);
}

template <typename F>
void net_fields(F &f, ServicesSnapshot &s) {
    auto &n = s.net;
    const auto handler = [](auto &g, auto &h) { g(h.pc); g(h.arg); };
    f(n.inited); f(n.next_id); f(n.next_epoll_id); f(n.resolver_id); f(n.memory_size); f(n.epolls);
    f(n.ctl_inited); f.each(n.ctl_inet, handler); f.each(n.ctl_adhoc, handler);
    f(n.ctl_inet_event); f(n.ctl_adhoc_event); f(n.ctl_adhoc_notified);
}

template <typename F>
void http_fields(F &f, ServicesSnapshot &s) {
    auto &h = s.http;
    f(h.inited); f(h.ssl_inited); f(h.header_size); f(h.next_id); f(h.ssl_flags);
    f.each(h.templates, [](auto &g, auto &t) {
        g(t.id); g(t.agent); g(t.version); g(t.auto_proxy); g(t.resolve_us); g(t.connect_us); g(t.send_us); g(t.recv_us);
        g(t.ssl_flags); g(t.resolve_retry); g(t.auto_redirect);
    });
}

template <typename F>
void np_fields(F &f, ServicesSnapshot &s) {
    auto &n = s.np;
    f(n.trophy_inited);
    f.each(n.trophies, [](auto &g, auto &t) { g(t.valid); g(t.comm_id); g(t.lang); g(t.file); });
    f(n.basic_inited); f(n.activity_inited); f(n.score_inited); f(n.commerce2_inited);
    f(n.basic_pc); f(n.basic_arg); f(n.commerce2_next); f(n.commerce2); f(n.auth_next);
    f.each(n.auth, [](auto &g, auto &r) { g(r.id); g(r.callback); g(r.arg); });
}

template <typename F>
void np_request_fields(F &f, ServicesSnapshot &s) {
    for (ServicesSnapshot::NpRequests *const n : { &s.np_score, &s.np_tus, &s.np_lookup, &s.np_word_filter }) {
        f(n->inited); f(n->next_id); f(n->contexts);
        f.each(n->requests, [](auto &g, auto &r) { g(r.id); g(r.stage); g(r.result); });
    }
}

template <typename F>
void store_fields(F &f, ServicesSnapshot &s) {
    f(s.store_next_request);
    f.each(s.store_requests, [](auto &g, auto &r) { g(r.id); g(r.aborted); });
}

template <typename F>
void voice_fields(F &f, ServicesSnapshot &s) {
    f(s.voice.inited);
    f(s.voice.running);
    for (np::Voice::Port &port : s.voice.ports) {
        f(port.type);
        f(port.bit_rate);
        uint32_t volume = std::bit_cast<uint32_t>(port.volume);
        f(volume);
        port.volume = std::bit_cast<float>(volume);
        f(port.muted);
        f(port.paused);
        f(port.joined);
    }
}

template <typename F>
void codec_fields(F &f, ServicesSnapshot &s) {
    f.each(s.codec_parts, [](auto &g, auto &part) { g(part.block); g(part.start); g(part.size); });
}

template <typename F>
void power_fields(F &f, ServicesSnapshot &s) { f(s.power_callbacks); }

template <typename F>
void screen_fields(F &f, ServicesSnapshot &s) { f(s.shared_screen); }

constexpr uint32_t tag(const char (&name)[5]) {
    return uint32_t(uint8_t(name[0])) | uint32_t(uint8_t(name[1])) << 8 | uint32_t(uint8_t(name[2])) << 16 | uint32_t(uint8_t(name[3])) << 24;
}

template <typename Visit>
void blocks(Visit &&visit) {
#define ECV_BLOCK(name, function) visit(tag(name), [](auto &f, ServicesSnapshot &s) { function(f, s); })
    ECV_BLOCK("KRNL", kernel_fields);
    ECV_BLOCK("APPS", app_fields);
    ECV_BLOCK("DLOG", dialog_fields);
    ECV_BLOCK("KEYB", keyboard_fields);
    ECV_BLOCK("MICR", microphone_fields);
    ECV_BLOCK("NETW", net_fields);
    ECV_BLOCK("HTTP", http_fields);
    ECV_BLOCK("NPSV", np_fields);
    ECV_BLOCK("NPRQ", np_request_fields);
    ECV_BLOCK("NPST", store_fields);
    ECV_BLOCK("VOIC", voice_fields);
    ECV_BLOCK("CDEC", codec_fields);
    ECV_BLOCK("POWR", power_fields);
    ECV_BLOCK("SHFB", screen_fields);
    ECV_BLOCK("SYSM", module_fields);
    ECV_BLOCK("DIRS", directory_fields);
#undef ECV_BLOCK
}

} // namespace

void encode_services(ServicesSnapshot &services, BufferWriter &buffer) {
    blocks([&](uint32_t id, auto fields) {
        BufferWriter block;
        WriteFields write{ block };
        fields(write, services);
        buffer.u32(id);
        buffer.u32(static_cast<uint32_t>(block.size()));
        buffer.append(block.data().data(), block.size());
    });
}

bool parse_services(const std::vector<uint8_t> &data, ServicesSnapshot &services, std::string &error) {
    services = {};
    if (data.empty())
        return true;
    ServicesSnapshot parsed;
    parsed.present = true;
    BufferReader reader(data.data(), data.size());
    std::vector<uint32_t> seen;
    while (reader.ok() && reader.remaining()) {
        const uint32_t id = reader.u32(), size = reader.u32();
        if (!reader.ok() || size > reader.remaining()) {
            error = "invalid services section";
            return false;
        }
        std::vector<uint8_t> bytes(size);
        if (size)
            reader.bytes(bytes.data(), size);
        for (const uint32_t earlier : seen) {
            if (earlier == id) {
                error = "duplicate block in the services section";
                return false;
            }
        }
        seen.push_back(id);
        bool good = true;
        blocks([&](uint32_t known, auto fields) {
            if (known != id)
                return;
            BufferReader block(bytes.data(), bytes.size());
            ReadFields read{ block };
            fields(read, parsed);
            good = read.good && block.ok() && !block.remaining();
        });
        if (!good) {
            error = std::string("invalid block ") + std::string(reinterpret_cast<const char *>(&id), sizeof(id)) + " in the services section";
            return false;
        }
    }
    if (!reader.ok()) {
        error = "truncated services section";
        return false;
    }
    services = std::move(parsed);
    return true;
}

bool validate_services(const ServicesSnapshot &s, const std::function<bool(uint32_t, size_t)> &valid, std::string &error) {
    const auto fail = [&](const char *what) {
        error = std::string("invalid saved services: ") + what;
        return false;
    };
    const auto within = [](int32_t value, int32_t low, int32_t high) { return value >= low && value <= high; };
    const auto code = [&](uint32_t pc) { return !pc || valid(pc & ~1u, 2); };

    const auto &d = s.dialog;
    // DialogType, SceCommonDialogStatus, stub_dialog::Kind
    if (!within(d.type, 0, 6) || !within(d.status, 0, 2) || !within(d.substatus, 0, 2)
        || !within(d.stub_kind, 0, static_cast<int32_t>(stub_dialog::Kind::Last)) || !within(d.stub_status, 0, 2))
        return fail("dialog state");
    if (d.message_button_count > d.message_buttons.size() || d.save_button_count > d.save_buttons.size())
        return fail("dialog buttons");
    if (d.ime_max_length > 1u << 16 || (d.ime_result && !valid(d.ime_result, (size_t{ d.ime_max_length } + 1) * 2)))
        return fail("text field of the keyboard dialog");
    if (d.slots.size() > 1024)
        return fail("save data list");
    for (const auto &slot : d.slots)
        if (slot.empty_param && !valid(slot.empty_param, 4))
            return fail("save data slot");
    if (s.keyboard.open && !code(s.keyboard.handler))
        return fail("keyboard handler");
    for (const auto &port : s.microphone.ports)
        if (!within(port.slot, 0, 1) || port.len_bytes <= 0 || port.len_bytes > 1 << 20 || !within(port.freq, 1, 192000))
            return fail("microphone port");
    if (s.net.ctl_inet.size() > 8 || s.net.ctl_adhoc.size() > 8)
        return fail("network handlers");
    for (const auto &handler : s.net.ctl_inet)
        if (!code(handler.pc)) return fail("network handler");
    for (const auto &handler : s.net.ctl_adhoc)
        if (!code(handler.pc)) return fail("network handler");
    if (!code(s.np.basic_pc))
        return fail("account handler");
    for (const auto &request : s.np.auth)
        if (!code(request.callback)) return fail("ticket handler");
    return true;
}

} // namespace emucorev::savestate
