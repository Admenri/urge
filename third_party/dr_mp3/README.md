# dr_mp3

Unmodified upstream `dr_mp3.h`, version **0.7.4**, released **2026-10-31**.

- Project: [mackron/dr_libs](https://github.com/mackron/dr_libs).
- Release tag: [`mp3-0.7.4`](https://github.com/mackron/dr_libs/tree/mp3-0.7.4).
- Pinned commit: [`aec2dd20667f54acfdb66031217df6d240f56c52`](https://github.com/mackron/dr_libs/commit/aec2dd20667f54acfdb66031217df6d240f56c52).
- Source: [dr_mp3.h at the pinned commit](https://raw.githubusercontent.com/mackron/dr_libs/aec2dd20667f54acfdb66031217df6d240f56c52/dr_mp3.h).
- SHA-256: `f5c8020eeebb79877184432efdd2651f24869f5bb8f379d45450fd0aed1ee915`.

The upstream header offers the choice of public domain (Unlicense) or MIT No
Attribution (MIT-0). URGE uses it under MIT-0. The complete upstream license
texts, including minimp3's public domain dedication, are retained at the end of
`dr_mp3.h`. Upstream copyright: 2023 David Reid.

`core/audio/decoders/mp3.cc` compiles the implementation with
`DR_MP3_NO_STDIO` and `DR_MP3_FLOAT_OUTPUT`. It uses upstream Xing/Info frame
counts and LAME delay/padding support, caches the trimmed length, and leaves
unsupported formats or unsafe metadata to miniaudio's existing MP3 decoder.
Files without a usable frame count require one initialization-time frame scan.
No optional seek-table scan is performed; native sample-accurate seeking can
therefore decode from the beginning for backward seeks. The miniaudio-bundled
`ma_dr_mp3` symbols remain separate from these upstream `drmp3` symbols.
