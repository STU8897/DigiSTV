#!/usr/bin/env python3
# DigiSTV read-only assets: screen texts, status table, speaker icon, sine table.
#
# Layout follows the other F4HWN overlay apps (see aprsrx / sstv gen_assets.py):
#   - UI texts come first, each padded to a multiple of 4 bytes. show() reads them
#     in ONE asset_read(0, T, UI_SIZE) into a word-aligned stack block, so every
#     text is addressed as T + T_xxx.
#   - ST_TEXT: one byte per ST_* status (digistv_app.c), the offset of its text
#     inside that UI block. Hence every status text must sit below offset 256.
#   - T_MODES / T_SIZES: fixed-stride tables, read straight into the row buffer.
#   - SN: 16 * sin(2 pi k / 48), the correlator table of the demodulator
#     (1200 Hz = 6 steps of the 9600 Hz sample clock, 2200 Hz = 11 steps).
#   - BMP_SPK: the speaker icon drawn into the status line at x = SPK_X.
#
#   ./gen_assets.py digistv_assets.bin digistv_assets.h
import math, os, sys
sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, ".."))   # app_assets.py lives in App/apps/
from app_assets import Assets

TITLE = "DIGISTV"                    # status-bar capsule; the version is in the .app header

# (name, text). Order = layout. Characters: ASCII only.
UI = [
    ("T_TITLE",   TITLE),
    ("T_ID",      "ID "),            # "ID <callsign of the sender>"
    ("T_RXEQ",    "RX = "),          # "RX = 32ok 0bad"
    ("T_OK",      "ok "),
    ("T_BAD",     "bad"),
    ("T_KEEP",    "OK/EXIT keep"),   # tiny, under the result box
    ("T_HELP",    "OK tx 1mod 2siz 3spk 4pic 5clr"),   # tiny: at most 31 characters
    ("T_S_WAIT",  "Waiting"),
    ("T_S_PRE",   "Preamble"),
    ("T_S_RX",    "Receiving"),
    ("T_S_SENT",  "Sent"),
    ("T_S_DENIED","TX denied"),
    ("T_S_ABORT", "TX aborted"),
    ("T_S_RESET", "RX reset"),
]

# Status line of the info screen, indexed by the ST_* enum of digistv_app.c:
#   ST_WAIT ST_PRE ST_ID ST_RX ST_DONE ST_SENT ST_DENIED ST_ABORT ST_RESET
# ST_ID and ST_DONE are composed in status_text() and never read from here.
STATUS = ["T_S_WAIT", "T_S_PRE", "T_ID", "T_S_RX", "T_RXEQ",
          "T_S_SENT", "T_S_DENIED", "T_S_ABORT", "T_S_RESET"]

MODES = ["SEQ", "RND", "LINE", "FULL"]     # key 1, index = g.order / header bits 1-2
SIZES = ["16X16", "8X8"]                   # key 2, index = g.size / header bit 0

assert len(dict(UI)["T_HELP"]) <= 31, "print_tiny does not clip: 31 characters at most"

a = Assets("DIGISTV")
ui_size = 0
offset = {}
for name, s in UI:
    pad = -(len(s) + 1) % 4                # keep every offset word-aligned
    a.text(name, s + "\0" * pad)
    offset[name] = ui_size
    ui_size += len(s) + 1 + pad
assert all(offset[n] < 256 for n in STATUS), "ST_TEXT holds one byte per offset"
a.const("UI_SIZE", ui_size)                # the UI block read by show()
a.const("T_TITLE_CHARS", len(TITLE))
a.table("T_MODES", MODES)                  # + T_MODES_STRIDE
a.table("T_SIZES", SIZES)                  # + T_SIZES_STRIDE
a.u8("ST_TEXT", [offset[n] for n in STATUS])
a.u8("BMP_SPK", [0x1c, 0x1c, 0x3e, 0x7f, 0x00, 0x22, 0x1c, 0x41, 0x22, 0x1c])
a.i8("SN", [int(round(16 * math.sin(2 * math.pi * k / 48))) for k in range(48)])
if __name__ == "__main__":
    a.main()
