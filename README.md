# Bridge (working name) — prototype

An original multi-effect audio plugin for transitions, sound design and texture.
Builds **VST3, CLAP and AU** from one CMake project with JUCE 8 and clap-juce-extensions
(AU on macOS only; VST3 and CLAP on macOS, Windows and Linux).

> Prototype status: all DSP modules work and pass automated checks, but the UI is a
> generic auto-generated layout, there are no factory presets yet, the module order is fixed,
> and the sound has not yet been tuned with listening tests.

## Signal chain

`Sculpt > Ember > Cloud > Drift > Halo > Grit > Anchor`, then global mix, auto gain and output.
Every module has its own on/off switch (click-free crossfade) and dry/wet mix.

| Module | What it does |
| --- | --- |
| **Sculpt** (filter) | ZDF state-variable LP12, LP24, HP12, HP24, Band Pass, Notch. SEM-style 12 dB OTA filter with continuous LP > Notch > HP morph. Two Sallen-Key (Korg35 topology) styles modelled on the two classic revisions of a well-known semi-modular monosynth: Rev1 (diode clipping, screaming resonance) and Rev2 (softer OTA saturation), each in LP (12 dB) and HP (6 dB, as on the original). Comb + and Comb -, tuned by cutoff. Drive, tempo-synced LFO and envelope follower on cutoff. |
| **Ember** (saturator) | 4x oversampled. Eight characters: Tape, Tube, Transistor, Diode, Transformer, Console, Fuzz, Fold. Drive, Bias (even harmonics), Tone (tilt), Output, RMS auto gain, Mix. |
| **Cloud** (granular) | 8 s capture buffer, up to **256 simultaneous grains**, density up to **400 grains/s** or tempo-synced. Position, spray, pitch, pitch spray with quantise (octaves, fifths, major, minor), reverse probability, 4 windows, stereo spread, feedback, freeze, tone. **Low Keep** passes everything below the crossover untouched so subs and kicks stay tight in bass-heavy music. |
| **Drift** (echo) | Digital, Tape and Multi-Head modes. Tape mode: saturated loop, wow, flutter, hiss, HF loss. Multi-Head: three playback heads at 1x/2x/3x on one tape loop with 7 head combinations, heads panned across the stereo field (classic space-echo style). Sync or ms per side, link, Stereo / Ping Pong / Mid-Side, loop filters, drive, chorus mod, ducking. |
| **Halo** (reverb) | 16-line modulated FDN with Hadamard mixing, in-loop diffusion, two-band decay and damping, early reflections. Spaces: Spring (dispersive allpass spring model), Room, Chamber, Hall, Plate, Cathedral, Bloom (slow swelling attack), Shimmer (+12/+7/+19/-12/+24 pitch-shifted feedback). Decay up to 30 s, Freeze. |
| **Grit** (lo-fi + dynamics) | Texture: Warble (wow/flutter), Crush (bits + sample rate), Age (bandwidth), Dust (hiss + crackle), Fade (dropouts). Dynamics: soft-knee compressor, 3-band upward/downward squash compressor, clipper (soft/hard/warm), peak limiter with ceiling. |
| **Anchor** (utility) | Bass mono below a selectable frequency (LR4 crossover), width, gain, and **tempo-synced variable speed**: Hold, Brake (slow down) and Spin Up across 1 beat to 4 bars, locked to the host bar grid, 0.25x to 2x. |

## Build

Requirements: CMake 3.22+, a C++20 compiler (Xcode 15+, Visual Studio 2022, GCC 11+/Clang 14+), Git.
JUCE 8.0.10 and clap-juce-extensions are downloaded automatically.

```bash
# macOS (VST3, AU, CLAP, universal binary)
cmake -S . -B build -G Xcode "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64"
cmake --build build --config Release

# Windows (VST3, CLAP)
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release

# Linux (VST3, CLAP)
sudo apt install ninja-build libasound2-dev libxrandr-dev libxinerama-dev libxcursor-dev \
  libxext-dev libxcomposite-dev libfreetype-dev libfontconfig1-dev libgl1-mesa-dev
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Plugins end up in `build/Bridge_artefacts/Release/{VST3,AU,CLAP}`. Copy them to your plugin folders:

| OS | VST3 | CLAP | AU |
| --- | --- | --- | --- |
| macOS | `~/Library/Audio/Plug-Ins/VST3` | `~/Library/Audio/Plug-Ins/CLAP` | `~/Library/Audio/Plug-Ins/Components` |
| Windows | `C:\Program Files\Common Files\VST3` | `C:\Program Files\Common Files\CLAP` | n/a |
| Linux | `~/.vst3` | `~/.clap` | n/a |

Use local checkouts instead of downloading: `-DJUCE_DIR=/path/to/JUCE -DCLAP_JUCE_DIR=/path/to/clap-juce-extensions`.

On macOS, unsigned local builds work in most DAWs; for distribution you need a Developer ID,
codesigning and notarisation (not set up yet).

## Tests

`BridgeTests` (built alongside the plugin) solos each module, randomises its parameters every
0.5 s while rendering noise bursts, sweeps and drum hits with a running transport, and fails on
NaN/Inf, runaway level or DC. It also tests both freeze modes and measures CPU for the full chain.

CI (`.github/workflows/build.yml`) builds Linux, macOS (universal) and Windows, runs the tests,
pluginval at strictness 10, and auval for the AU.

## Layout

```
Source/
  PluginProcessor.*   chain, transport, global mix / auto gain / output
  PluginEditor.*      tabbed UI, one page per module, generated from the parameter groups
  Parameters.*        every parameter (IDs prefixed per module)
  dsp/Common.h        filters, delay lines, interpolation, smoothing, tempo divisions
  dsp/*Module.h       one header per module
tests/OfflineTests.cpp
```

## Licensing notes

JUCE is dual licensed (AGPLv3 or a commercial licence); pick the commercial tier that matches
revenue before selling. The VST3 SDK and CLAP SDK are permissively licensed. Do not use the VST
logo without signing Steinberg's trademark agreement.
