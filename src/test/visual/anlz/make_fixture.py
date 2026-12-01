#!/usr/bin/env python3
"""Writes rekordbox ANLZ .DAT files for the scenarios that need a rekordbox grid.

beatgrid_90.DAT is a PQTZ beat grid at 90 BPM over the first 30 s, from
0.5 s: far enough from whatever Bite DJ's analyzer finds in ../sine-30.wav
that the two grids' bars land in visibly different places.

beatgrid_90_bar3.DAT is the same grid, but rekordbox starts it on the third
beat of a bar, so its first bar line is the grid's third beat, not its first.

annotated_cues.DAT is beatgrid_90.DAT plus PCO2 hot cues and memory cues the
way rekordbox exports them from an nxs2-era collection: colours and comments.
Some carry a comment (shown in place of the slot name), one does not (keeps
its slot name), and one comment is too long for a pad or a mark label.

The layout follows lib/rekordbox-metadata/rekordbox_anlz.ksy (big endian): a
0x1c-byte PMAI header, then one section per tag. Run from this directory to
regenerate the files.
"""

import struct


def section(fourcc, body):
    return fourcc + struct.pack(">II", 12, 12 + len(body)) + body


def beat_grid(bpm, first_ms, length_ms, first_beat_number=1):
    beat_ms = 60000.0 / bpm
    times = []
    t = float(first_ms)
    while t < length_ms:
        times.append(round(t))
        t += beat_ms
    body = struct.pack(">III", 0, 0x80000, len(times))
    for i, time_ms in enumerate(times):
        body += struct.pack(">HHI", (i + first_beat_number - 1) % 4 + 1, round(bpm * 100), time_ms)
    return section(b"PQTZ", body)


HOT_CUES, MEMORY_CUES = 1, 0
CUE, LOOP = 1, 2


def cue_entry(hot_cue, type_, time_ms, loop_ms=0, comment="", rgb=(0, 0, 0)):
    """One PCP2 entry: 40 fixed bytes, the UTF-16BE comment with its length,
    then the four colour bytes (len_entry must be exact: the parser gates the
    tail fields on it)."""
    text = (comment + "\0").encode("utf-16-be") if comment else b""
    entry = b"PCP2" + struct.pack(">III", 0x10, 48 + len(text), hot_cue)
    entry += bytes([type_]) + bytes(3) + struct.pack(">II", time_ms, loop_ms)
    entry += bytes(8) + struct.pack(">HH", 0, 0)
    entry += struct.pack(">I", len(text)) + text
    entry += bytes([0]) + bytes(rgb)
    return entry


def cue_list(list_type, entries):
    return section(b"PCO2", struct.pack(">IH", list_type, len(entries)) + bytes(2)
                   + b"".join(entries))


def anlz(*sections):
    data = b"".join(sections)
    header = b"PMAI" + struct.pack(">II", 0x1C, 0x1C + len(data))
    return header.ljust(0x1C, b"\0") + data


with open("beatgrid_90.DAT", "wb") as f:
    f.write(anlz(beat_grid(90, 500, 30000)))

with open("beatgrid_90_bar3.DAT", "wb") as f:
    f.write(anlz(beat_grid(90, 500, 30000, first_beat_number=3)))

# On the 90 BPM grid, so every cue lands on a downbeat (0.5 s + n * 2.667 s).
with open("annotated_cues.DAT", "wb") as f:
    f.write(anlz(
        beat_grid(90, 500, 30000),
        cue_list(HOT_CUES, [
            cue_entry(1, CUE, 8500, comment="DROP", rgb=(0xE6, 0x28, 0x28)),
            cue_entry(2, CUE, 13833, rgb=(0x30, 0x5A, 0xFF)),
            cue_entry(3, LOOP, 3167, 5833, comment="Vocal loop", rgb=(0x10, 0xB4, 0x30)),
            cue_entry(4, CUE, 19167, comment="Breakdown into the long build",
                      rgb=(0xB4, 0x32, 0xFF)),
        ]),
        cue_list(MEMORY_CUES, [
            cue_entry(0, CUE, 500, comment="Mix in"),
            cue_entry(0, CUE, 24500, comment="Out"),
        ])))
