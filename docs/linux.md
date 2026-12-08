# PHOSPHOR on Linux: Raspberry Pi 5, Pi 4 and the uConsole

First step of M9. The Linux build compiles warning-free with GCC 12 (Debian 12 bookworm, as on the Pi) and
GCC 16, and all tests pass with both.

**Tested on a device** (2026-11-29): ClockworkPi uConsole with a CM4 (4 cores), Debian 12 bookworm,
GCC 12, CMake 3.25, Mesa 24.2 (V3D 4.2, OpenGL 3.1). Built offline from the USB-stick package with
`PHOS_NATIVE`; all tests passed; the DSP renders GATED DRUMS at about 5× real time (the M2 Pro: 48×);
PHOSPHOR runs through `tools/run-linux.sh` and starts with the desktop (section 5).

## 1. The SD card

- Use a **64-bit** Raspberry Pi OS with desktop (Bookworm or newer).
- On the uConsole, use an image made for it: the stock Raspberry Pi OS image lacks the uConsole's display
  and keyboard drivers, and ClockworkPi's own image is Debian 11 (bullseye), which is too old (CMake,
  GCC) and out of support. Rex's community images for bookworm or trixie (clockworkpi forum) fit.
  A second card keeps your retro setup untouched.
- The board needs internet access for the packages; for the dependencies too, unless you use the USB-stick package (step 2).

## 2. Get the code onto the device

**By USB stick.** On the Mac, `tools/pack-offline.sh` writes `build/phosphor-<commit>.tar.gz`: the committed
source tree plus the sources of all pinned dependencies (in `deps/`), so the build does not need GitHub.
Uncommitted changes and untracked files are not included. On the device:

```sh
tar -xzf /media/$USER/<stick>/phosphor-<commit>.tar.gz -C ~     # unpacks to ~/phosphor-workstation
```

The package install in step 3 still needs internet (apt).

**Over the network** from the Mac, without the build folders (replace user and host):

```sh
rsync -a --exclude build ~/phosphor-workstation/ pi@uconsole.local:phosphor-workstation/
```

Or `git clone` it there, if the repository is pushed.

## 3. Build and test

```sh
cd ~/phosphor-workstation
tools/setup-linux.sh
```

The script does four things:
- installs the packages (compiler, CMake, Ninja, ALSA, X11 / Wayland, GL headers);
- allows real-time priority for the `audio` group and adds you to it;
- builds the release version;
- runs the tests.

**Arch Linux** and its derivatives (Manjaro, EndeavourOS, CachyOS, Arch Linux ARM) work with the same
script: it recognizes them from `/etc/os-release` and installs the packages with
`pacman -S --needed`. It does not refresh the package lists itself (a bare `-Sy` would leave a partial
upgrade): if pacman cannot download a package, run `sudo pacman -Syu` first. Real-time priority comes from
Arch's `realtime-privileges` package, so the script adds you to the `realtime` group instead of `audio`.
Other distributions stop with a list of what to install; then build by hand (section 4, Debug build).

On a Pi 4 or CM4 the first build takes roughly 20–40 minutes; later builds only recompile what changed.
**Log out and in once** afterwards, so the `audio` (Arch: `realtime`) group membership takes effect.

## 4. Start

```sh
tools/run-linux.sh                                  # window
tools/run-linux.sh --exec "DISPLAY FULL"            # fullscreen (side keys appear on 16:9)
```

On Pi hardware the script sets `MESA_GL_VERSION_OVERRIDE=3.3`. The Pi's GPU driver officially offers
OpenGL 3.1, and PHOSPHOR asks for 3.3 until the OpenGL ES renderer exists.

**On a Pi 4 / CM4** (uConsole), save the GPU for the essentials: `THEME LCD` or `CRT OFF` skip the bloom
passes (two of the four GPU passes per frame). The build is already tuned for the board's CPU
(`PHOS_NATIVE`).

**Debug build** (runs the 5 real-time allocation tests that a release build skips):

```sh
cmake --preset linux-debug && cmake --build --preset linux-debug && ctest --preset linux-debug
```
(From the USB-stick package, add the same `-DFETCHCONTENT_...` options `setup-linux.sh` passes.)

