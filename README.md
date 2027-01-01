# Ghost Stream

[![Buy Me a Coffee](https://img.shields.io/badge/Buy_Me_a_Coffee-Support_this_project-8466FF?style=for-the-badge&logo=buymeacoffee&logoColor=white)](https://buymeacoffee.com/theghostonline) [![Ko-fi](https://img.shields.io/badge/Ko--fi-8466FF?style=for-the-badge&logo=kofi&logoColor=white)](https://ko-fi.com/theghostonline) [![Discord](https://img.shields.io/badge/Discord-%23ghost--stream-8466FF?style=for-the-badge&logo=discord&logoColor=white)](https://discord.gg/WnNhzrUYE2)

Stream your PS5 to a PC, a Mac or OBS on your network. It uses the console's own
capture and video encoder, so your game runs as it normally does.

## What works

- Whatever is on screen, games and the home screen, encoded on the PS5's
  hardware: H.264 up to 4K60, HEVC at 1080p, 1440p and 4K60, up to 150 Mbps
- Game audio as AAC
- Viewers for Windows, macOS and Linux that decode on your GPU
- OBS: add the console as a Media Source, with or without a viewer running
- On a wired network it's about 25 to 45 ms from the console to your Mac's
  screen at 4K60 HEVC
- A test pattern, to check your network without a game running
- Works while PS VR2 is in use: it streams what your TV shows, and follows the
  headset going on or off

## Requirements

A jailbroken PS5 with Payload Manager. Tested on 13.60.

## Install

1. Download `Ghost-Stream-PPSA99460.zip` and `ps5stream-engine.elf` from the
   [latest release](https://github.com/theghostonline1/Ghost-Stream/releases/latest).
2. Upload `ps5stream-engine.elf` in Payload Manager's web page. You don't need
   to run it. The app finds it in `local/ps5stream-engine/` and starts it itself.
3. Unzip the app and copy the `PPSA99460` folder to `/data/homebrew/` on the
   console. ShadowMount+ installs it as a "Ghost Stream" tile.
4. Get the viewer for your computer from the same release.

## Using it

Start the viewer first, then open Ghost Stream on the PS5. The viewer finds the
console by itself. Pick your settings and press **Start streaming**.

**Windows.** Unzip `Ghost-Stream-Viewer-Windows.zip` and run `GhostStreamViewer.exe`.
Allow it through the firewall when Windows asks, on private networks.

**macOS** (12 or later, Apple silicon or Intel). Unzip `Ghost-Stream-Viewer-macOS.zip`, then:

    cd Ghost-Stream-Viewer
    xattr -dr com.apple.quarantine .
    ./ps5stream-view

**Linux** (x86_64, glibc 2.35 or newer, so Ubuntu 22.04 and later). Unzip
`Ghost-Stream-Viewer-Linux.zip` and run `./ghost-stream-viewer`. It uses VAAPI
when your GPU has it.

If the viewer doesn't find the console, give it the console's IP:
`ps5stream-view 192.168.1.20`. The PS5 sends to UDP port 9960 and listens on 9961.

**OBS.** Go to Sources, then + and Media Source. Untick Local File, set Input to
`http://<console-ip>:9963/stream.ts` and Input Format to `mpegts`. Network
Buffering at 0 or 1 MB keeps the delay low. The Stream page shows the address.

## Settings

- **Codec.** HEVC looks better at the same bitrate. Use H.264 if your computer
  can't decode HEVC.
- **Resolution and fps.** 720p to 4K at 30 or 60 fps.
- **Bitrate.** Wired, 4K60 HEVC looks clean at 40 to 60 Mbps. On Wi-Fi, start
  around 20 and go up while the Stats page shows no lost packets.
- **Capture.** "The screen" streams the console. "Test pattern" streams an
  animated pattern, encoded in software, to test your network.

## Building

It builds on a Mac (Apple silicon) against the
[PS5 payload SDK](https://github.com/ps5-payload-dev/sdk) with x264 installed in
its sysroot. The interface runs on [PS5 React](https://github.com/half144/ps5-react),
which `scripts/get-ps5-react.sh` fetches and patches.

Build with an SDK that knows your firmware: on any other, the engine and the app's
helpers crash before `main`. 14.42 needs SDK commit `dfcd88c` or later (v0.50 stops
at 14.22). The app build uses the same `PS5_PAYLOAD_SDK`.

    export PS5_PAYLOAD_SDK=~/ps5sdk/opt/ps5-payload-sdk
    make -C payload/engine

    scripts/get-ps5-react.sh
    cd ps5-react && python3 tools/cli.py build --app-dir ../app/ps5-stream && cd ..
    python3 app/tools/package_app.py ps5-react Ghost-Stream-PPSA99460.zip

    tools/build_sdl.sh && make -C viewer                     # macOS viewer
    viewer/portable/build-windows.sh                         # Windows, with mingw-w64
    viewer/portable/build-linux.sh                           # Linux, in Docker

`app/tools/stub_engine.py` stands in for the engine, so the app runs in PS5
React's desktop preview without a console.

## Support

If Ghost Stream is how you share your games now, you can buy me a coffee.

<a href="https://buymeacoffee.com/theghostonline"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-violet.png" alt="Buy Me a Coffee" height="50"></a> <a href="https://ko-fi.com/theghostonline"><img src="https://raw.githubusercontent.com/theghostonline1/.github/main/assets/kofi-button.png" alt="Support on Ko-fi" height="50"></a>

Can't donate? A star or a bug report with your firmware and your settings helps too.
Every release gets posted on Discord, and it's the quickest place to get help: [#ghost-stream](https://discord.gg/WnNhzrUYE2).

## Credits

The interface runs on PS5 React, created by half144 and PS5 React contributors
(https://github.com/half144/ps5-react).

Third-party components and their licences are in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## License

GPL-3.0-or-later, see [LICENSE](LICENSE).

## Disclaimer

Homebrew. Not affiliated with or endorsed by Sony. This isn't Remote Play and
doesn't touch your PSN account.
