# Multistream Dock for OBS Studio

Guide and walkthrough: https://www.ajaytheceo.com/blog/multistream-dock-obs-plugin

Stream to several RTMP/RTMPS destinations at once — Twitch, YouTube, Facebook, Kick, X,
Trovo or any custom server — from a single dock in OBS Studio, and see **before you go
live** whether your upload speed and PC can handle it.

Requires **OBS Studio 33.0 or newer** (Windows x64).

## What it does

**Dock with a card per destination**
- Start/stop each destination on its own, or use **Start all** / **Stop all**
  (also available as hotkeys in *Settings → Hotkeys*).
- Optionally start and stop a destination together with OBS's own **Start Streaming**.
- Status light, uptime, the bitrate actually being sent, dropped frames and a
  network-congestion bar, updated every second.
- Auto-reconnect (25 tries, 3 s apart) if a connection drops.

**Real-time bitrate**
- Drag the bitrate slider (or type a number) while live — the encoder picks up the new
  bitrate instantly on encoders that support it (x264, NVENC, Quick Sync, AMF).
- **Auto-adjust**: when a connection gets congested or starts dropping frames, that
  destination's bitrate is cut by 20% (repeatedly if needed, down to a minimum you set),
  then raised again slowly once the connection has been clean for 10 seconds.
  Other destinations are unaffected.

**Checks against your PC and connection**
- **Upload test** button (about 12 s, four parallel HTTPS uploads to Cloudflare's speed
  test server). You can also type your upload speed in by hand.
- A bar shows how much of your upload all running and *Start all* destinations (plus
  OBS's own stream) will use, including protocol overhead. It turns amber above 75% and
  red above 95%.
- Warnings appear on the dock, on each card, and live in the edit dialog as you change
  settings — for example:
  - total bitrate is more than your measured upload
  - bitrate, audio bitrate or frame rate above the platform's published limit
    (Twitch 6000 kbps, Facebook 9000 kbps / 60 fps, etc.)
  - bitrate too low for the chosen resolution (with a suggested resolution)
  - estimated x264 CPU load beyond what this PC's cores can safely handle
  - too many simultaneous NVENC sessions / heavy GPU encoding load
  - several destinations encoding identical video separately (suggests sharing)
  - live: OBS CPU usage, encoder overload (skipped frames), render lag, per-destination
    dropped frames and congestion
  - missing stream key, bad URL, the same key used twice
- **Start all** asks for confirmation if anything is flagged as a problem.

**Encoders**
- Each destination can **encode separately** (its own encoder, bitrate, resolution and
  frame rate — hardware encoders are listed first) or **share OBS's stream encoder**
  (no extra CPU/GPU; requires OBS's own stream to be running).

## Install

1. Download the latest Windows build from **[Releases](https://github.com/hiryu3-byte/obs-multistream-dock/releases)**.
2. Close OBS, then either
   - run `obs-multistream-dock-<version>-windows-x64-installer.exe`, or
   - extract the zip into `C:\ProgramData\obs-studio\plugins` so you have
     `C:\ProgramData\obs-studio\plugins\obs-multistream-dock\obs-multistream-dock.dll`.
3. Start OBS and open **Docks → Multistream**.

Uninstall from Windows *Settings → Apps*, or delete that folder.

## Using it

1. Click **Test upload** (do this while not streaming).
2. Click **+ Add**, choose the platform and server, paste your stream key, choose an
   encoder, resolution and bitrate. The *Checks* box at the bottom tells you right away
   if something won't fit.
3. Repeat for each platform, then **Start all**.
4. While live, use each card's slider to change bitrate, and watch the dropped-frames
   and congestion readouts.

Settings are saved in
`%APPDATA%\obs-studio\plugin_config\obs-multistream-dock\config.json`
(stream keys are stored there in plain text, the same way OBS stores its own).

## Notes and limits

- RTMP/RTMPS with H.264 video and AAC audio only.
- Estimates (x264 cores, NVENC session limit) are rules of thumb; live readouts
  (CPU, skipped frames, dropped frames) are measured.
- The upload test measures to Cloudflare's network; your route to a specific platform
  can be slower. Watch the per-destination dropped frames during your first stream.

## Building

GitHub Actions builds it on every push (`.github/workflows/build.yml`). It links against
the official OBS Studio 33.0.3 release DLLs (import libraries are generated from their
exports by `ci/make-obs-sdk.ps1`), uses the matching Qt 6 package from obs-deps, and
uses OBS's public headers. No part of OBS is compiled.

Locally on Windows (Visual Studio 2022, CMake 3.22+), after preparing `obs-sdk` and `qt6`
the same way the workflow does:

```
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DOBS_SDK_DIR=%CD%\obs-sdk -DCMAKE_PREFIX_PATH=%CD%\qt6
cmake --build build --config RelWithDebInfo
cmake --install build --config RelWithDebInfo --prefix stage
```

The settings advisor has unit tests (`tests/advisor_test.cpp`, run with `ctest`).

## License

GPL-2.0-or-later (see `LICENSE`), as required for plugins that link against libobs.
