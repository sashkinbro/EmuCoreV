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

#pragma once

#include <algorithm>
#include <bit>
#include <cstdint>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace renderer {

// Which vertex program will a fragment program be drawn with, when the game does not say? Both exist long before the first draw (the
// game makes them while it loads), and a pair the driver has not seen stops the picture for the time of its compile.
//
// What is known: a fragment program can only be drawn with a vertex program that writes everything it reads, and that mostly writes
// nothing more; fragment programs with the same inputs share their vertex programs; a fragment program nearly always has one partner,
// whatever its blending is. Every draw teaches (on_drawn), so the guesses get better while the game runs.
//
// An id names a program with its state (blending, attribute layout), a code the shader alone.
class PairGuess {
public:
    struct Pair {
        uint64_t fragment_id = 0;
        uint64_t vertex_id = 0;
        bool operator==(const Pair &) const = default;
    };
    static constexpr size_t max_guesses = 8; // vertex programs tried for one fragment program
    static constexpr size_t max_total = 6000; // in one session

    // How many guesses are worth their work: a game whose pairs cannot be guessed (Need for Speed: 2 of 627 were drawn) only heats the
    // device, so every guess the game has drawn pays for the next ones.
    static constexpr size_t allowance(size_t drawn) { return std::min<size_t>(max_total, 128 + drawn * 32); }

    // address: of the program in guest memory, 0 for one that is only known from an earlier session
    // inputs, outputs: varying locations (bit 0 = position, bit 14 = point size: no input of a fragment program asks for them)
    // named_vertex: the code of the vertex program the game named, 0 for none (the pair is built without a guess then)
    void on_fragment(uint64_t id, uint64_t code, uint32_t inputs, uint32_t address, uint64_t named_vertex) {
        const std::lock_guard<std::mutex> lock(mutex);
        if (named_vertex) {
            teach_locked(code, inputs & varyings, named_vertex);
            settled.insert(id);
        }
        const auto [it, added] = fragments.try_emplace(id, Fragment{ code, inputs & varyings, address, ++order, {}, 0 });
        if (added)
            changes++;
        else if (address)
            it->second.address = address; // known from an earlier session so far
    }

    void on_vertex(uint64_t id, uint64_t code, uint32_t outputs, uint32_t address) {
        const std::lock_guard<std::mutex> lock(mutex);
        const auto [it, added] = vertices.try_emplace(id, Vertex{ code, outputs & varyings, address });
        if (added)
            changes++;
        else if (address)
            it->second.address = address;
    }

    void on_fragment_released(uint64_t id) {
        const std::lock_guard<std::mutex> lock(mutex);
        fragments.erase(id);
    }

    void on_vertex_released(uint64_t id) {
        const std::lock_guard<std::mutex> lock(mutex);
        vertices.erase(id);
    }

    // The game drew with this pair, or the list of an earlier session names it: nothing is left to guess for this fragment program.
    // True when there is something new to guess from it.
    bool on_drawn(const Pair &pair) {
        const std::lock_guard<std::mutex> lock(mutex);
        settled.insert(pair.fragment_id);
        const auto fragment = fragments.find(pair.fragment_id);
        const auto vertex = vertices.find(pair.vertex_id);
        if (fragment == fragments.end() || vertex == vertices.end() || !teach_locked(fragment->second.code, fragment->second.inputs, vertex->second.code))
            return false;
        changes++;
        return true;
    }

    // Is there anything next() may still find?
    // drawn: guesses of this session that the game has drawn
    bool left(size_t drawn = max_total) {
        const std::lock_guard<std::mutex> lock(mutex);
        return given < allowance(drawn) && std::ranges::any_of(fragments, [&](const auto &entry) { return open_locked(entry.first, entry.second); });
    }