**First things to try:**
- **Page S:** pick the audio device (the USB interface if you have one).
- **Buffer:** start at 256 or 512 frames (`AUDIO BUFFER 512`), then try lower until it crackles.
- **Songs:** `LOAD examples/projects/GB ADVENTURE.phosphor`, then Space. The other example projects
  are good tests too.
- **Navigation:** the trackball is the light pen; the side keys or the keyboard move between pages.

**Plugins (VST3 and LV2, M10):** VST3 modules go in `~/.vst3`, `/usr/lib/vst3` or `/usr/local/lib/vst3`
(extra folders in `PHOSPHOR_VST3_PATH`, separated by `:`). LV2 bundles go in `~/.lv2`, `/usr/lib/lv2`,
`/usr/local/lib/lv2` or Debian's `/usr/lib/aarch64-linux-gnu/lv2` (or `LV2_PATH` instead of those, plus
`PHOSPHOR_LV2_PATH` for extra folders). LV2 hosting is built in: lilv and the LV2 headers come with the
pinned sources (in `deps/` of the USB-stick archive), no package needed; `setup-linux.sh` ends with
"LV2 hosting: on". For testing, `tools/setup-linux.sh release --lv2-plugins` also installs a few light
LV2 plugins from Debian (x42-plugins, Dragonfly Reverb, MDA, setBfree, LSP; any the archive lacks is
skipped). Then:

```sh
build/linux-release/phosphor --scan-plugins       # each module in a child process -> plugins.json
build/linux-release/phosphor --probe-plugin "<name>"   # C4 into one plugin: level, CPU, allocations
```
A module that crashes or hangs the scan is blocked; `--scan-plugins --rescan` tries it again. Send
the output of both commands back (with PATCH.md if something needed fixing). The device test for LV2,
step by step: [checklists/m10-lv2-uconsole.md](checklists/m10-lv2-uconsole.md).

## 5. Start with the desktop

PHOSPHOR can start by itself after login, on top of the desktop: quitting it leaves the desktop usable.
This is the tested uConsole setup (labwc desktop with automatic login); it opens windowed.

**`tools/setup-device.sh`** does all of this section, and on a Pi 4 / CM4 (built-in headphone output) it
also applies the audio fixes from Troubleshooting: it masks the fluidsynth login service, keeps the output
from suspending (WirePlumber 0.4 or 0.5 rule), and sets PHOSPHOR to 48000 Hz with at least 512 frames.
Run it as the desktop user after `setup-linux.sh` (no sudo); it is safe to run again, and it leaves an
existing launcher alone. `--no-autostart` skips the autostart. By hand:

A launcher, `~/.local/bin/phosphor-autostart` (make it executable), waits for the sound server and
logs to `~/.cache/phosphor-autostart.log`:

```sh
#!/bin/sh
sleep 3 # PipeWire / WirePlumber come up with the session
cd "$HOME/phosphor-workstation" || exit 1
exec tools/run-linux.sh >"$HOME/.cache/phosphor-autostart.log" 2>&1
```

and an autostart entry, `~/.config/autostart/phosphor.desktop`:

```ini
[Desktop Entry]
Type=Application
Name=PHOSPHOR
Exec=/home/<user>/.local/bin/phosphor-autostart
X-GNOME-Autostart-enabled=true
```

Use the full path (the desktop does not expand `~`); `desktop-file-validate` checks the file. Leave
labwc's own autostart file alone: a personal copy replaces the system one and the panel disappears. To
switch it off, delete `phosphor.desktop`. A start without any desktop (kiosk) comes later in M9.

## 6. What to send back

