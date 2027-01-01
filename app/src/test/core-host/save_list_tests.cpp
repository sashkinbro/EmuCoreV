// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

// The system's list of saves: which slots a game may name, which row it opens on (dialog/save_list.h), what a dialog leaves for a quick save

#include <dialog/save_error.h>
#include <dialog/save_list.h>
#include <dialog/state.h>

#include <gtest/gtest.h>

#include <cstring>
#include <memory>
#include <new>

using save_list::focused_row;
using save_list::Row;

namespace {
SceDateTime day(const unsigned short month, const unsigned short day_of_month) {
    SceDateTime date{};
    date.year = 2026;
    date.month = month;
    date.day = day_of_month;
    return date;
}
}

// The firmware: "id below 256 or -1", anything else is an error of the parameters
TEST(SaveList, APlaceWithoutASlotIsNoError) {
    EXPECT_TRUE(save_list::slot_id_allowed(0));
    EXPECT_TRUE(save_list::slot_id_allowed(255));
    EXPECT_TRUE(save_list::slot_id_allowed(0xFFFFFFFF)); // Sorcery Saga: no list came up, no new game could be begun
    EXPECT_FALSE(save_list::slot_id_allowed(256));
    EXPECT_FALSE(save_list::slot_id_allowed(0xFFFFFFFE));
    EXPECT_FALSE(save_list::slot_id_allowed(0x80000000));
}

TEST(SaveList, OpensOnTheRowTheGameWishes) {
    const std::vector<Row> rows{
        { 10, false, {} }, { 11, true, day(5, 2) }, { 12, true, day(12, 30) }, { 13, true, day(1, 31) }, { 14, false, {} }, { 15, true, day(3, 3) }, { 16, false, {} }
    };
    EXPECT_EQ(focused_row(rows, SCE_SAVEDATA_DIALOG_FOCUS_POS_LISTHEAD, 0), 0);
    EXPECT_EQ(focused_row(rows, SCE_SAVEDATA_DIALOG_FOCUS_POS_LISTTAIL, 0), 6);
    EXPECT_EQ(focused_row(rows, SCE_SAVEDATA_DIALOG_FOCUS_POS_EMPTYHEAD, 0), 0);
    EXPECT_EQ(focused_row(rows, SCE_SAVEDATA_DIALOG_FOCUS_POS_EMPTYTAIL, 0), 6);
    EXPECT_EQ(focused_row(rows, SCE_SAVEDATA_DIALOG_FOCUS_POS_DATAHEAD, 0), 1);
    EXPECT_EQ(focused_row(rows, SCE_SAVEDATA_DIALOG_FOCUS_POS_DATATAIL, 0), 5);
    EXPECT_EQ(focused_row(rows, SCE_SAVEDATA_DIALOG_FOCUS_POS_DATALATEST, 0), 2);
    EXPECT_EQ(focused_row(rows, SCE_SAVEDATA_DIALOG_FOCUS_POS_DATAOLDEST, 0), 3);
    EXPECT_EQ(focused_row(rows, SCE_SAVEDATA_DIALOG_FOCUS_POS_ID, 14), 4);
}

TEST(SaveList, AWishNothingFulfilsOpensOnTheFirstRow) {
    const std::vector<Row> empty{ { 1, false, {} }, { 2, false, {} } };
    for (uint32_t wish = 4; wish < 12; wish++)
        EXPECT_EQ(focused_row(empty, wish, 99), 0) << wish;
    for (uint32_t wish = 0; wish < 12; wish++)
        EXPECT_EQ(focused_row({}, wish, 0), 0) << wish;
}

// A quick save writes every field of the dialogs. What held rubbish was read back as damaged, so no quick save could be made while a window of
// the system was open and no keyboard had been before it
TEST(DialogState, NothingInItIsLeftUnset) {
    struct Room {
        alignas(DialogState) unsigned char bytes[sizeof(DialogState)];
    };
    const auto room = std::make_unique<Room>();
    std::memset(room->bytes, 0xA5, sizeof(room->bytes));
    DialogState *const d = new (room->bytes) DialogState;
    unsigned char multiline, cancelable;
    std::memcpy(&multiline, &d->ime.multiline, 1);
    std::memcpy(&cancelable, &d->ime.cancelable, 1);
    EXPECT_EQ(multiline, 0);
    EXPECT_EQ(cancelable, 0);
    EXPECT_EQ(d->ime.max_length, 0u);
    EXPECT_EQ(d->ime.result, nullptr);
    EXPECT_EQ(d->ime.status, 0);
    EXPECT_EQ(d->msg.btn_num, 0);
    EXPECT_EQ(d->msg.mode, 0);
    EXPECT_EQ(d->trophy.tick, 0u);
    EXPECT_EQ(d->savedata.mode, 0u);
    EXPECT_EQ(d->savedata.list_style, 0u);
    EXPECT_EQ(d->savedata.focus_pos, 0u);
    d->~DialogState();
}

// Uncharted opens its dialog with "could not save" at once: it needs a text and a button, or it can never be closed
TEST(SaveError, HasItsTextAndItsButton) {
    const save_error::Texts texts{ "Could not save.", "Could not load.", "Could not delete.", "OK" };
    const auto window = std::make_unique<SavedataState>();
    window->mode_to_display = SCE_SAVEDATA_DIALOG_MODE_ERROR_CODE;
    window->display_type = SCE_SAVEDATA_DIALOG_TYPE_SAVE;
    window->has_progress_bar = true;
    save_error::fill(*window, static_cast<int32_t>(0x80100600), texts);
    EXPECT_EQ(window->mode_to_display, static_cast<uint32_t>(SCE_SAVEDATA_DIALOG_MODE_FIXED));
    EXPECT_FALSE(window->has_progress_bar);
    EXPECT_EQ(window->msg, "Could not save.\n(0x80100600)");
    ASSERT_EQ(window->btn_num, 1);
    EXPECT_EQ(window->btn[0], "OK");
    EXPECT_EQ(window->btn_val[0], static_cast<uint32_t>(SCE_SAVEDATA_DIALOG_BUTTON_ID_OK));

    EXPECT_EQ(save_error::text(SCE_SAVEDATA_DIALOG_TYPE_LOAD, 5, texts), "Could not load.\n(0x00000005)");
    EXPECT_EQ(save_error::text(SCE_SAVEDATA_DIALOG_TYPE_DELETE, -1, texts), "Could not delete.\n(0xFFFFFFFF)");
}
