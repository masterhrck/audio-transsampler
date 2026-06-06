# Audio Transsampler

Audio Transsampler is a cross-platform JUCE-based VST3 + standalone app. It time-stretches by running a variable playback rate through a ring buffer. It lets you slow/pitch down audio by setting a lower target rate than the host/device sample rate, and it provides a live visual of input, buffer, and output waveforms.

## Features

- **VST3 + Standalone** builds
- **Variable playback rate** (sample-rate control or pitch-ratio control)
- **Ring-buffer time stretch** with silence-aware draining
- **Instant buffer flush** and **post-buffer volume** controls
- **Spectrogram-backed post-buffer EQ** with draggable frequency/gain points
- **Live waveform display** for input, buffer, and output
- **Pitch detection** for input/output with median smoothing
- **Auto pause on new track**
- **Auto pause when buffer full** (optional)
- **CoreAudio support** in the macOS standalone app
- **ASIO support** in the Windows standalone app (via Steinberg ASIO SDK)
- **State persistence** via config file

## Requirements

- macOS with Xcode Command Line Tools or Windows 10/11 with Visual Studio 2022
- CMake 3.21+
- JUCE is fetched automatically
- **Optional on Windows**: Steinberg ASIO SDK for ASIO support

## Build

From the repo root on macOS:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
```

Or build and launch the standalone app with:

```bash
scripts/build-run.sh
```

On first launch, allow microphone access when macOS asks so the standalone app can receive audio input.

From the repo root on Windows:

```powershell
cmake -S . -B build
cmake --build build --config Release
```

Or use the Windows helper script:

```powershell
scripts\build-run.ps1
```

### ASIO setup on Windows (standalone)

Download the Steinberg ASIO SDK and pass its path to the build script:

```powershell
scripts\build-run.ps1 -AsioSdkPath "C:\\path\\to\\ASIOSDK"
```

This sets `ASIO_SDK_PATH` for CMake and enables ASIO in JUCE. macOS uses CoreAudio and does not need the ASIO SDK.

## Outputs

- **macOS standalone app**
  - `build/Transsampler_artefacts/Release/Standalone/Transsampler.app`
- **Windows standalone EXE**
  - `build\Transsampler_artefacts\Release\Standalone\Transsampler.exe`
- **macOS VST3 plugin**
  - `build/Transsampler_artefacts/Release/VST3/Transsampler.vst3`
- **Windows VST3 plugin**
  - `build\Transsampler_artefacts\Release\VST3\Transsampler.vst3`

## Usage

1. Run the standalone app or load the VST3 in a VST3-capable host.
2. Choose **Sample Rate** mode (direct rate control) or **Pitch Ratio** mode (input/output pitch knobs).
3. Use **Match Input** to snap the output rate to the current input sample rate.
4. Open **Settings** for:
   - Max buffer size
   - Pause on new track
   - Pause when buffer full

The dashboard's right-side **Volume (dB)** slider adjusts post-buffer output volume. Use **Flush Buffer** to discard buffered audio immediately. The **Spectral EQ** panel shows a live top-to-bottom pre-fader spectrogram behind draggable EQ points. Drag a point left/right to set its frequency and up/down to set gain, right-click empty space to add a point, right-click a point to delete it, or double-click a point to flatten it. **Reset EQ** restores the default 10 points at their home frequencies with all gains at 0 dB.

## Route macOS audio through the standalone app

macOS needs a loopback audio device to place the standalone app between another app and the physical output:

```text
sending app -> BlackHole 2ch -> Transsampler -> headphones or speakers
```

Install the two-channel [BlackHole](https://github.com/ExistentialAudio/BlackHole) driver:

```bash
brew install --cask blackhole-2ch
```

Reboot if macOS requests it. To try loading the device without rebooting, close audio apps and restart CoreAudio:

```bash
sudo killall -9 coreaudiod
```

Then configure the route:

1. Run `scripts/build-run.sh`.
2. In the Transsampler title bar, open **Options** -> **Audio/MIDI Settings...**.
3. Set the input device to **BlackHole 2ch** and enable input channels 1 and 2.
4. Set the output device to your real headphones, speakers, or audio interface and enable output channels 1 and 2.
5. Clear **Mute audio input** if it is selected, then close the settings window.
6. In the sending app, select **BlackHole 2ch** as its output device.

To process audio from every app, select **BlackHole 2ch** under macOS **System Settings** -> **Sound** -> **Output** instead of changing each sending app separately.

Do not select **BlackHole 2ch** as Transsampler's own output device. That creates a feedback loop. If audio plays at the wrong speed or does not start, use **Audio MIDI Setup** to set BlackHole and the physical output to the same sample rate.

### Buffer behavior

- Lower target rate than input -> buffer grows (audio slows/pitches down).
- Higher target rate than input -> buffer shrinks (audio speeds/pitches up).
- Silence is detected and used to drain the buffer smoothly.

### Pause on new track

When enabled, the app listens for active media-session track changes. On a detected track change it pauses playback until the buffer drains to ~1s, then resumes. Windows uses GSMTC and macOS uses the system Now Playing session.

### Pause when buffer full

When enabled, the app pauses playback when buffer reaches near full, then resumes once it drains to ~1s.

## Config file

State is saved to:

```text
~/Library/Application Support/AudioTranssampler/config.xml
```

on macOS, or:

```
%APPDATA%\AudioTranssampler\config.xml
```

on Windows. Log output appears in `transsampler.log` beside the config file.

## Install the macOS VST3

Copy the built bundle into your user VST3 directory, then rescan plugins in your host:

```bash
mkdir -p "$HOME/Library/Audio/Plug-Ins/VST3"
cp -R build/Transsampler_artefacts/Release/VST3/Transsampler.vst3 \
    "$HOME/Library/Audio/Plug-Ins/VST3/"
```

## Publish a release

After merging the intended release commit into `master`, push a numeric version tag:

```bash
git switch master
git pull
git tag 1.1
git push origin 1.1
```

GitHub Actions builds native macOS and Windows archives, then publishes release `v1.1`
with generated notes and both downloads attached. Future tags such as `1.2` follow the
same process.

## Notes

- Media-session pause controls use GSMTC on Windows and the system Now Playing session on macOS. They are disabled on platforms without a playback-session backend.
- Android is pending. The desktop CMake project keeps Android-specific code out of desktop builds.
- Pedalboard supports only VST2; use a VST3-capable host for the plugin.

## License

This project is licensed under the **GNU GPLv3**. See `LICENSE` for details.
