# wmapro

Decodes the frames of XMA1/XMA2 sound, which are WMA Pro frames of 512 samples and one or two channels.

It is a changed part of FFmpeg 8.0.1 (https://ffmpeg.org/releases/ffmpeg-8.0.1.tar.xz) and, like it, under the GNU
Lesser General Public License, version 2.1 or later: see LICENSE.txt. The code around it (`src/audio`) is not part of
this library and only calls what `wmapro.h` declares.

| File here | From |
|---|---|
| `wmapro.cpp`, `wmapro.h` | `libavcodec/wmaprodec.c`; `ff_wma_get_large_val` and `ff_wma_run_level_decode` of `libavcodec/wma.c` |
| `wmapro_data.h` | `libavcodec/wmaprodata.h` |
| `LICENSE.txt` | `COPYING.LGPLv2.1` |

Changed on 2026-12-22:

- Turned into C++ with one class, `wmapro::Decoder`, that decodes a whole frame which the caller has put together.
  FFmpeg's packet handling, its XMA wrapper, its logging and its use of the rest of FFmpeg are gone.
- Only what XMA needs is left: 1 or 2 channels, 512 samples a frame, blocks of 512, 256 and 128 samples, 16 bits.
  The LFE cutoff, other frame sizes and the decorrelation of more than 2 channels are gone.
- The Huffman lookup, the inverse MDCT and the sine windows are new code that gives the same results.
- The run and level tables are made at startup from how many runs each level has.
- A wrong frame length is ignored, as the caller finds the next frame by it; a damaged frame gives silence.
