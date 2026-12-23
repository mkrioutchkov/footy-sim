#pragma once
// ── replay_out.h ── --replay-out FILE: the match viewer's data, written by the engine itself.
//
// The viewer (web/frontend/public/viewer.html) draws compact keyframes about 80ms apart plus the
// full event log. That JSON used to be derived afterwards from a --trace file by
// tools/replay/export_match.py: ~700 MB of trace for a 90' match, then a two-minute Python pass,
// then a second --summary run for the roster. The engine has all of it in hand while it runs, so
// it writes the same document directly, in the same run as anything else (--frame-sample, --live).
// The shape is export_match.py's, which stays for turning an existing trace into a replay.
//
// Output-only: it reads the engine and never writes to it, draws no rng, and changes nothing that
// tools/golden compares.
//
// A crashed or killed run leaves a truncated file. The document only becomes valid JSON in
// finish(), so a consumer must take the file after a clean exit (web/backend/match/viewer-data.ts
// does, and renames it into place).
#include "engine.h"
#include "nlohmann/json.hpp"
#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <string>

class ReplayWriter {
public:
    bool open(const std::string& path, int seed) {
        out.open(path, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out << "{\"seed\":" << seed << ",\"pitchW\":" << static_cast<int>(PITCH_W)
            << ",\"pitchH\":" << static_cast<int>(PITCH_H) << ",\"goalW\":" << static_cast<int>(GOAL_W)
            << ",\"stepMs\":" << static_cast<int>(REPLAY_STEP_MS) << ",\"frames\":[";
        return true;
    }
    [[nodiscard]] bool isOpen() const { return out.is_open(); }

    // The clubs' names, when the match spec has them; the exhibition sides have none.
    std::string homeName, awayName;

    void event(const GameEngine::VisualEvent& e, int teamId) {
        char buf[160];
        int n = std::snprintf(buf, sizeof buf, "%s{\"t\":%.0f,\"type\":\"%s\",\"x\":%.1f,\"y\":%.1f,\"pid\":%d,\"team\":%d}",
                              events.empty() ? "" : ",", std::round(e.clockMs), e.type.c_str(), e.x, e.y, e.playerId, teamId);
        if (n > 0 && n < static_cast<int>(sizeof buf)) events.append(buf, n);
    }

    // Called every tick; keeps one frame per REPLAY_STEP_MS.
    void frame(const GameEngine& engine) {
        if (engine.state.clockMs < nextMs) return;
        nextMs = engine.state.clockMs + REPLAY_STEP_MS;
        write(engine);
    }

    void finish(const GameEngine& engine) {
        // The whistle tick is always kept, or the viewer can never reach its FULL TIME banner.
        if (std::round(engine.state.clockMs) != lastWrittenMs) write(engine);
        const nlohmann::json s = nlohmann::json::parse(engine.getJSON());
        nlohmann::json roster = nlohmann::json::array(), subs = nlohmann::json::array();
        for (const auto& p : s["players"])
            roster.push_back({{"id", p["id"]}, {"name", p["name"]}, {"role", p["role"]}, {"team", p["team"]}});
        // Both names: the roster is the END-of-match squad, so the man who went off is only here.
        for (const auto& b : s["substitutionLog"])
            subs.push_back({{"t", b["clockMs"]}, {"slot", b["slotId"]}, {"team", b["team"]}, {"out", b["outName"]}, {"in", b["inName"]}});
        const nlohmann::json fin = {{"hs", s["homeScore"]}, {"as", s["awayScore"]},
                                    {"shots", s["homeShots"].get<int>() + s["awayShots"].get<int>()},
                                    {"possHome", s["possessionPct"]}};
        out << "],\"events\":[" << events << "],\"tactics\":[" << tactics << "],\"roster\":" << roster.dump() << ",\"subs\":" << subs.dump()
            << (homeName.empty() || awayName.empty() ? "" : ",\"names\":" + nlohmann::json{{"home", homeName}, {"away", awayName}}.dump())
            << ",\"final\":" << fin.dump() << "}";
        out.close();
    }

private:
    std::ofstream out;
    std::string events;      // written after the frames; ~3,000 a match
    std::string tactics;     // [{"t":ms,"on":[...]}], one entry each time the instructions in force change
    std::string tacticsNow = "[]";
    double nextMs = 0.0, lastWrittenMs = -1.0;
    bool first = true;

    // Round-52: a man shown red walks off. The engine takes him out of the match in one tick by
    // parking him 40m beyond the touchline (parkOffPitch), which the viewer drew as a 50m jump.
    // Here, and only here, he walks from where he stood to the nearer touchline and out of view.
    struct Shown { double x = 0.0, y = 0.0; bool onPitch = false; };
    std::array<Shown, 22> shown{};

    static constexpr double OUT_OF_VIEW_PX = 400.0;   // as far out as parkOffPitch puts him

    // Where to draw this player now: changes x, y and facing only while he is walking off.
    void walkOff(const Player& p, double dtMs, double& x, double& y, double& facing) {
        Shown& s = shown[p.id];
        if (!p.sentOff || !s.onPitch) {
            s = {p.x, p.y, !p.sentOff};
            return;   // playing, or parked before the kick-off (a small-sided match)
        }
        const bool up = s.y < PITCH_H / 2.0;
        const double edge = up ? -OUT_OF_VIEW_PX : PITCH_H + OUT_OF_VIEW_PX;
        const double step = std::min(SENT_OFF_WALK_SPEED * dtMs / 1000.0, std::abs(edge - s.y));
        s.y += up ? -step : step;
        x = s.x;
        y = s.y;
        facing = std::atan2(up ? -1.0 : 1.0, 0.0);
    }

    void write(const GameEngine& engine) {
        const auto& st = engine.state;
        const auto& b = st.ball;
        const double dtMs = lastWrittenMs < 0.0 ? 0.0 : st.clockMs - lastWrittenMs;
        lastWrittenMs = std::round(st.clockMs);
        if (std::string now = engine.tacticsJSON(); now != tacticsNow) {
            tactics += (tactics.empty() ? "{\"t\":" : ",{\"t\":") + std::to_string(static_cast<long long>(lastWrittenMs)) + ",\"on\":" + now + "}";
            tacticsNow = std::move(now);
        }
        char buf[96];
        std::string line = first ? "" : ",";
        first = false;
        std::snprintf(buf, sizeof buf, "{\"t\":%.0f,\"b\":[%d,%d,%d,%d,%d],\"hs\":%d,\"as\":%d,\"p\":[", lastWrittenMs,
                      static_cast<int>(std::lround(b.x)), static_cast<int>(std::lround(b.y)), static_cast<int>(std::lround(b.z)),
                      b.controllerId, b.lastToucherId, st.homeScore, st.awayScore);
        line += buf;
        bool firstPlayer = true;
        for (const auto& p : st.players) {
            // renderFacing, not facing: the low-passed copy is the one meant to be drawn.
            double x = p.x, y = p.y, facing = engine.renderFacing[p.id];
            walkOff(p, dtMs, x, y, facing);
            std::snprintf(buf, sizeof buf, "%s%d,%d,%.2f", firstPlayer ? "" : ",", static_cast<int>(std::lround(x)),
                          static_cast<int>(std::lround(y)), facing);
            firstPlayer = false;
            line += buf;
        }
        out << line << "]}";
    }
};