    // The most promising pair that was not given out yet. All fragment programs get their first guess before any gets its second; the
    // newest programs come first: they belong to what the game loads now.
    std::optional<Pair> next(size_t drawn = max_total) {
        const std::lock_guard<std::mutex> lock(mutex);
        while (given < allowance(drawn)) {
            Fragment *chosen = nullptr;
            uint64_t chosen_id = 0;
            for (auto &[id, fragment] : fragments) {
                if (!open_locked(id, fragment))
                    continue;
                if (!chosen || fragment.tried.size() < chosen->tried.size() || (fragment.tried.size() == chosen->tried.size() && fragment.order > chosen->order)) {
                    chosen = &fragment;
                    chosen_id = id;
                }
            }
            if (!chosen)
                return std::nullopt;
            if (const std::optional<uint64_t> vertex_id = best_vertex_locked(*chosen)) {
                chosen->tried.push_back(*vertex_id);
                given++;
                return Pair{ chosen_id, *vertex_id };
            }
            chosen->nothing_at = changes; // asked again when a program or a draw is new
        }
        return std::nullopt;
    }

    void clear() {
        const std::lock_guard<std::mutex> lock(mutex);
        fragments.clear();
        vertices.clear();
        settled.clear();
        partners.clear();
        partner_of.clear();
        order = 0;
        changes = 1;
        given = 0;
    }

private:
    static constexpr uint32_t varyings = 0x3FFEu; // locations 1..13

    struct Fragment {
        uint64_t code = 0;
        uint32_t inputs = 0;
        uint32_t address = 0;
        uint64_t order = 0;
        std::vector<uint64_t> tried;
        uint64_t nothing_at = 0; // value of changes when no vertex program was left for it
    };
    struct Vertex {
        uint64_t code = 0;
        uint32_t outputs = 0;
        uint32_t address = 0;
    };

    bool open_locked(uint64_t id, const Fragment &fragment) const {
        return fragment.nothing_at != changes && fragment.tried.size() < max_guesses && !settled.contains(id);
    }

    // true: something new
    bool teach_locked(uint64_t fragment_code, uint32_t inputs, uint64_t vertex_code) {
        if (!partner_of[fragment_code].insert(vertex_code).second)
            return false;
        partners[inputs][vertex_code]++;
        return true;
    }

    std::optional<uint64_t> best_vertex_locked(const Fragment &fragment) const {
        const auto known = partner_of.find(fragment.code);
        const auto common = partners.find(fragment.inputs);
        std::optional<uint64_t> best;
        uint64_t best_cost = 0;
        for (const auto &[id, vertex] : vertices) {
            if (std::ranges::find(fragment.tried, id) != fragment.tried.end())
                continue;
            // the same shader with another blending: its partner is known
            if (known != partner_of.end() ? !known->second.contains(vertex.code) : (fragment.inputs & ~vertex.outputs) != 0)
                continue;
            uint32_t uses = 0;
            if (common != partners.end()) {
                if (const auto it = common->second.find(vertex.code); it != common->second.end())
                    uses = std::min<uint32_t>(it->second, 255);
            }
            const uint64_t unread = static_cast<uint64_t>(std::popcount(vertex.outputs & ~fragment.inputs));
            const uint32_t distance = !fragment.address || !vertex.address ? 0xFFFFFFFFu : fragment.address > vertex.address ? fragment.address - vertex.address : vertex.address - fragment.address;
            const uint64_t cost = static_cast<uint64_t>(255 - uses) << 48 | unread << 40 | distance;
            if (!best || cost < best_cost || (cost == best_cost && id < *best)) {
                best = id;
                best_cost = cost;
            }
        }
        return best;
    }

    std::mutex mutex;
    std::unordered_map<uint64_t, Fragment> fragments; // by id
    std::unordered_map<uint64_t, Vertex> vertices; // by id
    std::unordered_set<uint64_t> settled; // ids of fragment programs with a known pair
    std::unordered_map<uint64_t, std::unordered_set<uint64_t>> partner_of; // code of a fragment program -> codes of its vertex programs
    std::unordered_map<uint32_t, std::unordered_map<uint64_t, uint32_t>> partners; // inputs -> code of a vertex program -> fragment programs it was drawn with
    uint64_t order = 0;
    uint64_t changes = 1;
    size_t given = 0;
};

} // namespace renderer
