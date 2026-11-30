# SPDX-License-Identifier: GPL-3.0-only
# The band on the host (firmware/src/seq.h, dinghy.c's SEQ): tests/scripts/seq.txt summons a monster, a Drummer and
# a Drone, enters the drums by hand on the starter kit, puts the monster on track 1, records three notes with REC
# over a MIDI clock at 120 BPM, gives the drum track to the Drummer, stops. Here, from the app's own trace:
#   - every 16th falls on its place in our beat (a quarter / 4), and our beats on the master's quarters;
#   - every hit starts on the frame of its 16th (the block is rendered up to it, not to the block's start);
#   - the drums play what was entered, track 1 what was entered and recorded (quantized to the nearest 16th, the
#     one played ahead not played twice);
#   - the slot is saved once the transport stops, and the sound is not silent.
# Then tests/scripts/tracks.txt, a track's own page: the drum grid (white keys a step in the row, black keys the
# row, KNOB 4 a hit LOUD) and a monster's piano roll (the keys at the cursor, START moves a note, LENGTH, VEL): what
# plays is what was put there, at its velocity, a note's gate as long as its length less half a 16th.
#   python3 tests/seq_test.py          (from the repo root; builds its own host app into build/host)
import struct, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "build/host"
FS = 44100.0
TRACE = "TRACE(k,a,b)=printf(\"%c %u %u\\n\",(k),(unsigned)(a),(unsigned)(b))"
START_MS, BPM = 28500, 120
fails = 0


def check(ok, what):
    global fails
    print(f"seq: {what:<76} {'ok' if ok else 'FAIL'}")
    fails += not ok


def run(exe, script, name):
    """the app's trace: 16ths (step, frame), hits (track, what, frame, vel), gates closing (track, frame), beats"""
    out = subprocess.run([str(exe), str(OUT / name), str(ROOT / script)], capture_output=True, text=True, check=True).stdout
    steps, hits, offs, beats, saved = [], [], [], {}, []
    for line in out.splitlines():
        f = line.split()
        if len(f) == 3 and f[0] in "SHB" and f[1].isdigit():
            a, b = int(f[1]), int(f[2])
            if f[0] == "S":
                steps.append((a, b))
            elif f[0] == "H":
                if a >> 16 == 0 or a & 255:
                    hits.append((a >> 16, a & 255, b, a >> 8 & 255))
                else:                           # a monster track's gate closing
                    offs.append((a >> 16, b))
            else:
                beats.setdefault(a, b)
        elif "slot 0 saved" in line:
            saved.append(int(f[0]))
    return steps, hits, offs, beats, saved


