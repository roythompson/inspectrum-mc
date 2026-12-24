# inspectrum-mc

inspectrum-mc is a fork of [inspectrum](https://github.com/miek/inspectrum) by
Mike Walters that adds synchronized multi-channel viewing of SigMF Collections
and multiple recordings, an annotation timeline, and max-hold time zoom.
Inspectrum is a tool for analysing captured signals, primarily from
software-defined radio receivers. inspectrum-mc is distributed under GPL-3.0,
like inspectrum.

![inspectrum-mc showing a five-channel SigMF Collection in the stacked layout with the Annotations panel](docs/images/multichannel.jpg)

## Features
 * Large (100GB+) file support
 * Spectrogram with zoom/pan
 * Plots of amplitude, frequency, phase and IQ samples
 * Cursors for measuring period, symbol rate and extracting symbols
 * Export of selected time period, filtered samples and demodulated data
 * Sample-aligned SigMF Collection channels with per-channel visibility controls
 * Stacked or overlay layouts for enabled Collection channels; the overlay shows the strongest channel at each point
 * Drag-to-reorder channels in the stacked layout
 * Extended time zoom-out with per-frequency-bin max-hold decimation
 * Shared Collection pan, zoom, cursors, FFT, power, scale, and annotation controls
 * Per-channel role headers and calibration/invalid/tune/gap event colors
 * Metadata panel listing every SigMF global and capture key, extensions included
 * Real-time playback with a live periodogram at a playhead, per channel, with averaging and max hold; while paused, the periodogram and its time follow the pointer over the spectrogram
 * Hover readouts of time, UTC, frequency and the power in dB of the spectrogram pixel under the pointer
 * Draw your own annotations (Shift+drag a box, add a label and notes); resize, move, or drag them to another channel, and save them into the `.sigmf-meta` with Ctrl+S
 * A 3D Spectrum panel that draws the visible window as a GPU-rendered surface (Metal on macOS, OpenGL on Linux) you can orbit and zoom, with frequency, time and dB axes and a hover readout

The [inspectrum-mc user guide](docs/inspectrum-mc-guide.md) explains how to use
the features this fork adds.

## Install
inspectrum-mc is not available from any package manager, so build it from
source as described below. The `inspectrum` packages in Linux distributions,
Homebrew, MacPorts and conda are upstream inspectrum, without the features
above. These instructions cover Linux and macOS.

## Build from source
### Prerequisites

 * CMake 3.5 or newer and a C++14 compiler
 * Qt 6 or Qt 5 (Core, Concurrent and Widgets)
 * The optional 3D Spectrum panel requires Qt 6.7 or newer, Qt Shader Tools
   (including the `qsb` shader compiler), and matching Qt GUI private headers.
 * FFTW 3.x, single precision (`fftw3f`)
 * [liquid-dsp](https://github.com/jgaeddert/liquid-dsp) v1.3.0 or newer
 * pkg-config

### Install the prerequisites

Ubuntu or Debian:

    sudo apt install build-essential cmake pkg-config libfftw3-dev libliquid-dev libgl1-mesa-dev qt6-base-dev

For Qt 5, use `qtbase5-dev` instead of `qt6-base-dev`.

For **3D Spectrum** on Debian 13 or Ubuntu 25.04 or later, install these
additional packages before running CMake. The Shader Tools package pulls in
the shader compiler automatically.

    sudo apt install qt6-shadertools-dev qt6-base-private-dev

macOS with Homebrew:

    brew install cmake pkgconf fftw liquid-dsp qt

macOS with MacPorts:

    sudo port install cmake pkgconfig fftw-3-single liquid-dsp qt6-qtbase qt6-qtshadertools

### Build

    git clone https://github.com/roythompson/inspectrum-mc.git
    cd inspectrum-mc
    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build --parallel
    ctest --test-dir build --output-on-failure

With Homebrew, add `-DCMAKE_PREFIX_PATH="$(brew --prefix qt)"` to the first
`cmake` command so CMake finds Homebrew's Qt.

To verify 3D support, look for `3D spectrum panel: enabled` in the CMake
configuration output. If you installed the 3D dependencies after an earlier
build, reconfigure and do a clean rebuild to regenerate the Qt files.

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DENABLE_3D_SPECTRUM=ON
    cmake --build build --clean-first --parallel

### Run

On Linux the build produces `build/src/inspectrum-mc`:

    ./build/src/inspectrum-mc [file...]

To install it under `/usr/local/bin`, run `sudo cmake --install build`.

On macOS the build produces the application bundle
`build/src/inspectrum-mc.app`. Launch it with `open build/src/inspectrum-mc.app`
so macOS uses its Dock and application-switcher icon, or copy it to
`/Applications`. Pass a capture on first launch with
`open -a build/src/inspectrum-mc.app file`. To use command-line options and see
terminal output, run the executable inside the bundle directly:

    ./build/src/inspectrum-mc.app/Contents/MacOS/inspectrum-mc [file...]

Use `-DBUILD_MACOS_BUNDLE=OFF` when configuring CMake if a bare executable is
required instead.

Command-line options:

 * `-r`, `--rate <Hz>` - sample rate
 * `-f`, `--format <fmt>` - file format, overriding the file extension
 * `--sigmf-namespace <name>` - SigMF extension namespace (see
   [Extension metadata](docs/inspectrum-mc-guide.md#extension-metadata))

### macOS notes

On macOS with Qt 6.11.0/6.11.1, the Qt image-to-Cocoa conversion bug
QTBUG-147602 affects runtime icons and bitmap cursors. These builds retain the
bundle icon and use the native open-hand cursor when hovering inside a time
selection. Other platforms and Qt versions retain the four-arrow cursor.
The selection movement and resize behavior is unchanged. After building, run
`QT_QPA_PLATFORM=cocoa ./build/src/cursors_test` to exercise native cursor
conversion; the regular CTest cursor test uses the offscreen backend.

### macOS package

`./scripts/package-macos.sh` builds and tests the application, bundles Qt,
FFTW, liquid-dsp, and their runtime dependencies, and writes a self-contained
DMG and `SHA256SUMS` to `dist/`. It requires the Homebrew prerequisites. The DMG
is ad-hoc signed, not notarized; set `CODESIGN_IDENTITY` to use a Developer ID
signature.

## Input
inspectrum-mc supports the following file types:
 * `*.sigmf-collection` - ordered, SHA-512-verified SigMF Recordings
 * `*.sigmf-meta, *.sigmf-data` - SigMF recordings
 * `*.cf32`, `*.fc32`, `*.cfile` - Complex 32-bit floating point samples (GNU Radio, osmocom_fft)
 * `*.cf64`, `*.fc64` - Complex 64-bit floating point samples
 * `*.cs32`, `*.sc32`, `*.c32` - Complex 32-bit signed integer samples (SDRAngel)
 * `*.cs16`, `*.sc16`, `*.c16` - Complex 16-bit signed integer samples (BladeRF)
 * `*.cs8`, `*.sc8`, `*.c8` - Complex 8-bit signed integer samples (HackRF)
 * `*.cu8`, `*.uc8` - Complex 8-bit unsigned integer samples (RTL-SDR)
 * `*.f32` - Real 32-bit floating point samples
 * `*.f64` - Real 64-bit floating point samples (MATLAB)
 * `*.s16` - Real 16-bit signed integer samples
 * `*.s8` - Real 8-bit signed integer samples
 * `*.u8` - Real 8-bit unsigned integer samples

If an unknown file extension is loaded, inspectrum-mc will default to `*.cf32`.

Note: 64-bit samples will be truncated to 32-bit before processing, as inspectrum-mc only supports 32-bit internally.

## Using inspectrum-mc

The [inspectrum-mc user guide](docs/inspectrum-mc-guide.md) explains the
features this fork adds:

 * [Opening several files and SigMF Collections](docs/inspectrum-mc-guide.md#opening-files)
 * [Channels and layouts](docs/inspectrum-mc-guide.md#channels-and-layouts)
 * [Time zoom and max-hold](docs/inspectrum-mc-guide.md#time-zoom-and-max-hold)
 * [Readouts and frequency axis](docs/inspectrum-mc-guide.md#readouts-and-frequency-axis)
 * [Annotations](docs/inspectrum-mc-guide.md#annotations-in-the-spectrogram), [adding your own](docs/inspectrum-mc-guide.md#adding-your-own-annotations), and the [Annotations panel](docs/inspectrum-mc-guide.md#the-annotations-panel)
 * [The Metadata panel](docs/inspectrum-mc-guide.md#the-metadata-panel)
 * [The Periodogram panel](docs/inspectrum-mc-guide.md#the-periodogram-panel)
 * [The 3D Spectrum panel](docs/inspectrum-mc-guide.md#the-3d-spectrum-panel)
 * [Mouse and keyboard reference](docs/inspectrum-mc-guide.md#mouse-and-keyboard-reference)
 * [Extension metadata](docs/inspectrum-mc-guide.md#extension-metadata) (`mc:` keys and `--sigmf-namespace`)