| What | How |
|---|---|
| Build or test errors | the end of the `setup-linux.sh` output |
| Graphics driver | `glxinfo -B \| head -20` |
| Audio and MIDI devices | `build/linux-release/phosphor --list-devices` |
| MIDI timing | `build/linux-release/phosphor --latency-report --seconds 10` (with a MIDI keyboard connected) |
| Load | Page S, the engine line (CPU, xruns) while an example plays |
| DSP speed (no graphics) | `build/linux-release/phosphor --render-audio "examples/projects/GATED DRUMS.phosphor" --out /tmp/t.wav` (prints "×× real time"; the M2 Pro does 48×) |
| Modelled keys (M12) | `build/linux-release/phosphor --bench GRAND --pedal --seconds 600 --buffer 512`, then the same with `--bench TINE` (and `--buffer 128` with a USB interface). Prints every 10 s: share of one core, slowest buffer against its budget, buffers over budget, SoC temperature and clock. Exit code 1 if any buffer was over budget. `--voices 16` / `24` to find the polyphony that holds; follow with `vcgencmd get_throttled` |
| Temperature | `vcgencmd measure_temp` after a few minutes of playing; `vcgencmd get_throttled` (0x0 = never throttled) |
| Screenshot | `SHOT` on the command line (saved in `~/.config/phosphor/snaps/`) |

## Troubleshooting

| Problem | Try |
|---|---|
| "404 Not Found" from apt, or the script stops with "needs Debian 12" | The card runs Debian 11 (bullseye), out of support since 2026-08-31. Flash a bookworm or trixie image (on the uConsole: Rex's community images, clockworkpi forum) |
| apt: `NO_PUBKEY 6ED0E7B82643E131 …` / "bookworm InRelease is not signed" | `setup-linux.sh` repairs this itself on bookworm (`tools/apt-update.sh`): it comments out leftover `bullseye` sources (backups `*.phosphor.bak`) and installs Debian's keyring package (bundled in the USB-stick archive, checksum-verified). By hand: `sudo dpkg -i debian-archive-keyring_2023.3+deb12u2_all.deb` from `deb.debian.org/debian/pool/main/d/debian-archive-keyring/` |
| "failed to create window" | Start with `tools/run-linux.sh`, not the binary directly (GL override). Still failing: `PHOS_GLFW_PLATFORM=x11 tools/run-linux.sh` |
| Black or garbled picture | `CRT OFF` on the command line (rules the post pass in or out) |
| Crackles | larger buffer (`AUDIO BUFFER 512`); check Page S for xruns |
| Silence or dropouts on the Pi's built-in output at small buffers | Through PipeWire, PHOSPHOR asks for a graph quantum equal to its buffer. The built-in output (bcm2835) moves in 480-frame steps and plays silence below a quantum of 512 without reporting an xrun: use `AUDIO BUFFER 512` or more there, or a USB interface for smaller buffers |
| Dropouts or xruns on the built-in output even at `AUDIO BUFFER 512` or more | PipeWire runs the graph at the smallest quantum any client asks for, so another app can hold it below 512. Check with `pw-top` (QUANT of the `alsa_output` line, ERR rising). Common culprit: installing `fluidsynth` (e.g. with qsynth) enables a login service that keeps a silent stream open at ~128 frames: `systemctl --user stop fluidsynth && systemctl --user mask fluidsynth` (the package enables it for all users, so `disable` does not stick; `unmask` undoes it; qsynth starts its own engine) |
| Clicks in the headphones when sound starts, or a few seconds after it stops (Pi built-in output) | WirePlumber suspends idle outputs after 5 s, and closing / reopening the PWM jack pops. Keep that output open with `~/.config/wireplumber/main.lua.d/51-headphones-no-suspend.lua` (WirePlumber 0.4, Lua): `table.insert(alsa_monitor.rules, { matches = { { { "node.name", "matches", "alsa_output.platform-fe00b840.mailbox.*" } } }, apply_properties = { ["session.suspend-timeout-seconds"] = 0 } })`, then `systemctl --user restart wireplumber`. The first sound after login may still pop once; idle hiss may be a little more audible |
| No MIDI device | `aconnect -l` lists ALSA MIDI ports; `MIDI RESCAN` in PHOSPHOR |
| Arch: pacman reports "404" or "failed retrieving file" | The package lists are stale: `sudo pacman -Syu`, then run `setup-linux.sh` again |
| The build runs out of memory | it already uses 2 jobs below 3 GB RAM; add swap or run `cmake --build --preset linux-release -j 1` |
