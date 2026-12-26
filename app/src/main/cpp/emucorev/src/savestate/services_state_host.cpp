// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.

// Between the running session and the Services section (services_state_io.h).

#include <emucorev/savestate/services_state_io.h>

#include <app/state.h>
#include <audio/state.h>
#include <dialog/state.h>
#include <emuenv/state.h>
#include <http/state.h>
#include <ime/state.h>
#ifdef __ANDROID__
#include <ime/keyboard.h>
#endif
#include <io/state.h>
#include <kernel/state.h>
#include <kernel/thread/thread_state.h>
#include <mem/functions.h>
#include <mem/ptr.h>
#include <modules/saved_services.h>
#include <net/state.h>
#include <np/functions.h>
#include <np/state.h>
#include <renderer/state.h>
#include <util/host_clock.h>

#include <algorithm>
#include <cstring>

namespace emucorev::savestate {
namespace {

using Dialog = ServicesSnapshot::Dialog;

// 0 for memory the game has freed meanwhile
uint32_t guest_address(const MemState &mem, const void *host, uint32_t size) {
    if (!host)
        return 0;
    const Address address = host_to_guest(mem, host);
    return address && is_valid_addr_range(mem, address, address + size) ? address : 0;
}

void capture_dialog(EmuEnvState &emuenv, Dialog &d) {
    const auto &live = emuenv.common_dialog;
    const std::lock_guard<std::recursive_mutex> lock(live.mutex);
    d.type = live.type;
    d.status = live.status;
    d.substatus = live.substatus;
    d.result = live.result;
    d.stub_kind = static_cast<int32_t>(live.stub.kind);
    d.stub_status = live.stub.status;
    d.stub_result = live.stub.result;
    d.config_language = live.config.language;
    d.config_enter = live.config.enter_button_assign;
    d.config_set = live.config.set;
    if (live.type == NO_DIALOG)
        return; // whatever the last one left behind is not read any more

    d.ime_title = std::string(live.ime.title, strnlen(live.ime.title, sizeof(live.ime.title)));
    d.ime_text = std::string(live.ime.text, strnlen(live.ime.text, sizeof(live.ime.text)));
    d.ime_max_length = live.ime.max_length;
    d.ime_multiline = live.ime.multiline;
    d.ime_cancelable = live.ime.cancelable;
    d.ime_uses_keyboard = live.active_ime != nullptr;
    d.ime_result = live.type == IME_DIALOG ? guest_address(emuenv.mem, live.ime.result, (live.ime.max_length + 1) * 2) : 0;
    d.ime_status = live.ime.status;

    d.message_mode = live.msg.mode;
    d.message = live.msg.message;
    d.message_status = live.msg.status;
    d.message_percent = live.msg.bar_percent;
    d.message_progress = live.msg.has_progress_bar;
    d.message_button_count = live.msg.btn_num;
    std::copy(std::begin(live.msg.btn), std::end(live.msg.btn), d.message_buttons.begin());
    std::copy(std::begin(live.msg.btn_val), std::end(live.msg.btn_val), d.message_values.begin());

    d.netcheck_mode = static_cast<int32_t>(live.netcheck.mode);
    const uint32_t now = static_cast<uint32_t>(host_clock::ticks_ms());
    d.trophy_ms_left = live.type == TROPHY_SETUP_DIALOG && live.trophy.tick > now ? live.trophy.tick - now : 0;

    const auto &save = live.savedata;
    d.slots.resize(save.slot_id.size());
    for (size_t i = 0; i < d.slots.size(); ++i) {
        auto &slot = d.slots[i];
        slot.id = save.slot_id[i];
        if (i < save.slot_info.size()) slot.exists = save.slot_info[i].isExist;
        if (i < save.list_empty_param.size())
            slot.empty_param = guest_address(emuenv.mem, save.list_empty_param[i], sizeof(SceAppUtilSaveDataSlotEmptyParam));
        if (i < save.title.size()) slot.title = save.title[i];
        if (i < save.subtitle.size()) slot.subtitle = save.subtitle[i];
        if (i < save.details.size()) slot.details = save.details[i];
        slot.has_date = i < save.has_date.size() && save.has_date[i];
        if (slot.has_date && i < save.date.size()) {
            const auto &date = save.date[i];
            slot.date = { date.year, date.month, date.day, date.hour, date.minute, date.second, date.microsecond };
        }
        if (i < save.icon_buffer.size()) slot.icon.assign(save.icon_buffer[i].begin(), save.icon_buffer[i].end());
    }
    d.save_button_count = save.btn_num;
    std::copy(std::begin(save.btn), std::end(save.btn), d.save_buttons.begin());
    std::copy(std::begin(save.btn_val), std::end(save.btn_val), d.save_values.begin());
    d.save_button_id = save.button_id;
    d.save_mode = save.mode;
    d.save_shown_mode = save.mode_to_display;
    d.save_type = save.display_type;
    d.save_userdata = save.userdata.address();
    d.save_message = save.msg;
    d.save_list_title = save.list_title;
    d.save_percent = save.bar_percent;
    d.save_list_size = save.slot_list_size;
    d.save_list_style = save.list_style;
    d.save_selected = save.selected_save;
    d.save_progress = save.has_progress_bar;
    d.save_info_window = save.draw_info_window;
}

template <size_t N>
void set_text(char (&target)[N], const std::string &text) {
    const size_t length = std::min(text.size(), N - 1);
    std::memset(target, 0, N);
    std::memcpy(target, text.data(), length);
}

void restore_dialog(EmuEnvState &emuenv, const Dialog &d) {
    auto &live = emuenv.common_dialog;
    const std::lock_guard<std::recursive_mutex> lock(live.mutex);
    live.deinit();
    live.stub.kind = static_cast<stub_dialog::Kind>(d.stub_kind);
    live.stub.status = d.stub_status;
    live.stub.result = d.stub_result;
    live.config.language = d.config_language;
    live.config.enter_button_assign = d.config_enter;
    live.config.set = d.config_set;

    set_text(live.ime.title, d.ime_title);
    set_text(live.ime.text, d.ime_text);
    live.ime.max_length = d.ime_max_length;
    live.ime.multiline = d.ime_multiline;
    live.ime.cancelable = d.ime_cancelable;
    live.ime.result = d.ime_result ? Ptr<uint16_t>(d.ime_result).get(emuenv.mem) : nullptr;
    live.ime.status = d.ime_status;
    live.active_ime = d.ime_uses_keyboard ? &emuenv.ime : nullptr;

    live.msg.mode = d.message_mode;
    live.msg.message = d.message;
    live.msg.status = d.message_status;
    live.msg.bar_percent = d.message_percent;
    live.msg.has_progress_bar = d.message_progress;
    live.msg.btn_num = static_cast<uint8_t>(d.message_button_count);
    std::copy(d.message_buttons.begin(), d.message_buttons.end(), std::begin(live.msg.btn));
    std::copy(d.message_values.begin(), d.message_values.end(), std::begin(live.msg.btn_val));

    live.netcheck.mode = static_cast<SceNetCheckDialogMode>(d.netcheck_mode);
    live.trophy.tick = static_cast<uint32_t>(host_clock::ticks_ms()) + d.trophy_ms_left;

    auto &save = live.savedata;
    if (const size_t count = d.slots.size()) {
        save.slot_id.resize(count);
        save.slot_info.assign(count, {});
        save.list_empty_param.assign(count, nullptr);
        save.title.resize(count);
        save.subtitle.resize(count);
        save.details.resize(count);
        save.has_date.assign(count, false);
        save.date.resize(count);
        save.icon_buffer.resize(count);
        save.icon_texture.assign(count, nullptr);
        for (size_t i = 0; i < count; ++i) {
            const auto &slot = d.slots[i];
            save.slot_id[i] = slot.id;
            save.slot_info[i].isExist = slot.exists;
            save.list_empty_param[i] = slot.empty_param ? Ptr<SceAppUtilSaveDataSlotEmptyParam>(slot.empty_param).get(emuenv.mem) : nullptr;
            save.title[i] = slot.title;
            save.subtitle[i] = slot.subtitle;
            save.details[i] = slot.details;
            save.has_date[i] = slot.has_date;
            save.date[i] = { static_cast<unsigned short>(slot.date[0]), static_cast<unsigned short>(slot.date[1]), static_cast<unsigned short>(slot.date[2]),
                static_cast<unsigned short>(slot.date[3]), static_cast<unsigned short>(slot.date[4]), static_cast<unsigned short>(slot.date[5]), slot.date[6] };
            save.icon_buffer[i].assign(slot.icon.begin(), slot.icon.end());
        }
    }
    save.btn_num = static_cast<uint8_t>(d.save_button_count);
    std::copy(d.save_buttons.begin(), d.save_buttons.end(), std::begin(save.btn));
    std::copy(d.save_values.begin(), d.save_values.end(), std::begin(save.btn_val));
    save.button_id = d.save_button_id;
    save.mode = d.save_mode;
    save.mode_to_display = d.save_shown_mode;
    save.display_type = d.save_type;
    save.userdata = Ptr<void>(d.save_userdata);
    save.msg = d.save_message;
    save.list_title = d.save_list_title;
    save.bar_percent = d.save_percent;
    save.slot_list_size = d.save_list_size;
    save.list_style = d.save_list_style;
    save.selected_save = d.save_selected;
    save.has_progress_bar = d.save_progress;
    save.draw_info_window = d.save_info_window;

    // The render thread looks at these without the lock: last.
    live.result = static_cast<SceCommonDialogResult>(d.result);
    live.substatus = static_cast<SceCommonDialogStatus>(d.substatus);
    live.status = static_cast<SceCommonDialogStatus>(d.status);
    live.type = static_cast<DialogType>(d.type);
}

void capture_keyboard(EmuEnvState &emuenv, ServicesSnapshot::Keyboard &k) {
    auto &ime = emuenv.ime;
    const std::lock_guard<std::mutex> lock(ime.mutex);
    k.open = ime.state;
    k.edit = { ime.edit_text.preeditIndex, ime.edit_text.preeditLength, ime.edit_text.caretIndex, ime.edit_text.str.address(),
        ime.edit_text.editIndex, static_cast<uint32_t>(ime.edit_text.editLengthChange) };
    k.sdk = ime.param.sdkVersion;
    k.method = ime.param.inputMethod;
    k.languages = ime.param.supportedLanguages;
    k.forced = ime.param.languagesForced;
    k.type = ime.param.type;
    k.option = ime.param.option;
    k.work = ime.param.work.address();
    k.arg = ime.param.arg.address();
    k.handler = ime.param.handler.address();
    k.filter = ime.param.filter.address();
    k.initial_text = ime.param.initialText.address();
    k.max_length = ime.param.maxTextLength;
    k.buffer = ime.param.inputTextBuffer.address();
    k.enter = ime.param.enterLabel;
    k.enter_label = ime.enter_label;
    k.text.assign(ime.str.begin(), ime.str.end());
    k.caps = ime.caps_level;
    k.caret = ime.caretIndex;
    k.event = ime.event_id;
    k.open_pending = ime.open_event_pending;
    k.close_pending = ime.close_event_pending;
}

void restore_keyboard(EmuEnvState &emuenv, const ServicesSnapshot::Keyboard &k) {
    auto &ime = emuenv.ime;
    const std::lock_guard<std::mutex> lock(ime.mutex);
    ime.deinit();
    ime.edit_text.preeditIndex = k.edit[0];
    ime.edit_text.preeditLength = k.edit[1];
    ime.edit_text.caretIndex = k.edit[2];
    ime.edit_text.str = Ptr<SceWChar16>(k.edit[3]);
    ime.edit_text.editIndex = k.edit[4];
    ime.edit_text.editLengthChange = static_cast<SceInt32>(k.edit[5]);
    ime.param.sdkVersion = k.sdk;
    ime.param.inputMethod = k.method;
    ime.param.supportedLanguages = k.languages;
    ime.param.languagesForced = static_cast<SceBool>(k.forced);
    ime.param.type = k.type;
    ime.param.option = k.option;
    ime.param.work = Ptr<void>(k.work);
    ime.param.arg = Ptr<void>(k.arg);
    ime.param.handler = Ptr<void>(k.handler);
    ime.param.filter = Ptr<void>(k.filter);
    ime.param.initialText = Ptr<SceWChar16>(k.initial_text);
    ime.param.maxTextLength = k.max_length;
    ime.param.inputTextBuffer = Ptr<SceWChar16>(k.buffer);
    ime.param.enterLabel = static_cast<SceUChar8>(k.enter);
    ime.enter_label = k.enter_label;
    ime.str.assign(k.text.begin(), k.text.end());
    ime.caps_level = k.caps;
    ime.caretIndex = std::min<uint32_t>(k.caret, static_cast<uint32_t>(ime.str.size()));
    ime.event_id = k.event;
    ime.open_event_pending = k.open_pending;
    ime.close_event_pending = k.close_pending;
    ime.state = k.open;
}

void show_keyboard(EmuEnvState &emuenv) {
#ifdef __ANDROID__
    const bool wanted = emuenv.ime.state
        || (emuenv.common_dialog.type == IME_DIALOG && emuenv.common_dialog.status == SCE_COMMON_DIALOG_STATUS_RUNNING);
    ime::set_keyboard_active(wanted);
    if (wanted)
        ime::notify_ime_state_changed();
#endif
}

} // namespace

void capture_services(EmuEnvState &emuenv, ServicesSnapshot &s) {
    s = {};
    s.present = true;
    {
        const std::lock_guard<std::mutex> lock(emuenv.kernel.mutex);
        for (const auto &[id, thread] : emuenv.kernel.threads)
            s.threads.push_back({ id, thread->init_priority, static_cast<int32_t>(thread->init_affinity_mask) });
        for (const auto &[id, flag] : emuenv.kernel.eventflags)
            s.event_flags.push_back({ id, static_cast<uint32_t>(flag->init_flags) });
        for (const auto &[id, extra] : emuenv.kernel.sysmodule_extra_loads)
            s.module_loads.push_back({ static_cast<uint32_t>(id), extra });
    }
    {
        const std::lock_guard<std::mutex> lock(emuenv.io.file_mutex);
        for (const auto &[fd, dir] : emuenv.io.dir_entries)
            s.directories.push_back({ fd, dir.entries_read() });
    }
    {
        auto &live = emuenv.app.services;
        const std::lock_guard<std::mutex> lock(live.mutex);
        s.app = { live.apputil_inited, live.start_event_waiting, live.photo_mounted, live.music_mounted, live.bgm_port_acquired,
            live.screenshot_enabled, live.screenshot_param_set, live.screenshot_photo_title, live.screenshot_game_title,
            live.screenshot_game_comment, live.screenshot_overlay_path, live.screenshot_overlay_x, live.screenshot_overlay_y };
    }
    capture_dialog(emuenv, s.dialog);
    capture_keyboard(emuenv, s.keyboard);
    {
        auto &live = emuenv.audio.in_port;
        const std::lock_guard<std::mutex> lock(live.capture_mutex);
        for (int slot = 0; slot < ecv_audio_in::kPortSlots; ++slot)
            if (live.ports.is_open(slot))
                s.microphone.ports.push_back({ slot, live.slot[slot].len_bytes, live.slot[slot].freq });
        s.microphone.gain = live.guest_mic_gain;
        s.microphone.input = live.guest_input;
    }
    {
        const std::lock_guard<std::mutex> lock(emuenv.netctl.mutex);
        auto &n = s.net;
        n.inited = emuenv.net.inited;
        n.next_id = emuenv.net.next_id;
        n.next_epoll_id = emuenv.net.next_epoll_id;
        n.resolver_id = emuenv.net.resolver_id;
        n.memory_size = emuenv.net.init_memory_size;
        for (const auto &[id, _] : emuenv.net.epolls)
            n.epolls.push_back(id);
        const auto ctl = emuenv.netctl.model.save();
        n.ctl_inited = ctl.inited;
        for (const auto &handler : ctl.inet) n.ctl_inet.push_back({ handler.pc, handler.arg });
        for (const auto &handler : ctl.adhoc) n.ctl_adhoc.push_back({ handler.pc, handler.arg });
        n.ctl_inet_event = ctl.inet_event;
        n.ctl_adhoc_event = ctl.adhoc_event;
        n.ctl_adhoc_notified = ctl.adhoc_notified;
    }
    {
        auto &live = emuenv.http;
        const std::lock_guard<std::mutex> lock(live.mutex);
        s.http.inited = live.inited;
        s.http.ssl_inited = live.sslInited;
        s.http.header_size = live.defaultResponseHeaderSize;
        s.http.next_id = live.next_id;
        s.http.ssl_flags = live.defaultSslFlags;
        for (const auto &[id, t] : live.templates)
            s.http.templates.push_back({ id, t.userAgent, static_cast<int32_t>(t.httpVersion), static_cast<int32_t>(t.autoProxyConf), t.timeouts.resolve_us,
                t.timeouts.connect_us, t.timeouts.send_us, t.timeouts.recv_us, t.sslFlags, t.timeouts.resolve_retry, t.autoRedirect });
    }
    {
        const std::scoped_lock lock(emuenv.np.mutex, emuenv.np.trophy_state.access_mutex);
        s.np.trophy_inited = emuenv.np.trophy_state.inited;
        for (const auto &context : emuenv.np.trophy_state.contexts) {
            ServicesSnapshot::TrophyContext saved;
            static_assert(sizeof(context.comm_id) == sizeof(saved.comm_id));
            std::memcpy(saved.comm_id.data(), &context.comm_id, sizeof(context.comm_id));
            saved.valid = context.valid;
            saved.lang = context.lang;
            saved.file = context.trophy_file_stream;
            s.np.trophies.push_back(saved);
        }
        const auto &o = emuenv.np.offline;
        s.np.basic_inited = o.basic_inited;
        s.np.activity_inited = o.activity_inited;
        s.np.score_inited = o.score.inited;
        for (const auto &[now, saved] : { std::pair{ &o.score, &s.np_score }, std::pair{ &o.tus, &s.np_tus },
                 std::pair{ &o.lookup, &s.np_lookup }, std::pair{ &o.word_filter, &s.np_word_filter } })
            *saved = { now->inited, now->next_id, now->contexts, now->requests };
        s.np.commerce2_inited = o.store.inited;
        s.np.basic_pc = o.basic_handler_pc;
        s.np.basic_arg = o.basic_handler_arg;
        s.np.commerce2_next = o.store.next_context;
        s.np.commerce2.assign(o.store.contexts.begin(), o.store.contexts.end());
        s.store_next_request = o.store.next_request;
        s.voice = o.voice;
        for (const auto &request : o.store.requests)
            s.store_requests.push_back({ request.id, request.aborted });
        s.np.auth_next = o.auth_next_request_id;
        for (const auto &request : o.auth_requests)
            s.np.auth.push_back({ request.id, request.callback, request.arg });
    }
    {
        const std::lock_guard<std::mutex> lock(emuenv.kernel.mutex);
        for (const auto &[uid, block] : emuenv.kernel.codec_blocks)
            for (const auto &[start, size] : block.parts)
                s.codec_parts.push_back({ uid, start, size });
    }
    s.power_callbacks = saved_services::power_callbacks(emuenv);
    s.shared_screen = saved_services::shared_screen(emuenv);
}

void close_services(EmuEnvState &emuenv, const ServicesSnapshot &s) {
    emuenv.common_dialog.deinit();
    {
        const std::lock_guard<std::mutex> lock(emuenv.ime.mutex);
        emuenv.ime.deinit();
    }
    if (emuenv.renderer)
        emuenv.renderer->drop_dialog_overlay();
    if (!s.present)
        return; // an older state says nothing about the others: they stay as the running game left them
    audio_in_close_all(emuenv.audio.in_port);
    emuenv.net.abort_all();
    emuenv.netctl.deinit();
    emuenv.net.deinit();
    emuenv.http.deinit();
    const std::lock_guard<std::mutex> lock(emuenv.np.trophy_state.access_mutex);
    emuenv.np.trophy_state.contexts.clear();
}

void restore_services(EmuEnvState &emuenv, const ServicesSnapshot &s) {
    if (!s.present) {
        show_keyboard(emuenv);
        return;
    }
    {
        auto &live = emuenv.app.services;
        const std::lock_guard<std::mutex> lock(live.mutex);
        live.apputil_inited = s.app.apputil_inited;
        live.start_event_waiting = s.app.start_event_waiting;
        live.photo_mounted = s.app.photo_mounted;
        live.music_mounted = s.app.music_mounted;
        live.bgm_port_acquired = s.app.bgm_port_acquired;
        live.screenshot_enabled = s.app.screenshot_enabled;
        live.screenshot_param_set = s.app.screenshot_param_set;
        live.screenshot_photo_title = s.app.photo_title;
        live.screenshot_game_title = s.app.game_title;
        live.screenshot_game_comment = s.app.game_comment;
        live.screenshot_overlay_path = s.app.overlay_path;
        live.screenshot_overlay_x = s.app.overlay_x;
        live.screenshot_overlay_y = s.app.overlay_y;
    }
    restore_keyboard(emuenv, s.keyboard);
    restore_dialog(emuenv, s.dialog);
    show_keyboard(emuenv);

    for (const auto &port : s.microphone.ports)
        audio_in_restore_port(emuenv.audio.in_port, port.slot, port.len_bytes, port.freq);
    emuenv.audio.in_port.guest_mic_gain = s.microphone.gain;
    emuenv.audio.in_port.guest_input = s.microphone.input;

    // The connections of the saved moment are gone for good, as after the console slept: their numbers are unknown, new ones follow on.
    emuenv.net.inited = s.net.inited;
    emuenv.net.next_id = s.net.next_id;
    emuenv.net.next_epoll_id = s.net.next_epoll_id;
    emuenv.net.resolver_id = s.net.resolver_id;
    emuenv.net.init_memory_size = s.net.memory_size;
    for (const int32_t id : s.net.epolls)
        emuenv.net.epolls.emplace(id, std::make_shared<Epoll>());
    netctl::Model::Saved ctl;
    ctl.inited = s.net.ctl_inited;
    for (size_t i = 0; i < std::min(s.net.ctl_inet.size(), ctl.inet.size()); ++i) ctl.inet[i] = { s.net.ctl_inet[i].pc, s.net.ctl_inet[i].arg };
    for (size_t i = 0; i < std::min(s.net.ctl_adhoc.size(), ctl.adhoc.size()); ++i) ctl.adhoc[i] = { s.net.ctl_adhoc[i].pc, s.net.ctl_adhoc[i].arg };
    ctl.inet_event = s.net.ctl_inet_event;
    ctl.adhoc_event = s.net.ctl_adhoc_event;
    ctl.adhoc_notified = s.net.ctl_adhoc_notified;
    saved_services::set_net_ctl(emuenv, ctl);

    {
        auto &live = emuenv.http;
        const std::lock_guard<std::mutex> lock(live.mutex);
        live.inited = s.http.inited;
        live.sslInited = s.http.ssl_inited;
        live.defaultResponseHeaderSize = s.http.header_size;
        live.next_id = s.http.next_id;
        live.defaultSslFlags = s.http.ssl_flags;
        for (const auto &t : s.http.templates) {
            SceTemplate restored{};
            restored.userAgent = t.agent;
            restored.httpVersion = static_cast<SceHttpVersion>(t.version);
            restored.autoProxyConf = static_cast<SceBool>(t.auto_proxy);
            restored.timeouts = { t.resolve_us, t.resolve_retry, t.connect_us, t.send_us, t.recv_us };
            restored.autoRedirect = t.auto_redirect;
            restored.sslFlags = t.ssl_flags;
            live.templates.emplace(t.id, std::move(restored));
        }
    }
    {
        const std::scoped_lock lock(emuenv.np.mutex, emuenv.np.trophy_state.access_mutex);
        emuenv.np.trophy_state.contexts.clear();
        for (const auto &t : s.np.trophies) {
            np::CommunicationID comm;
            std::memcpy(&comm, t.comm_id.data(), sizeof(comm));
            restore_trophy_context(emuenv.np, &emuenv.io, emuenv.vita_fs_path, comm, t.lang, t.valid, t.file);
        }
        emuenv.np.trophy_state.inited = s.np.trophy_inited;
        auto &o = emuenv.np.offline;
        o.basic_inited = s.np.basic_inited;
        o.activity_inited = s.np.activity_inited;
        for (const auto &[now, saved] : { std::pair{ &o.score, &s.np_score }, std::pair{ &o.tus, &s.np_tus },
                 std::pair{ &o.lookup, &s.np_lookup }, std::pair{ &o.word_filter, &s.np_word_filter } }) {
            now->inited = saved->inited;
            now->next_id = std::max(saved->next_id, 1);
            now->contexts = saved->contexts;
            now->requests = saved->requests;
        }
        o.score.inited = s.np.score_inited; // saves of 0.3.4 know no more than that
        o.voice = s.voice;
        o.store = {};
        o.store.inited = s.np.commerce2_inited;
        o.basic_handler_pc = s.np.basic_pc;
        o.basic_handler_arg = s.np.basic_arg;
        o.store.next_context = std::clamp(s.np.commerce2_next, 1u, 0xFFFFu);
        o.store.contexts = { s.np.commerce2.begin(), s.np.commerce2.end() };
        o.store.next_request = std::clamp(s.store_next_request, 1u, 0xFFFFu);
        for (const auto &request : s.store_requests)
            o.store.requests.push_back({ request.id, request.aborted });
        o.auth_next_request_id = s.np.auth_next;
        o.auth_requests.clear();
        for (const auto &request : s.np.auth)
            o.auth_requests.push_back({ request.id, request.callback, request.arg });
    }
    {
        const std::lock_guard<std::mutex> lock(emuenv.kernel.mutex);
        for (const auto &part : s.codec_parts) // the blocks themselves came with the kernel
            if (const auto block = emuenv.kernel.codec_blocks.find(part.block); block != emuenv.kernel.codec_blocks.end())
                block->second.parts.insert_or_assign(part.start, part.size);
    }
    saved_services::set_shared_screen(emuenv, s.shared_screen);
}

void restore_kernel_starts(EmuEnvState &emuenv, const ServicesSnapshot &s) {
    if (s.present)
        saved_services::set_power_callbacks(emuenv, s.power_callbacks);
    const std::lock_guard<std::mutex> lock(emuenv.kernel.mutex);
    for (const auto &start : s.threads) {
        const auto thread = emuenv.kernel.threads.find(start.id);
        if (thread == emuenv.kernel.threads.end()) continue;
        thread->second->init_priority = start.priority;
        thread->second->init_affinity_mask = start.affinity;
    }
    for (const auto &start : s.event_flags) {
        const auto flag = emuenv.kernel.eventflags.find(start.id);
        if (flag != emuenv.kernel.eventflags.end())
            flag->second->init_flags = static_cast<int>(start.pattern);
    }
    for (const auto &loads : s.module_loads) {
        const auto id = static_cast<SceSysmoduleModuleId>(loads.id);
        if (loads.extra && emuenv.kernel.loaded_sysmodules.contains(id))
            emuenv.kernel.sysmodule_extra_loads[id] = loads.extra;
    }
    const std::lock_guard<std::mutex> files(emuenv.io.file_mutex);
    for (const auto &saved : s.directories) {
        const auto dir = emuenv.io.dir_entries.find(saved.fd);
        if (dir == emuenv.io.dir_entries.end()) continue;
        while (dir->second.entries_read() < saved.read && dir->second.get_dir_ptr())
            ;
    }
}

} // namespace emucorev::savestate
