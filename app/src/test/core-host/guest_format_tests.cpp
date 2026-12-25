// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.
#include <modules/mem_block_rules.h>
#include <modules/guest_format.h>

#include <gtest/gtest.h>

#include <cmath>
#include <deque>
#include <string>
#include <variant>

namespace {
// The values of a call in the order they were given; a word taken as a double or the other way round shows as an error.
struct Values {
    std::deque<std::variant<uint32_t, uint64_t, double, const char *>> list;
    const char *last = nullptr;
    template <typename T>
    T take() {
        EXPECT_FALSE(list.empty());
        const auto value = list.front();
        list.pop_front();
        EXPECT_TRUE(std::holds_alternative<T>(value));
        return std::holds_alternative<T>(value) ? std::get<T>(value) : T{};
    }
    uint32_t word() {
        if (!list.empty() && std::holds_alternative<const char *>(list.front())) {
            last = take<const char *>();
            return last ? 1 : 0;
        }
        return take<uint32_t>();
    }
    uint64_t dword() { return take<uint64_t>(); }
    double real() { return take<double>(); }
    const char *text(const uint32_t address) const { return address ? last : nullptr; }
};

std::string print(const char *format, std::initializer_list<std::variant<uint32_t, uint64_t, double, const char *>> values) {
    char buffer[2048];
    Values source{ values };
    const int length = guest_format::format(buffer, sizeof(buffer), format, source);
    EXPECT_TRUE(source.list.empty()) << format;
    EXPECT_EQ(std::strlen(buffer), static_cast<size_t>(length)) << format;
    return buffer;
}
uint32_t word(const int value) { return static_cast<uint32_t>(value); }
} // namespace

// These texts came from the console itself (program twin2 of the stand).
TEST(GuestFormat, PrintsWhatTheConsolePrints) {
    EXPECT_EQ(print("%d %i %u", { word(-5), 7u, 0xfffffff0u }), "-5 7 4294967280");
    EXPECT_EQ(print("%5d|%-5d|%05d|%+d", { 42u, 42u, 42u, 42u }), "   42|42   |00042|+42");
    EXPECT_EQ(print("%x %X %#x %08x", { 0xabcu, 0xabcu, 0xabcu, 0xabcu }), "abc ABC 0xabc 00000abc");
    EXPECT_EQ(print("%s|%10s|%-10s|%.2s", { "abc", "abc", "abc", "abc" }), "abc|       abc|abc       |ab");
    EXPECT_EQ(print("%llx %lld", { uint64_t{ 0x123456789abc }, static_cast<uint64_t>(-5ll) }), "123456789abc -5");
    EXPECT_EQ(print("%p", { 0x1234u }), "0x1234");
    EXPECT_EQ(print("%o %#o", { 8u, 8u }), "10 010");
    EXPECT_EQ(print("%.3f %f", { 1.5, 2.25 }), "1.500 2.250000");
    EXPECT_EQ(print("%*d|%.*s", { 6u, 42u, 2u, "abcd" }), "    42|ab");
    EXPECT_EQ(print("%hd %hhd", { 70000u, 300u }), "4464 44");
    EXPECT_EQ(print("%5.3d|% d", { 7u, 7u }), "  007| 7");
    EXPECT_EQ(print("%z %q", {}), "%q");
}

