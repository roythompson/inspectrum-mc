# inspectrum-mc user guide

This guide covers the features inspectrum-mc adds to
[inspectrum](https://github.com/miek/inspectrum). For building and running, see
the [README](../README.md).

On macOS, read **Ctrl** as **Command** in the shortcuts below.

- [Opening files](#opening-files)
- [Channels and layouts](#channels-and-layouts)
- [Time zoom and max-hold](#time-zoom-and-max-hold)
- [Readouts and frequency axis](#readouts-and-frequency-axis)
- [Annotations in the spectrogram](#annotations-in-the-spectrogram)
- [The Annotations panel](#the-annotations-panel)
- [The Metadata panel](#the-metadata-panel)
- [The Periodogram panel](#the-periodogram-panel)
- [The 3D Spectrum panel](#the-3d-spectrum-panel)
- [Mouse and keyboard reference](#mouse-and-keyboard-reference)
- [Extension metadata](#extension-metadata)

## Opening files

There are three ways to view several recordings together. Each recording becomes
a channel on one shared timeline.

| How | What happens |
|---|---|
| Open a `.sigmf-collection` file | Every recording in the collection opens as a channel. |
| Select several files in **File → Open** | The selected recordings open together as channels. |
| **File → Add file…** (`Ctrl+Shift+O`), or right-click a spectrogram → **Add file…** | The recordings are added to the current session as new channels. |

On the command line, pass several files: `inspectrum-mc a.sigmf-meta b.sigmf-meta`.

**Alignment.** Each recording's SigMF `core:offset` places it on the shared
timeline. Files without metadata start at sample zero. Areas before a
recording starts or after it ends are left blank.

**Sample rates must match.** Every channel must have the same sample rate. Files
without metadata take the rate of the other recordings, or the **Sample rate**
field.

**Adding files** keeps the current layout, color mode and channel visibility.
Adding a collection adds all of its recordings. Selecting both the `.sigmf-meta`
and `.sigmf-data` file of one recording opens it once.

**Open Recent.** **File → Open Recent** lists the ten most recently opened
recordings and collections, and can be cleared from the same menu.

### SigMF Collection requirements

- Each recording is a separate SigMF Recording with one channel. Interleaved
  `core:num_channels` data is rejected.
- Each recording's metadata must match the SHA-512 hash listed in the
  collection.
- All recordings must have the same sample rate. Resampling is not supported.
- Supported datatypes: `cf32_le`, `ci32_le`, `ci16_le`, `ci8`, `cu8`,
  `rf32_le`, `ri16_le`, `ri8` and `ru8`. Recordings may use different datatypes.
- SigMF archives (`.sigmf`) are not supported.

A file that breaks one of these rules is rejected with an error message.

## Channels and layouts

Use **Collection channels** in the Controls dock (**View → Controls**,
`Ctrl+Shift+C`) to show or hide individual channels.

| Control | Effect |
|---|---|
| **Stacked** | Each visible channel gets its own spectrogram row. |
| **Overlay** | All visible channels share one spectrogram. |
| **Colorize channels** | Gives each channel its own hue, in either layout. The checkbox labels show the same colors. |
| **Overlay colors** (Overlay only) | How overlapping channels are colored; see below. |

Overlay color modes:

- **Dominant channel**: each pixel takes the hue of its strongest channel. A
  saturated color means one channel clearly wins; similar strengths fade toward
  gray or white.
- **RGB mix**: the first three channels map to red, green and blue. Two
  channels overlapping show yellow, magenta or cyan; all three show white.
- **Blended hues**: channels are added together with equal weight.

To reorder channels in **Stacked** layout, either:

- drag a channel in the **Collection channels** list in the Controls dock, or
- drag a channel's name label (top left of its row in the spectrogram) up or
  down. The pointer changes to a vertical arrow over the label, and a yellow
  line marks where the channel will land when you release. Hold the pointer near
  the top or bottom edge to scroll to rows outside the window.

The list and the spectrogram always show the same order. Channel colors and the
Annotations panel keep the file order. Files added with **Add file…** join at
the bottom.

Opening a new collection shows every channel again and resets to **Stacked**
with the standard palette and the file order. **Dominant channel** is preselected for the next time
you switch to **Overlay**.

## Time zoom and max-hold

The time zoom slider goes below 1:1, down to a **Fit** level that shows the
whole recording or collection in the window. Levels between 1:1 and Fit are
powers of two; Fit itself is the exact level that fits the window. Resizing the
window recalculates it. Every newly opened file starts at **1:1**.

Below 1:1, each screen column shows the **maximum** power in each frequency bin
over the FFT frames it covers, so short bursts stay visible. An amber
**max-hold** badge on the zoom control and the plot shows when this is active.

- Dragging the slider through max-hold levels updates the plot when you release
  it. Levels from 1:1 upward update while you drag.
- Levels beyond 1:16 render in the background. The plot stays usable and fills
  in from left to right; the badge reads **POPULATING** until it is complete.
  Panning to a new area moves that area to the front of the queue.

Other ways to zoom in time:

- **Ctrl+drag** across the spectrogram draws a cyan selection. Releasing zooms
  to the nearest level that fits it and centers it. Frequency is unchanged.
- **Ctrl+click** zooms out one 2× step around the clicked time, stopping at Fit.
- **Double-click** fits the whole recording or collection and jumps to its
  start.

## Readouts and frequency axis

The Controls dock shows readouts for the spectrogram pixel under the pointer:

| Readout | Shows |
|---|---|
| **Hover time** | Time from the start, and the exact sample index. At max-hold levels, the center of the interval the column covers. |
| **Hover UTC** | Absolute UTC time, calculated from the nearest timestamped SigMF capture or annotation. Unavailable if the file has no UTC timing. |
| **Hover frequency** | Absolute frequency under the pointer. |
| **Hover power** | Power in dB of the pixel under the pointer, on the Power max/min scale; with time decimation, the loudest FFT line in that column. Shows "—" past 1:16 decimation. |

When a capture has `core:frequency`, **Tune frequency** shows it and new
sessions label the frequency axis in absolute RF frequency. The **Absolute
frequency** checkbox switches between absolute frequencies and offsets from the
center. For files without frequency metadata, type a tune frequency in hertz to
enable absolute labels. If the recording changes frequency, the axis uses the
frequency in effect at the left edge of the view. Adding a channel keeps the
current choice.

## Annotations in the spectrogram

SigMF annotations are drawn on the spectrogram. Standard annotations have a
white outline. Events from [extension metadata](#extension-metadata) are
colored:

| Color | Event |
|---|---|
| Amber | Calibration |
| Red | Invalid data |
| Blue | Frequency change (context) |
| Magenta | Packet gap |
| Light gray | State/event update |
| Bright red | The selected annotation |

- Labels of nearby annotations are staggered so they don't overlap. When there
  isn't room, a label is shortened or hidden, but its marker stays clickable and
  the full details are in the annotation table.
- Long calibration and invalid-data intervals are drawn as compact labeled bars
  with start and end lines, so they don't cover the signal.
- **Display Annotations** in the Controls dock hides or shows the markers in the
  spectrogram and the timeline overview. The table, magnitude envelopes and
  navigation stay available.

### Adding your own annotations

**Shift+drag** on a channel's spectrogram to draw a box around a block of
spectrum. When you let go, a dialog asks for a **Label** (required) and
**Notes**. The annotation appears at once in the spectrogram, the Annotations
panel and the timeline overview, with the event `manual`.

- Drag an edge or corner of an annotation you added to resize it, or drag
  inside it to move it in time and frequency. The pointer changes over these
  areas. A plain click still selects the annotation.
- With stacked channels, drag inside an annotation and drop it on another
  channel to move it there. It keeps its label, notes, duration and bandwidth,
  and both recordings' annotations then need saving.
- Right-click an annotation you added for **Edit annotation…** or **Delete
  annotation**. Annotations that came with the recording can't be changed.
- Nothing is written until you choose **File → Save Annotations** (`Ctrl+S`).
  If you close the window or open other files with unsaved annotations,
  inspectrum-mc asks whether to save them first.
- Annotations are saved into the recording's `.sigmf-meta` as standard SigMF
  annotations (`core:sample_start`, `core:sample_count`,
  `core:freq_lower_edge`, `core:freq_upper_edge`, `core:label`,
  `core:comment`), in sample order, with `core:generator` set to
  `inspectrum-mc`. That marker is how inspectrum-mc knows which annotations it
  may edit when the file is opened again.
- The first save keeps the original file as `.sigmf-meta.bak`. Later saves
  leave that backup alone. The file is rewritten as indented JSON, so its
  layout and key order may change; its content does not.
- In a collection, each annotation goes into the recording of the channel you
  drew on, and the recording's `hash` in the `.sigmf-collection` is updated so
  the collection still opens. The `.sigmf-collection` also gets a `.bak` on
  its first change.
- In Overlay, the box goes to one of the visible channels and the dialog's
  title names it. Switch to Stacked to choose the channel.
- Files without SigMF metadata (`.cfile`, `.cs16` and the like) can't be
  annotated, because there is no `.sigmf-meta` to save into.

## The Annotations panel

Open or close the panel with **View → Annotations** (`Ctrl+Shift+A`). It sits
at the bottom of the main window and has two parts: a timeline overview
and a detail table. Drag the splitter between them to resize, or drag the
panel's top edge to resize the whole panel. The panel opens with every file.
When the open files have no annotations, it shows only the overview, without
the table or the **Clear filters** and **Next** buttons.

### Timeline overview

The overview shows the whole recording or collection:

- **One row per channel**, with that channel's event markers. Frequency changes
  and other point events are thin vertical lines; events with a duration are
  filled bars.
- **A magnitude envelope** behind each row, showing where the signal is strong.
  It is computed in the background and scaled per channel. It is a navigation
  aid, not a calibrated power measurement.
- **State tracks** above the channel rows for **Valid data** (invalid-data
  intervals) and **Calibration**. Matching intervals from several channels are
  combined into one bar.
- **A white box** marking the part of the timeline currently shown in the
  spectrogram. It follows panning and zooming.

| Action | Result |
|---|---|
| Click empty space | Centers the spectrogram on that time. |
| Click a marker | Selects that annotation (see below). |
| Drag across the overview | Draws an amber selection; releasing zooms to fit it. |
| Drag the white box | Pans the spectrogram without changing the zoom. |
| Drag an edge of the white box | Changes the zoom, keeping the opposite edge fixed. |

### Detail table

The table lists annotations in time order, with these columns: Time, UTC Time,
Δ Time and Δ Samples (since the previous row), Channel, Event, Label, Duration
(time and samples), Frequency and Comment.

- **UTC Time** shows the annotation's `mc:datetime`, when it has one. For
  frequency-change annotations without it, the matching capture's
  `core:datetime` is used. **Time** is always the offset from the start.
- **Sort** by clicking a column header; equal values stay in time order.
- **Resize** a column by dragging its header edge. Time columns are refitted
  each time a new file opens.
- **Hide a column** by right-clicking its header → **Delete column**. Right-click
  any header → **Restore deleted columns** to bring them back.

### Selecting and navigating

- Click an annotation in the spectrogram, a marker in the overview, or a table
  row. The matching row is selected and the spectrogram centers on the
  annotation's time, channel and frequency without changing the zoom. A hidden
  channel is shown automatically.
- **Next** jumps to the next annotation after the selected one when
  that annotation is in view. Otherwise it starts after the center of the view.
  It wraps around at the end.

### Filtering

For packet collections, select the file's extension namespace when prompted
(`gungnir` for the host capture tools). The toolbar appears above the timeline.
Select **Filters** in the upper left corner of the timeline ruler to hide
or show the entire toolbar. Hiding it gives the space back to the main
plot when docked. The app remembers this preference and keeps filters active.
The number beside **Filters** shows the active filter count. Use **×** to
clear filters or **▶** to jump to the next annotation even while collapsed.
Address searches wrap onto a second row in narrow windows.

- Each distinct protocol and optional subprotocol in the metadata gets a
  checkbox. Select any combination. **Other** covers unclassified annotations
  in a mixed recording. Scroll horizontally for more choices.
- **RF channel** lists the radio protocol and channel number. Wi-Fi 6
  and BLE 6 are separate choices. The table's Channel column still names
  the receiver stream.
- Type part of an ID to search without regard to case, or select an exact ID
  from a dropdown. Counts show distinct start samples for that ID across
  the recording, so identical copies on paired antennas count once.
- **Advertiser** includes requests addressed to the advertiser.
  **Link AA** identifies a connection shared by both endpoints.
  A short 802.15.4 address may be reused on a different network.

These filters combine with the right-click filters and update the table,
timeline, 2D and 3D plots and **Next**. **Clear filters** resets
both sets. The toolbar reads top-level annotation fields in the selected
namespace. For example, `gungnir:protocol` set to `BLE` and
`gungnir:subprotocol` set to `Advertising` produce **BLE Advertising**.
Only the protocol is needed to create a checkbox. The optional fields
`channel`, `tx_id`, `rx_id`, `advertiser_address` and `access_address` use
the same prefix. Channel numbers are scoped to the base protocol. Older
files with only nested decoder records need updated metadata for these filters.

Right-click a marker or any cell in a table row:

- **Show only matches** keeps only annotations with that event, label, channel
  or exact frequency. Choosing another value in the same column replaces it.
- **Add filter (hide matches)** hides annotations with that value.

Filters on different columns combine. They apply to the overview, the table and
**Next**. **Clear filters** above the overview removes them all.

## The Metadata panel

**View → Metadata** (`Ctrl+Shift+M`), or the **Metadata** button beside
**Sample rate** in the Controls dock, opens a read-only panel that lists every key
in each recording's `.sigmf-meta`, including extension keys such as
`capture_details:gain`. It is available when at least one open file is a SigMF
recording.

Each recording or channel has a **Global** section and one **Capture** section
per entry in `captures`, labelled with its `core:sample_start`. Annotations are
not repeated here; they are in the Annotations panel. Arrays and objects, such
as `core:extensions`, are collapsed nodes you can expand. A file with no
`.sigmf-meta` shows **No SigMF metadata**.

To copy a value, select its row and press `Ctrl+C`, or right-click it and
choose **Copy Value**. Copying an array or object copies it as JSON.

## The Periodogram panel

**View → Periodogram** (`Ctrl+Shift+P`) opens a panel that plays the recording
back in time and plots the power spectrum (dB against frequency) at a playhead.
While this panel or the 3D Spectrum panel is on screen, a white playhead line is
drawn on the spectrogram. A panel tabbed behind another isn't on screen.

| Control | Effect |
|---|---|
| **Play** / **Pause** (`Space`) | Starts or stops playback. Pressing `Space` while the panel is closed opens it. Playing from the last sample starts again from the beginning. |
| Speed slider | Seconds of recording played per second, shown beside the slider. **1×** is real time; drag left down to 0.001× or right up to 4×. The scale is logarithmic, so each step changes the speed by the same proportion. |
| **Loop** | Continues from the start when playback reaches the end. Without it, playback stops on the last sample. |
| **Average** | The number of consecutive FFTs around the playhead whose power is averaged. |
| **Max hold** | Adds a fainter trace holding the highest power seen in each bin during playback. Choosing Density turns it on and choosing Lines turns it off; either can be changed after. With Lines it holds until **Reset**, which restarts it from the current spectrum; with Density it falls back toward the live spectrum at the **Persistence** rate. |
| **Density** / **Lines** menu | **Density** (the default) draws a fading density under the traces; **Lines** draws the traces alone. |
| **Persistence** | The slider beside that menu, with its value in seconds: with Density, the seconds the density, and Max hold's height above the live spectrum, take to fall to half, from 0 to 2 s (0.5 s at first). At 0 only the current redraw's FFTs are shown and Max hold follows the live spectrum; at the right end, **Hold**, neither falls. |

The time of the playhead is shown at the right of the panel.

The panel opens in its own window, over the middle of the main window.
Double-clicking that window's title bar fills the screen with it, and
double-clicking again restores its size. To dock it, drag it onto the main
window; it then stays docked when you close and reopen it.

- **Hover** the periodogram plot to read the frequency and power at the
  pointer. A dashed line marks the frequency, a dot marks each trace's value,
  and a box near the pointer lists the frequency and each channel's power in dB.
  Both snap to the nearest FFT bin and update during playback.
- **Click** the spectrogram to move the playhead there; during playback the
  click also stops it, even on an annotation or cursor. While paused, dragging
  still pans and annotations can be edited.
- **Hovering** the spectrogram while paused shows the spectrum under the pointer.
  Moving the pointer off the spectrogram returns to the playhead.
- During playback the spectrogram scrolls to keep the playhead in view.
- The plot uses the spectrogram's **FFT size**, window and **Power max** /
  **Power min** range, so the two views read the same. The frequency axis
  follows the **Absolute frequency** checkbox and **Tune frequency**.
- **Fixed RF span** sets the frequency axis as it does in the spectrogram.
  Checked, the axis covers every channel's whole tuning range, including
  retunes, and doesn't move when a channel retunes. Unchecked, the axis shows
  only the bands the channels cover at the playhead. Bands that don't overlap
  are drawn side by side, and two slanted strokes mark the frequencies
  skipped between them.
- With several channels, each visible channel gets its own trace in its channel
  color, with a legend. Hidden channels are left out.
- A real-valued recording shows only positive frequencies, as the spectrogram
  does.

**The density.** With the menu on **Density**, the plot is also a grid of how
often each power was seen at each frequency, in the manner of fosphor. Every FFT
adds one hit per frequency bin, at the height of its power, and hits fade by half
every **Persistence** seconds of real time, so the picture fades at the same pace
whatever the playback speed. A cell hit once is drawn a quarter of the way up the
colours (dark blue on a single channel), and brighter the more often it was hit,
on a log scale, so a rare burst is easy to see. Signals that keep coming back glow,
a lone burst flashes and fades, and the noise floor forms a band. The colours
are the spectrogram's; with several channels each channel's density is drawn in
its channel colour, and where two channels overlap their light adds. Powers
above **Power max** or below **Power min** are counted at the top or bottom edge.
The density uses single FFTs: **Average** applies to the trace only.

While playing, each redraw counts every FFT the playhead passed since the last
redraw. When more passed than can be counted in time (more than 8,192 per
channel, as at 4× on a fast recording), an even spread of them is counted and
**1 in N FFTs** shows next to the playhead time. While paused, the density is
built from the 256 FFTs around the playhead, or around the pointer while it
hovers the spectrogram. Changing the FFT size, power range, sample rate,
frequency mode or channels starts it afresh.

**Real time and what you see.** The plot is redrawn about 30 times a second. At
1× each redraw shows the FFT, or the **Average** of FFTs, at the playhead at
that moment, so at high sample rates most of the signal between two redraws is
never in the trace. A short burst can fall between redraws; the density counts
it, and slowing playback down or raising **Average** brings it into the trace.
**Max hold** keeps only what the trace showed, so it misses such a burst too.
With Density, Max hold jumps up with each burst the trace shows and then falls
back toward the live spectrum, so recent peaks stand out and old ones sink away.

## The 3D Spectrum panel

**View → 3D Spectrum** (`Ctrl+Shift+D`) opens a panel that draws the time window
on screen in the spectrogram as a surface: frequency runs left to right, time
runs from the back (earliest) to the front (latest), and power sets both the
height and the color. The panel is drawn on the GPU, with Metal on macOS and
OpenGL on Linux. Builds with Qt 5, or with Qt older than 6.7, don't have it.

- The surface follows the spectrogram: pan or zoom there and it rebuilds a
  moment after you stop. It uses the spectrogram's FFT size, **Power min** and
  **Power max** (Power max is the top of the surface and Power min the floor),
  and the channel's tint when overlay colors are on.
- With several channels, **Layout** at the top left chooses how they're shown:
  - **Single** shows one channel, chosen from the list beside it.
  - **Side by side** shows every channel shown in the spectrogram (ticked in
    the Controls dock), left to right in channel order, with a gap between
    them. Each has its own frequency axis; the time axis and dB scale are
    drawn once.
  - **Stacked** shows the same channels as layers, the first on top, spaced so
    that peaks never reach the layer above. The camera drops to look across
    the layers; **Reset view** returns to that view. The bottom layer carries
    the frequency and time axes, and each layer shows its Power min and max.
  - **Overlay** plots the visible channels on one frequency axis. Turn on
    **Absolute frequency** to see low and high bands side by side, with a
    small gap for skipped frequencies. Overlapping bands share the same
    space. The nearest surface hides those behind it. Turn off **Absolute
    frequency** to compare offsets from each channel’s center frequency.
    The label for each band lists its channels.

  In all multi-channel layouts, ticking or unticking a
  channel in the Controls dock adds or removes its surface, and hovering a
  surface reads that channel's cell, its name first. The badge reads MAX HOLD
  only when every channel shown has every FFT. While playing, every channel
  keeps 16 FFTs per row, so with many channels the surfaces may update less
  often.
- Axis labels show frequency along the front edge, time along the side edge
  and a dB scale at the corner. They move to whichever edges face you as you
  orbit. Frequencies are absolute or relative to match the spectrogram's
  setting, and the frequency override applies. With several channels, the
  top-left corner names the one shown.
- **Annotations** draws the recording's annotation boxes on the surface:
  **Outlines** drapes each box's edges on the surface, and **Cages** stands each
  box from the floor to Power max. **Off** hides them in 3D only. The 3D shows
  the same annotations as the spectrogram: none while the Controls dock's
  annotations checkbox is unticked, and only those the annotation timeline's
  filters let through. State lanes (invalid data, calibration) and full-height
  markers (context, state events) are not drawn in 3D. Each box takes the
  annotation's own colour from the file (`<namespace>:color`, for example
  `gungnir:color` with `--sigmf-namespace gungnir`), or the spectrogram's
  colour if it has none. When annotations name transmitters, the control
  beside **Annotations** can switch to **Transmitters**: each transmitter gets
  its own colour, the same on every channel, and boxes naming none are grey.
  The transmitter is the annotation's `<namespace>:tx_id`, or else a `TX <id>`
  field in its label (as in `802.11b #277 | Beacon | TX fc:3d:73:d7:9e:09`).
  Labels float above their boxes on a thin line, each
  field of the label (split at " | ") on its own line, a long field cut short
  with "…". Where labels would overlap, the nearest is drawn
  and the others are left out; hovering a box still names it. Annotations you
  draw or edit in the spectrogram appear in 3D at once.
- Hover over the surface to mark a cell; the line under the surface reads its
  frequency, time and power, the power being the dB the cell's height and
  color come from, and the label of the annotation box it lies in, if any (the
  smallest, where boxes overlap). With **Comments** ticked in the Controls dock,
  a tooltip shows that annotation's comment, as in the spectrogram. A crosshair
  marks the same point in the spectrogram, and hovering the spectrogram marks
  its point on the surface the same way.
- While the panel floats, a scrollbar under the surface moves through the
  recording, its handle as long as the window; docked, it is hidden, since the
  spectrogram beside it does the same. Wherever the panel is, **Alt+wheel**
  (Option+wheel on a Mac) over the surface steps a tenth of the window, toward
  you for later. Either one scrolls the spectrogram too. While playing, they move the playhead instead, and playback
  carries on from there.
- Drag to orbit, Shift+drag or right-drag to pan, and use the wheel to zoom.
  Double-click or **Reset view** returns to the starting view. **Height** sets
  how far Power max stands above Power min.
- When the panel floats in its own window, double-clicking its title bar fills
  the screen with it, and double-clicking again restores its size. To dock it,
  drag it onto the main window. **View → Periodogram and 3D Side by Side** docks
  the Periodogram and the 3D Spectrum across the top of the main window, side by
  side at equal widths, opening whichever is closed.
- The badge at the top right reads **MAX HOLD** when every FFT in the window is
  in the surface; each cell holds the loudest power that falls in it, as the
  zoomed-out spectrogram does. A wide window first shows a quick preview built
  from 8192 FFTs, and the badge reads **SAMPLED**: each time row holds an even
  spread of FFTs, so a short burst can be missed. The panel then adds every FFT,
  using all but one of the computer's cores, and the badge counts the rows done
  (**SAMPLED 37%**) until it reads MAX HOLD. On a recent multi-core Mac the
  whole of a 3-second, 61.44 MS/s recording takes under a second.
- The row under the panel's controls has the same **Play** / **Pause**, speed slider,
  **Loop** and playhead time as the Periodogram. Both rows control the one
  playback and show each other's changes; Play here doesn't open the Periodogram.
- While playback runs, the surface follows the playhead instead of
  the spectrogram's page: it shows a stretch as long as the spectrogram's
  window, ending at the playhead, and slides forward as the recording plays,
  so the newest time is always the front edge. Rows hold up to 16 FFTs while
  playing, so a wide window reads **SAMPLED**. Pause and the surface stays where
  it stopped and fills in to MAX HOLD; pan or zoom the spectrogram afterwards
  to bring back its window. At real time a window shorter than a frame of
  playback (about 33 ms) is replaced whole each frame rather than sliding.

## Mouse and keyboard reference

| Input | Where | Action |
|---|---|---|
| `Ctrl+Shift+O` | Anywhere | Add files to the session |
| `Ctrl+Shift+C` | Anywhere | Show or hide the Controls dock |
| `Ctrl+Shift+A` | Anywhere | Show or hide the Annotations panel |
| `Ctrl+Shift+M` | Anywhere | Show or hide the Metadata panel |
| `Ctrl+C` | Metadata panel | Copy the selected value |
| `Ctrl+Shift+P` | Anywhere | Show or hide the Periodogram panel |
| `Space` | Anywhere | Play or pause the periodogram playback |
| `Ctrl+Shift+D` | Anywhere | Show or hide the 3D Spectrum panel |
| Click | Spectrogram | Move the periodogram playhead, stopping playback |
| Shift+drag | Spectrogram | Draw a box and add an annotation |
| Drag an edge or corner of your annotation | Spectrogram | Resize it |
| Drag inside your annotation | Spectrogram | Move it, onto another channel if dropped there |
| `Ctrl+S` | Anywhere | Save annotations into the `.sigmf-meta` |
| Right-click your annotation | Spectrogram | **Edit annotation…** or **Delete annotation** |
| Ctrl+drag | Spectrogram | Zoom to the selected time range |
| Ctrl+click | Spectrogram | Zoom out one step |
| Double-click | Spectrogram | Fit the whole file |
| Right-click | Spectrogram | **Add file…** |
| Drag a channel label | Spectrogram (Stacked) | Move the channel up or down |
| Drag a channel | Controls dock channel list | Move the channel up or down |
| Click | Spectrogram, overview or table | Select an annotation |
| Right-click | Overview marker or table row | Filter by that value |
| Drag | Overview | Zoom to the selected time range |
| Drag the white box | Overview | Pan |

## Extension metadata

inspectrum-mc reads optional extra keys in SigMF metadata to label channels and
show richer annotations. The keys use the `mc:` namespace by default, for
example `mc:event`. To read files that use another namespace, start
inspectrum-mc with `--sigmf-namespace <name>`; for example,
`--sigmf-namespace acme` reads `acme:event`.

Without `--sigmf-namespace`, if a file you open or add has none of these keys
under the namespace being read but does have them under another, inspectrum-mc
asks whether to read that one instead, naming it. **Yes** reads it for the rest
of the session; **No** opens the file without its extension keys and doesn't
offer that name again.

Every key is optional. Files without them open normally.

### Channel keys

Read from each recording's `global` object, or from its entry in a collection's
`core:streams`. A stream entry takes precedence over the recording's `global`
object. These keys apply when opening a SigMF Collection.

| Key | Type | Effect |
|---|---|---|
| `mc:antenna_role_label` | string | Channel name. |
| `mc:antenna_role` | string | Channel name, used when there is no `mc:antenna_role_label`. Without either, the recording's file name is used. |
| `mc:stream_id_hex` | string | Appended to the channel name as `Stream <value>`. |
| `mc:adrv`, `mc:lane` | integer | Appended as `ADRV<adrv> lane <lane>` when both are present. Read from `global` only. |

### Collection keys

| Key | Where | Type | Effect |
|---|---|---|---|
| `mc:offset` | `core:streams` entry | integer | Must equal the recording's `core:offset`; the collection is rejected otherwise. |
| `mc:timeline_length` | `collection` object | integer | Total timeline length in samples. Must cover every recording. Default: the end of the longest recording. |

### Annotation keys

Read from each entry in a recording's `annotations` array.

| Key | Type | Effect |
|---|---|---|
| `mc:event` | string | Event type; see the next table. |
| `mc:datetime` | string, ISO 8601 UTC | Shown in the **UTC Time** column and used to calculate **Hover UTC**. |
| `mc:packet_datetime` | string, ISO 8601 UTC | Read, but not currently displayed. |
| `mc:color` | string, a colour such as `#32E875` | The box's colour in the 3D Spectrum panel. |
| `mc:tx_id` | string | The transmitter, for colouring 3D boxes by transmitter. Without it, a `TX <id>` field in `core:label` is used. |
| `mc:gps` | object | GPS fix, shown in the Comment column for `gps` events and for `pps` events without a `core:comment`. Fields: `fix_datetime`, `latitude_degrees`, `longitude_degrees`, `altitude_meters`, `speed_over_ground_meters_per_second`, `heading_degrees`, `track_degrees`. |
| `mc:gps_status` | object | GPS receiver state for `gps` and `pps` events. Fields: `state_name` (e.g. `locked`, `holdover`) and `geolocation_valid` (boolean). |
| `mc:ins` | object | Inertial navigation fix for `navigation` events, with the same fields as `mc:gps`. When `fix_datetime` can be placed on the timeline, the event is drawn at the fix time rather than at the annotation's sample. |
| `mc:vrt_state_event_indicators` | object | State flags for `state_event` events: `valid_data_enable`, `valid_data_indicator` and `user_defined`. Bit 0 of `user_defined` means calibration is active. Without `mc:gps_status`, its low four bits give the GPS state: 0 unknown, 1 no fix, 2 acquiring, 3 locked, 4 holdover, 5 stale, 6 alarm. |

Event types (`mc:event`):

| Value | How it is shown |
|---|---|
| `calibration` | Amber interval labeled "Calibration active", also on the Calibration track. |
| `data_invalid` | Red interval labeled "Invalid data", also on the Valid data track. |
| `context` | Blue frequency-change marker labeled with the center frequency, e.g. "Frequency: 915 MHz". |
| `gap` | Magenta interval for a gap in the data. |
| `state_event` | Gray marker labeled with the change, e.g. "Calibration started" or "Valid data enabled". Skipped unless `valid_data_enable` is 1. A marker that just repeats the start of a calibration or invalid-data interval is hidden. |
| `gps` | Labeled "GPS update", with the fix in the Comment column. |
| `pps` | Point marker for a pulse-per-second time mark. Its `mc:datetime` anchors UTC times. |
| `navigation` | Point marker at the INS fix time, with the INS values in the Comment column. |
| `tune_transition` | Not shown; the `context` marker shows the actual frequency change. |
| anything else | Shown as a standard annotation. |

Without `mc:event`, the event type is taken from `core:label`. A label such as
`mc:calibration` gives the event `calibration`. These labels are also
recognized: `context:…` (context), `gap`, `state_event_indicators`
(state_event), `GPS update` (gps), and `dropped_fully_overlapped_packet` or
`trimmed_overlapping_samples` (overlap).

### Example

A recording with a channel name, a calibration interval and a GPS update:

```json
{
  "global": {
    "core:datatype": "ci16_le",
    "core:sample_rate": 10000000,
    "core:version": "1.2.6",
    "mc:antenna_role_label": "Channel A"
  },
  "captures": [
    {"core:sample_start": 0, "core:frequency": 915000000, "core:datetime": "2000-01-01T00:00:00Z"}
  ],
  "annotations": [
    {"core:sample_start": 1000000, "core:sample_count": 500000, "mc:event": "calibration"},
    {
      "core:sample_start": 5000000,
      "core:sample_count": 1,
      "mc:event": "gps",
      "mc:datetime": "2000-01-01T00:00:00.5Z",
      "mc:gps_status": {"state_name": "locked", "geolocation_valid": true},
      "mc:gps": {"latitude_degrees": 12.3456789, "longitude_degrees": -98.7654321, "altitude_meters": 100.0}
    }
  ]
}
```
