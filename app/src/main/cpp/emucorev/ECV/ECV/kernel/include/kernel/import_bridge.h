// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace import_bridge {

// Where a module calls an import there are four ARM instructions. A copy made with Vitamin has some of them replaced (sceFiosInitialize and the
// calls next to it) by a way to the function of the copy:
//
//     movw r4, #low ; movt r4, #high ; ldr r4, [r4] ; bx r4
//
// r4 belongs to the caller: whoever called the import goes on with an address of the copy in it. Ultimate Marvel vs. Capcom 3 then wrote the
// language and the confirm button of the console into the code of another module and read zeros at the right place, so circle confirmed and
// cross cancelled. ip is the register a call may destroy on its way (the module's own imports use it for that), so the way goes through ip.
// Nothing can depend on the old value: a function that returns has to give r4 back as it was.

constexpr std::uint32_t IP = 12;

// The register such a way goes through, or 0 when the four instructions are something else.
constexpr std::uint32_t bridge_register(std::uint32_t movw, std::uint32_t movt, std::uint32_t ldr, std::uint32_t bx) {
    const std::uint32_t reg = bx & 0xF;
    const std::uint32_t destination = reg << 12;
    if (bx != (0xE12FFF10u | reg) || ldr != (0xE5900000u | (reg << 16) | destination))
        return 0;
    if ((movw & 0xFFF0F000u) != (0xE3000000u | destination) || (movt & 0xFFF0F000u) != (0xE3400000u | destination))
        return 0;
    return reg;
}

// Sends the ways that destroy a register of the caller (r4 to r11) through ip. Returns how many there were.
inline std::size_t spare_registers_of_caller(std::span<std::uint32_t> code) {
    std::size_t repaired = 0;
    for (std::size_t i = 3; i < code.size(); i++) {
        if ((code[i] & 0xFFFFFFF0u) != 0xE12FFF10u)
            continue;
        const std::uint32_t reg = bridge_register(code[i - 3], code[i - 2], code[i - 1], code[i]);
        if (reg < 4 || reg > 11)
            continue;
        code[i - 3] = (code[i - 3] & 0xFFFF0FFFu) | (IP << 12);
        code[i - 2] = (code[i - 2] & 0xFFFF0FFFu) | (IP << 12);
        code[i - 1] = 0xE5900000u | (IP << 16) | (IP << 12);
        code[i] = 0xE12FFF10u | IP;
        repaired++;
    }
    return repaired;
}

} // namespace import_bridge