TEST(GuestFormat, HabitsOfTheConsole) {
    EXPECT_EQ(print("%.0f %.0f %.0f %.2f %5.1f|", { 2.5, 0.5, -1.5, 1.005, -0.04 }), "3 1 -2 1.00  -0.0|");
    EXPECT_EQ(print("%g %g %E %.3e %a", { 0.0001, 1234567.0, 1.0, 1.0, 1.0 }), "0.0001 1.23457e+06 1.000000E+00 1.000e+00 0x1p+0");
    EXPECT_EQ(print("%a %.1a %8a|", { 0.75, 1.0, 1.0 }), "0x1.8p-1 0x1.0p+0   0x1p+0|");
    EXPECT_EQ(print("%f %f", { HUGE_VAL, -HUGE_VAL }), "inf -inf");
    EXPECT_EQ(print("%p %8p|", { 0u, 0x12u }), "0x0     0x12|");
    EXPECT_EQ(print("%05s|", { "ab" }), "000ab|");
    EXPECT_EQ(print("%C %y%d %b", { 5u }), "C y5 b");
    EXPECT_EQ(print("%%5%d", { 4u }), "%54");
    EXPECT_EQ(print("a%", {}), "a");
    EXPECT_EQ(print("a%5", {}), "a");
    EXPECT_EQ(print("a%l", {}), "a");
    EXPECT_EQ(print("%i%n", { 1u, 2u }), "1");
    // a text that is not there is written and not counted
    char buffer[32];
    Values none{ { static_cast<const char *>(nullptr), static_cast<const char *>(nullptr) } };
    EXPECT_EQ(guest_format::format(buffer, sizeof(buffer), "%s|%5s", none), 1);
    EXPECT_STREQ(buffer, "(null)|(null)");
}

TEST(GuestFormat, LongAndSizeHaveFourBytes) {
    EXPECT_EQ(print("%ld %lu %lx %zu %td %d", { word(-1), 0xffffffffu, 0x80000000u, 5u, 6u, 7u }), "-1 4294967295 80000000 5 6 7");
}

TEST(GuestFormat, NumbersOfEverySize) {
    EXPECT_EQ(print("%lld %llu", { uint64_t{ 1 } << 63, ~uint64_t{ 0 } }), "-9223372036854775808 18446744073709551615");
    EXPECT_EQ(print("%f", { 1e10 }), "10000000000.000000");
    EXPECT_EQ(print("%05d|%.5d|%8.5d|%-05d|", { word(-3), word(-3), word(-3), 3u }), "-0003|-00003|  -00003|3    |");
    EXPECT_EQ(print("%.0d|%x|%#x|%#o", { 0u, 0u, 0u, 0u }), "|0|0|0");
    EXPECT_EQ(print("%*d|", { word(-4), 1u }), "1   |");
    EXPECT_EQ(print("%c%c%%", { uint32_t{ 'a' }, uint32_t{ 'b' } }), "ab%");
}

TEST(GuestFormat, ATextThatFillsTheBufferOfSceClibHasNoZero) {
    char buffer[8];
    Values none;
    std::memset(buffer, 'U', sizeof(buffer));
    EXPECT_EQ(guest_format::format(buffer, 4, "abcdef", none, guest_format::End::IfRoom), 6);
    EXPECT_EQ(std::string(buffer, 8), "abcdUUUU");
    std::memset(buffer, 'U', sizeof(buffer));
    EXPECT_EQ(guest_format::format(buffer, 4, "abcdef", none), 6);
    EXPECT_EQ(std::string(buffer, 8), std::string("abc\0UUUU", 8));
    std::memset(buffer, 'U', sizeof(buffer));
    EXPECT_EQ(guest_format::format(buffer, 0, "abc", none, guest_format::End::IfRoom), 3);
    EXPECT_EQ(buffer[0], 'U');
    EXPECT_EQ(guest_format::format(nullptr, 0, "abc", none), 3);
    EXPECT_EQ(guest_format::format(buffer, 8, "", none, guest_format::End::IfRoom), 0);
    EXPECT_EQ(buffer[0], 0);
}

// Uncharted and Tearaway, made with early SDKs, got no memory while only the newest size was taken
TEST(MemBlockRules, the_options_of_every_sdk_are_taken) {
    for (uint32_t size = 0; size <= 128; size++)
        EXPECT_EQ(mem_block_options_size_is_known(size), size == 20 || size == 56 || size == 60 || size == 64) << size;
}
