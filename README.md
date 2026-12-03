# inspectrum-mc

inspectrum-mc is a fork of [inspectrum](https://github.com/miek/inspectrum) by
Mike Walters that adds synchronized multi-channel viewing of SigMF Collections
and multiple recordings, an annotation timeline, and max-hold time zoom.
Inspectrum is a tool for analysing captured signals, primarily from
software-defined radio receivers. inspectrum-mc is distributed under GPL-3.0,
like inspectrum.

![inspectrum screenshot](/screenshot.jpg)

## Features
 * Large (100GB+) file support
 * Spectrogram with zoom/pan
 * Plots of amplitude, frequency, phase and IQ samples
 * Cursors for measuring period, symbol rate and extracting symbols
 * Export of selected time period, filtered samples and demodulated data
 * Sample-aligned SigMF Collection channels with per-channel visibility controls
 * Stacked or equally blended overlay layouts for enabled Collection channels
 * Extended time zoom-out with per-frequency-bin max-hold decimation
 * Shared Collection pan, zoom, cursors, FFT, power, scale, and annotation controls
 * Per-channel role headers and calibration/invalid/tune/gap event colors

## Install
inspectrum-mc is not available from any package manager, so build it from
source as described below. The `inspectrum` packages in Linux distributions,
Homebrew, MacPorts and conda are upstream inspectrum, without the features
above. These instructions cover Linux and macOS.

## Build from source
### Prerequisites

 * CMake 3.5 or newer and a C++14 compiler
 * Qt 6 or Qt 5 (Core, Concurrent and Widgets)
 * FFTW 3.x, single precision (`fftw3f`)
 * [liquid-dsp](https://github.com/jgaeddert/liquid-dsp) v1.3.0 or newer
 * pkg-config

### Install the prerequisites

Ubuntu or Debian:

    sudo apt install build-essential cmake pkg-config libfftw3-dev libliquid-dev libgl1-mesa-dev qt6-base-dev

For Qt 5, use `qtbase5-dev` instead of `qt6-base-dev`.

macOS with Homebrew:

    brew install cmake pkgconf fftw liquid-dsp qt

macOS with MacPorts:

    sudo port install cmake pkgconfig fftw-3-single liquid-dsp qt6-qtbase

### Build

    git clone https://github.com/roythompson/inspectrum-mc.git
    cd inspectrum-mc
    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build --parallel
    ctest --test-dir build --output-on-failure

With Homebrew, add `-DCMAKE_PREFIX_PATH="$(brew --prefix qt)"` to the first
`cmake` command so CMake finds Homebrew's Qt.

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
   **Extension metadata** below)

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

### Extension metadata
Optional SigMF extension keys (`event`, `datetime`, `packet_datetime`, `gps`,
`gps_status`, `ins`, `vrt_state_event_indicators`, `antenna_role`,
`antenna_role_label`, `stream_id_hex`, `adrv`, `lane`, `offset`,
`timeline_length`) are read under the `mc:` namespace, for example
`mc:event`. Pass `--sigmf-namespace <name>` to read them under a different
namespace.

Successfully opened recordings and SigMF Collections appear under **File →
Open Recent** for quick access across application launches. The list retains
the ten most recent files and can be cleared from the same menu.

Use **File → Add file…** (`Ctrl+Shift+O`) or right-click a spectrogram and
choose **Add file…** to append one or more recordings to the current session
rather than replacing it. Added recordings appear as new channels in the existing
Stacked or Overlay layout; the current layout, color mode, and visibility of
existing channels are preserved. Added SigMF Collections contribute all of
their recordings. Every added channel must use the current sample rate. Its
SigMF `core:offset` is honored when available; files without offset metadata
start at sample zero on the common timeline.

Collection support requires separate Recordings with equal sample rates and
one channel per Dataset. Each Recording can use any supported SigMF datatype:
`cf32_le`, `ci32_le`, `ci16_le`, `ci8`, `cu8`, `rf32_le`, `ri16_le`, `ri8`, or
`ru8`. Datatypes may differ between Recordings; each is decoded independently.
The viewer uses `core:offset` as a small integer position on the Collection
timeline. Areas before a Recording
starts or after it ends are left blank. Interleaved `core:num_channels`, mixed
sample rates, unsupported datatypes, SigMF archives, and resampling are rejected
with a clear error.

After opening a Collection, use **Collection channels** in the Controls dock to
show or hide individual Recordings. **Stacked** gives each enabled channel its
own row; **Overlay** places them on one shared plot and combines their
spectrogram colors with equal weight. Enable **Colorize channels** to give each
Recording a distinct intensity-preserving hue in either layout; the checkbox
labels show the same color assignment. In Overlay mode, **Overlay colors**
offers three interpretations:

* **Dominant channel** colors each time/frequency pixel using its strongest
  Recording. A saturated hue indicates a clear winner; similar channel
  strengths fade toward gray or white.
* **RGB mix** maps the first three Recordings to red, green, and blue. Pairwise
  overlaps become yellow, magenta, or cyan, while three-way overlap is white.
* **Blended hues** retains the original equal-weight additive overlay.

Opening another Collection resets all channels to enabled and restores the
stacked, standard-palette layout, with Dominant channel selected as the next
overlay color mode.

The time zoom slider automatically extends below the original 1:1 limit far
enough to fit the entire Recording or Collection in the current spectrogram
width. The lowest slider position is an exact integer **Fit** level; the other
zoom steps remain powers of two. This avoids discarding more time detail than
necessary just to reach the next power of two. At these max-hold levels every
screen column retains the maximum power observed in each frequency bin over its
represented FFT frames. Resizing the window recalculates the Fit level and the
available zoom-out range. Both the zoom control and the plot show an amber
max-hold indicator while this decimation is active. Dragging through max-hold
levels previews the requested level in the control but defers the expensive
spectrogram update until the slider is released, avoiding work for intermediate
levels that would immediately be discarded. Native zoom levels from **1:1**
upward continue to update while the slider is dragged.
Every newly opened Recording or Collection resets the time zoom to **1:1
native**.

Hold the platform's primary shortcut modifier—**Command** on macOS or **Ctrl**
on Windows/Linux—and drag across a spectrogram to draw a cyan time-selection
window spanning the full height of all visible channel spectrograms. Releasing
selects the closest supported time zoom and centers that interval. Frequency
remains unchanged; successive modifier-drags can zoom further in time. Click
without dragging while holding the same modifier to zoom out by one 2x step,
anchored at the clicked time. The final step stops at the exact Fit level.
Double-click a spectrogram to fit the entire Recording or Collection in the
current view and jump to its beginning.

Max-hold levels above 1:16 render on background workers. The plot remains
interactive and displays partial tiles as they become available; the amber
badge includes **POPULATING** until all requested visible tiles are complete.
Visible tiles are populated from earliest to latest—left to right—while a newly
panned viewport takes priority over queued off-screen work.

The Controls dock reports the relative **Hover time**, calculated **Hover UTC**,
and absolute **Hover frequency** for the spectrogram pixel under the pointer.
Hover time also includes the exact timeline sample index and uses the center of
the represented interval at max-hold zoom levels. Hover UTC uses the closest
timestamped SigMF capture or annotation as an anchor and remains unavailable
when the recording has no usable UTC timing metadata.

Extension-metadata annotations use amber for calibration, red/gray for invalid data, blue
for context/tune transitions, and magenta for packet gaps. Standard annotations
continue to use a white outline. The **Display Annotations** checkbox toggles
annotation markers in both the spectrogram and timeline overview; timeline
magnitudes, viewport selection, navigation, and the detail table remain visible.
When several spectrogram annotations occur close together, their labels are
staggered into available vertical lanes and shifted to remain on screen. Labels
are elided or suppressed when no lane remains, but their markers stay clickable
and their complete details remain available in the annotation table.

The dockable **Annotations** view combines a full-recording, per-channel event
overview with a chronological detail table containing time, elapsed time since
the previous table row in both time and samples, channel, event, label, duration
in both time and samples, frequency, and comment.
The detail table stays collapsed for recordings with no annotations and appears
automatically when an annotated file or collection is opened; the magnitude
overview remains available in either case. The Time, UTC Time, Δ Time, and
Δ Samples columns are fitted to the values whenever a new session is opened;
subsequent filtering preserves manual width adjustments.
The **UTC Time** column shows `mc:datetime` when an annotation carries an
explicit UTC timestamp, including PPS events; annotations without one remain
blank. For context annotations from older conversions, inspectrum-mc also uses the
`core:datetime` value on the matching SigMF capture. The relative **Time** column
continues to show the sample-derived offset from the start of the recording or
collection.
Click an annotation table header to sort by that column; equal values are
always ordered chronologically by time.
Right-click a table header and choose **Delete column** to hide it. Right-click
any remaining header, or the empty header area, and choose **Restore deleted
columns** to show all columns again.
Invalid-data and calibration intervals are shown in separate state
tracks above the per-channel magnitude overview. Matching intervals from
multiple collection channels are collapsed into one state bar. A derived
`tune_transition` interval is not displayed because it only means that an
invalid window contained a frequency change; the blue frequency-context marker
shows when each channel reported the tune. In the spectrogram, long state
intervals use compact labeled bars and start/end boundaries instead of
full-height translucent fills, so overlapping states do not obscure the
signal. Raw VITA state/event rows are labeled with transitions
such as `Valid data disabled`, `Calibration started`, and `Valid data enabled`.
When a derived invalid-data or calibration interval begins at the same sample,
its redundant raw `Valid data disabled` or `Calibration started` marker is
suppressed; unmatched state transitions remain visible.
Drag any table-header boundary to resize that column. Click an annotation in
the spectrogram, an overview marker, or a table row to select the matching table
row and center that annotation's time, channel, and frequency in the spectrogram
without changing the current zoom. A hidden collection
channel is automatically enabled when one of its annotations is selected. The
active marker is redrawn in bright red above the other markers in both the
timeline and spectrogram, so its location remains obvious after the jump. Close
or restore the dock from **View → Annotations**. The panel is locked to the main
window to prevent accidental detachment while resizing. Context changes are shown as vertical
one-device-pixel markers with no duration; their wider click target remains easy
to select without allowing dense context changes to obscure the magnitude plot.
Events that describe an interval remain filled bars.
Click empty space in the overview to center the spectrogram on that exact point
in the collection timeline.
Right-click an annotation marker or any cell in its detail-table row and use
**Show only matches** to keep just its event, label, channel, or exact frequency,
or use **Add filter (hide matches)** to exclude that value. Filters on different columns
combine, affect both the overview and table, and also affect **Next
annotation**. Choosing a new show-only value replaces the previous inclusion
for that same column. Use **Clear filters** above the overview to restore every
annotation.
**Next annotation** advances from the current selection when that annotation is
in view, including at fit-to-file zoom where the viewport cannot move. Without
an in-view selection, navigation starts after the visible range's center.

Each channel row also includes a coarse magnitude envelope behind its event
markers. It is computed in the background from windowed IQ power and auto-scaled
per channel, so bursts and other high-energy regions stand out without delaying
file opening. It is intended as a navigation aid rather than a calibrated power
measurement.
Drag the horizontal splitter between the overview and detail table to resize
the timeline vertically. The channel rows and magnitude envelopes expand to
use the available height; drag the dock's top edge to resize the whole panel.
The outlined translucent box shows the portion of the timeline currently visible
in the spectrogram and follows panning and zooming in real time.
Press and drag across the overview to draw an amber time-selection box. Releasing
the mouse selects the nearest supported native or max-hold time zoom, keeps the
edge where the drag began fixed, and removes the amber preview. A click without
dragging continues to jump to a single time or annotation. Drag either handle on
the white viewport box to resize it: moving the right edge keeps the start fixed,
while moving the left edge keeps the end fixed. Drag the interior of the white
box to pan the current spectrogram view left or right in real time without
changing its zoom.

When SigMF capture metadata includes `core:frequency`, the **Tune frequency**
field shows that value and new sessions default to absolute RF frequency labels.
The **Absolute frequency** checkbox toggles the spectrogram frequency labels
between absolute frequency and center-relative offsets. For captures without
frequency metadata, enter a tune frequency in hertz to enable the
absolute-frequency option. If the SigMF recording contains frequency changes,
absolute labels use the center frequency in effect at the left edge of the
current view. Adding another channel preserves the current axis choice.

Use **Next annotation** in the annotation panel to jump to the first annotation
after the center of the current spectrogram view. Navigation wraps to the first
annotation after reaching the end.

The file-open dialog also supports selecting multiple recordings at once. They
are shown as channels using the same **Stacked** and **Overlay** controls as a
SigMF Collection. SigMF `core:offset` values align recordings on the shared time
axis, and metadata sample rates must agree. Files without metadata start at time
zero and inherit the common rate from the other selected recordings or from the
**Sample rate** field. Selecting both the `.sigmf-meta` and `.sigmf-data` member
of one recording does not create a duplicate channel.