def heard(steps, hits, track, step_from, step_to, vel=False):
    """what a track played on each step (0..15) of the 16ths step_from..step_to"""
    sframes = {fr: i for i, (_, fr) in enumerate(steps)}
    res = {}
    for t, what, fr, v in hits:
        i = sframes.get(fr)
        if t == track and i is not None and step_from <= i < step_to:
            res.setdefault(i % 16, set()).add((what, v) if vel else what)
    return res


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    exe = OUT / "dinghy-seq"
    subprocess.run(["cc", "-O2", "-w", "-DDINGHY_HOST", "-D" + TRACE, '-DAPP_VER="test"', "-I" + str(ROOT / "firmware/hal"),
                    "-I" + str(ROOT / "firmware/src"), "-I" + str(ROOT / "firmware/gen"),
                    "-o", str(exe), str(ROOT / "firmware/src/dinghy.c")], check=True)
    steps, hits, offs, beats, saved = run(exe, "tests/scripts/seq.txt", "seq-test")

    # the 16ths: numbered from the start, each on its quarter's place
    check(len(steps) > 60 and all(s == i % 16 for i, (s, _) in enumerate(steps)), f"{len(steps)} 16ths, in order, round the 16 steps")
    frame_of = [fr for _, fr in steps]
    on_beat = all(0 <= frame_of[4 * k] - beats[k] < 16 for k in beats if 4 * k < len(frame_of))
    check(on_beat, "every 4th 16th falls on our beat (within the clock's 16-frame step)")
    q_ok = True
    for k in sorted(beats):
        if k + 1 not in beats or 4 * k + 4 > len(frame_of):
            continue
        q = beats[k + 1] - beats[k]
        for j in range(1, 4):
            q_ok &= abs(frame_of[4 * k + j] - beats[k] - j * q / 4) <= 16
    check(q_ok, "the 16ths between the beats: a quarter of it apart (within 16 frames)")
    q_ms = 60000.0 / BPM
    errs = [beats[k] * 1000.0 / FS - (START_MS + k * q_ms) for k in sorted(beats)]
    tail = errs[4:]
    print(f"      our beats against the master's quarters: {min(tail):+.1f} .. {max(tail):+.1f} ms (after the first 4)")
    check(len(tail) > 8 and max(tail) - min(tail) <= 10 and abs(tail[-1] - tail[0]) <= 6,
          "our beats stay on the master's quarters (MIDI clock, 120 BPM)")
    # the hits on their 16th's frame
    sframes = {fr: i for i, (_, fr) in enumerate(steps)}
    check(hits and all(fr in sframes for _, _, fr, _ in hits),
          f"{len(hits)} hits, each on the frame of its 16th")

    def at(track, step_from, step_to):
        return heard(steps, hits, track, step_from, step_to)
    drums = at(0, 32, 48)
    want = {0: {0}, 2: {2}, 4: {0, 1}, 6: {2}, 8: {0}, 10: {2}, 12: {0, 1}, 14: {2}}
    check(drums == want, "the drums: kick 1 5 9 13, snare 5 13, hat 3 7 11 15, as entered")
    mon = at(1, 32, 48)
    check(mon == {0: {60}, 4: {64}, 8: {67}, 12: {71}},
          "track 1: C4 entered on 1; E4, G4, B4 recorded on 5, 9, 13 (B4 played early)")
    first = at(1, 0, 16)
    check(first.get(12) is None, "... the one played ahead was not played again as its 16th came")
    check(len(saved) == 1 and saved[0] > 36900, "the slot saved once the transport stopped")
    with open(OUT / "seq-test.wav", "rb") as w:
        data = w.read()[44:]
    n = len(data) // 2
    s = struct.unpack(f"<{n}h", data[: 2 * n])
    a, b = int(START_MS * FS / 1000) * 2, int(36000 * FS / 1000) * 2
    pk = max(abs(v) for v in s[a:b])
    check(pk > 6000 and pk < 32767, f"the band is heard, unclipped (peak {pk})")

    # a track's own page
    steps, hits, offs, beats, saved = run(exe, "tests/scripts/tracks.txt", "tracks-test")
    check(len(steps) >= 32, f"the track pages: PLAY on our own clock, {len(steps)} 16ths")
    d = heard(steps, hits, 0, 16, 32, vel=True)
    want = {0: {(0, 110)}, 2: {(2, 110)}, 4: {(0, 110), (1, 110)}, 6: {(2, 110)}, 8: {(0, 110)}, 10: {(2, 110)},
            12: {(0, 110), (1, 127)}, 14: {(2, 110)}}
    check(d == want, "the drum grid: kick, hat, snare as the keys put them; the snare on 13 LOUD (127)")
    m = heard(steps, hits, 1, 16, 32, vel=True)
    check(m == {0: {(60, 100)}, 2: {(64, 100)}, 4: {(67, 80)}},
          "the piano roll: C4 on 1, E4 moved by START to 3, G4 on 5 at VEL 80 (the keys: 100)")
    sixteenth = (steps[17][1] - steps[16][1])
    gates = {}
    for t, what, fr, v in hits:
        if t == 1:
            nxt = [o for tt, o in offs if tt == 1 and o > fr]
            if nxt:
                gates.setdefault(what, round((nxt[0] - fr) / sixteenth, 2))
    print(f"      the gates, in 16ths: {gates}")
    check(abs(gates.get(60, 0) - 0.5) < 0.02 and abs(gates.get(67, 0) - 3.5) < 0.02,
          "a note's gate: LENGTH 1 half a 16th, LENGTH 4 three and a half")
    print("seq: all ok" if not fails else f"seq: {fails} FAILED")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
