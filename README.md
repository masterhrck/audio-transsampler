# Audio Transsampler

Audio Transsampler is a JUCE-based VST3 + standalone Windows app that time-stretches by running a variable playback rate through a ring buffer. It lets you slow/pitch down audio by setting a lower target rate than the host/device sample rate, and it provides a live visual of input, buffer, and output waveforms.

## Features

- **VST3 + Standalone** builds
- **Variable playback rate** (sample-rate control or pitch-ratio control)
- **Ring-buffer time stretch** with silence-aware draining
- **Live waveform display** for input, buffer, and output
- **Pitch detection** for input/output with median smoothing
- **Auto pause on new track** (Windows GSMTC)
- **Auto pause when buffer full** (optional)
- **ASIO support** in standalone (via Steinberg ASIO SDK)
- **State persistence** via config file

## Requirements

- Windows 10/11
- CMake 3.21+
- Visual Studio 2022 (MSBuild)
- JUCE is fetched automatically
- **Optional**: Steinberg ASIO SDK for ASIO support

## Build

From repo root:

```powershell
cmake -S . -B build
cmake --build build --config Release
```

Or use the helper script (recommended):

```powershell
scripts\build-run.ps1
```

### ASIO setup (standalone)

Download the Steinberg ASIO SDK and pass its path to the build script:

```powershell
scripts\build-run.ps1 -AsioSdkPath "C:\\path\\to\\ASIOSDK"
```

This sets `ASIO_SDK_PATH` for CMake and enables ASIO in JUCE.

## Outputs

- **Standalone EXE**
  - `build\Transsampler_artefacts\Release\Standalone\Transsampler.exe`
- **VST3 plugin**
  - `build\Transsampler_artefacts\Release\VST3\Transsampler.vst3`

## Usage

1. Run the standalone EXE or load the VST3 in a VST3-capable host.
2. Choose **Sample Rate** mode (direct rate control) or **Pitch Ratio** mode (input/output pitch knobs).
3. Use **Reset Rate** to snap target rate to current input sample rate.
4. Open **Settings** for:
   - Max buffer size
   - Pause on new track (GSMTC)
   - Pause when buffer full

### Buffer behavior

- Lower target rate than input -> buffer grows (audio slows/pitches down).
- Higher target rate than input -> buffer shrinks (audio speeds/pitches up).
- Silence is detected and used to drain the buffer smoothly.

### Pause on new track (GSMTC)

When enabled, the app listens for Windows Global System Media Transport Controls events. On a detected track change it pauses playback until the buffer drains to ~1s, then resumes.

### Pause when buffer full

When enabled, the app pauses playback when buffer reaches near full, then resumes once it drains to ~1s.

## Config file

State is saved to:

```
%APPDATA%\AudioTranssampler\config.xml
```

Log output (if enabled in code) appears at:

```
%APPDATA%\AudioTranssampler\transsampler.log
```

## Notes

- GSMTC features are **Windows-only**.
- Pedalboard supports only VST2; use a VST3-capable host for the plugin.

## License

This project is licensed under the **GNU GPLv3**. See `LICENSE` for details.
