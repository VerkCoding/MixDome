# MixDome: design

This document describes how MixDome works and what was measured while it was built. The user guide is the [README](README.md).

Measurements in REAPER use two real multitrack songs: a band recording with 37 tracks ("the band") and a second song. Cubase measurements use 16 of the band's tracks. The recordings are licensed for education only and are not part of the repository.

## 1. What MixDome is

MixDome shows the stage of a mix in 3D while it plays: where each part sits from left to right (X), how high it sits in frequency (Y), its level in the mix (Z: louder is drawn nearer), and how wide it is. It is two plug-ins in one VST3 file:

- MixDome Node: on each track the user wants on the stage, last in that track's chain. It measures, passes the audio through untouched, and writes its numbers to the link.
- MixDome Stage: on the master track. It measures the mix, reads every Node, works out the stage and draws it in its window.

Placing a Node is how the user chooses what is shown. MixDome never changes the audio, the mix or the project.

## 2. The axes

The axes come from ReaperForVisual (by the same author), where each was checked against rendered truth:

| Axis | Definition | Drawn as |
|---|---|---|
| X | perceived azimuth by the tangent law, speakers at +-30 deg: tan(x) / tan(30 deg) = (aR - aL) / (aR + aL), aL and aR the RMS amplitudes | angle on the floor, + to the right |
| Y | spectral centroid 2^(sum P(f) log2 f / sum P(f)) over 20 Hz to 20 kHz, power of left plus right | height, log scale 40 Hz to 12 kHz; the listener's ears and the speakers' tweeters at 3 kHz |
| Z | level in the mix: 10 log10 of the part's K-weighted power (left plus right) as heard in the mix, minus the mix's own | louder is drawn nearer; parts more than 40 dB under the loudest are hidden (adjustable) |
| Width | (1 - rho) x 100 %, rho = sum(LR) / sqrt(sum(LL) sum(RR)) | spread along the arc; above 100 % marked anti-phase |

- Z is level, and is called level. In the window and in user documents the axis is "level in the mix", never "depth" or "distance". A dry, quiet part can sound near and a loud, reverberant one far; the cues that make a part sound near or far (direct against reverberant sound, the sharpness of its attacks) are not in Z.
- The powers behind Z pass the K-weighting curve of ITU-R BS.1770, so that a bass part does not stand in front of a voice that sounds louder. The Node applies it while it sums each band over every bin (section 5.3). The curve is the response of BS.1770's two filters as given for 48 kHz, evaluated at each bin's frequency, at every sample rate (`kWeightPower`, +0.69 dB at 997 Hz).
- A part that falls silent moves back and disappears as its windows empty.
- A stereo part's width, once it is Estimated, is its width as heard in the mix, from the solve (section 3.2), so that a DAW's width control on its track is read. A mono part's width is its own.

Windows: X and width over the last 0.5 s, Y and Z over the last 1 s, with a response setting (fast 0.25/0.5 s, normal 0.5/1 s, slow 1/2 s). The user picks it in the Stage's window, which keeps it per user, not with the project, and writes it into the link's header; the analysis reads it at every step, and the Estimated layer uses the same windows. The solve's own memory stays 1 s whatever the setting (section 3.2). ReaperForVisual needed 2 s for Z to average out its crest model; MixDome measures true power, so 1 s is enough.

At the normal response (the others in proportion), the Stage computes:

- X and width from the sums of the newest hops back to 0.5 s (25 hops at 48 kHz).
- Y from the frames whose first sample lies in the last second before the newest hop's end (23 or 24 frames at 48 kHz): the log-frequency-weighted power over the plain power, summed over both sides and every frame.
- Z from the same frames: the part's K-weighted power (left plus right) per frame, against the mix's per frame over the mix's own last second, in dB.

A part is flagged silent and leaves the scene when it has no sounding hop in its short window, no frame in its long one (a Node sends no frame while silent), or a heartbeat that has not moved for the short window's length (a host that stops calling its plug-ins: REAPER, paused or stopped, calls only the master's). Every part is silent while the mix has nothing in its own last second.

## 3. Where a part sits in the mix: three layers

In most hosts a Node sits before the DAW's fader and pan, so it knows how its track sounds, not where the DAW puts it. MixDome answers in layers and shows, per part, which one it used.

### 3.1 Own (any host)

The Node's own measurement: exact for the track's sound after its effects, before the fader and pan. It is used when there is no Stage or when the Estimated layer has nothing yet, and the page marks such a part "own". In Cubase a Node in a post-fader slot already includes the fader and pan.

The Stage works the Own values out of each Node's records (section 2's windows, section 7). In REAPER, with a Node on every track of both songs and every value held against each track's pre-fader stem at the positions the scene names, the median error over tracks is 0.0000 for X, width, Y and Z in every section (gates: 0.5 deg, 0.02, 0.1 octave, 0.3 dB), hi-hat and ride included. The same holds in Cubase LE with 16 tracks. The mix measured offline equals the Stage's own to 0.0002 dB.

### 3.2 Estimated (any host, with a Stage)

The Stage hears the mix; the Nodes hear the parts. In each frequency band b and each output side c, the mix's spectrum is modelled as the parts' spectra through unknown gains:

```
M_c(k, t)  ~  sum over parts i of  g_i,c(b) x X_i,c(k, t)   +   R_c(k, t),    k a bin of band b
```

g_i,c(b) is real and at least 0: what lies between a Node and the mix (the DAW's fader, pan, bus and send gains, a bus EQ by band) is real and positive. R is what no Node explains (a return without a Node). This real model was proven offline on two REAPER mixes before any plug-in code was written: 0.48 to 0.73 deg and 0.30 to 0.43 dB in median per section, with no routing information. Two other models failed: one on band powers alone (parts whose envelopes move together cannot be told apart by power) and one with complex gains (near-identical parts cancelled each other).

A DAW's width control on a track mixes left into right, which one gain per output side cannot express. The model therefore adds crossfeed in a DAW's shape: between a Node and each output side lies one mix of its own channel and the other that does not depend on frequency (the fader with the pan, the width, dual pan), then the gains per band:

```
M_c(k, t)  ~  sum over parts i of  g_i,c(b) x ( a_i,c X_i,c(k, t) + b_i,c X_i,c'(k, t) )   +   R_c(k, t)
```

c' is the other channel, a and b are at least 0 and the larger of them is 1. Per side, a solve on the Gram matrix summed over the bands finds each stereo part's a and b; then each band solves one column per part, that mix, for g. A part whose two channels are one signal over the solve's memory (coherence at least 1 - 1e-6: a mono source, or one panned inside its track before the Node) has one column. Offline, on the band's render, this read X 0.44 deg against 0.73 without crossfeed and Z 0.30 dB against 0.40, was exact on a made mix with crossfeed on every stereo part, followed a turned width within about 2.5 s, and cost half as much as a free mix of both channels in every band when every part is stereo. It covers REAPER's width from -100 to 100 %, stereo pan and dual pan, but not a widener above 100 %.

How it is built (`core/stage/estimator`, `nnls`, `gram`, on the analysis thread, section 7):

- Updates: per band, the Gram matrix of every part's left and right columns over the band's sent bins, Re(sum conj(X_i) X_j), and each side's vector against the mix, a frame pair at a time, with exponential forgetting, time constant 1 s. A 10 dB fader ride is followed to within 1 dB 1.2 to 2.2 s after it ends; 4 s took 12 s, 0.5 s did not settle after a ride, and 2 s failed with a bus compressor. The matrix is symmetric, so only the 2 x 2 blocks of a part against itself and the parts after it are kept. The products use AVX2 with FMA, SSE2 or plain C++, chosen once by what the processor has.
- Bands: 8 (20 to 80 Hz, then octaves to 5120 Hz, then 5120 to 20000 Hz).
- Solve: every 0.5 s, cut into pieces that the analysis spreads over its steps (the look for buses a part at a time, each side's pooled solve, each band). Non-negative least squares by Lawson and Hanson's active set method, started from the last answer, with the passive set's Cholesky factor kept up to date as indexes come and go, in double precision.
- Steadiness: on columns scaled to unit power, a light pull toward the last answer (1e-3) and a pull toward gain 1 (the fader at 0 dB) of 1e-5 of the band's mean part power, which binds only a part with little data. Without it, a kick microphone that hears only bass took a huge gain before the drums came in, and the estimate went +80 dB when they did. Any gain is capped at +30 dB. A part with no data yet keeps gain 1.
- The user's roles: a part marked a bus leaves the solve. A return and a hidden part stay (a reverb's output is not a gain of its sends, and hiding is only a way of looking).
- Buses found: at 2 s and then every 5 s, a Node that at least two other Nodes explain with non-negative weights (R squared at least 0.98, per band and side, weighted by its energy) is taken for a bus and leaves the solve. Past 64 parts the look comes every 5 s times (parts / 64) squared, since its cost grows with that square. The window then says "looks like a bus" and saves nothing until the user clicks "Mark as bus" or "It is a part"; "It is a part" puts the part back and keeps the look from taking it again. Detection finds 9 of 9 buses on the band and 4 of 5 on the second song. It misses a bus dominated by one member, a bus with a fast compressor and a bus with an EQ (R squared 0.963), and a missed bus with a Node takes its members' power (30 to 40 dB low). A Node on a bus must therefore be marked a bus; detection is a suggestion, and Nodes belong on source tracks.
- A part as the mix has it: its gains applied to its own band sums over the Own windows (section 2). Per side, a² L + b² R + 2ab C in each band, with a and b the gains from its left and right into that side. X and width over the short window, Y and Z over the long one, Z as its K-weighted heard power against the mix's; a mono part's width is its own. The fit is the share of the mix the parts explain in its bands and sides, weighted by its heard power there.
- Alignment is required (section 5.6): a 4-sample offset between the Nodes and the mix fails the gate.

The C++ estimator equals the Python reference on 12 sets (two renders and five made mixes of each song) within 9.6e-5 deg and 2.2e-5 dB.

Measured in REAPER, both songs with a Node on every track and the folders marked as buses, against the share truth: X and Z in median per section 0.22 to 0.49 deg and 0.18 to 0.60 dB on the band, 0.18 to 0.53 deg and 0.21 to 0.54 dB on the second song, every section within the gate. The band's stereo widths are within 0.033 of the truth's correlation; Y is within 0.096 and 0.033 octave in median. In Cubase LE, with 16 tracks and faders and pans set by hand, every part is within 0.049 deg and 0.006 dB in median of what the settings give (Cubase's stereo balance panner: the near side at 1, the far side at 1 - |pan| / 100). Cost: section 10.

Known limits:

- Two Nodes carrying nearly the same signal (a doubled take) share their total correctly but not its split.
- Parts that hear each other (room microphones) make the tails (p90 X 5 to 6 deg), and a stereo part whose microphones hear others can take some of their sound (the second song's piano: heard width 0.103 against the truth's 0.161 in the last chorus).
- A bus compressor over the drums puts one made mix at X 1.07 deg.
- A polarity flip after the Node, a widener above 100 % and M/S on a bus are outside the model.
- Nonlinear processing between the bus sum and the Stage breaks the model. In a mixed song with a premaster bus (bus compressor, maximizer, tape emulation) and the Stage on the master after it, the fit was 0.12 to 0.57 and Estimated levels were 10 to 25 dB off; with the Stage first on the premaster bus, the fit was 0.90 to 1.00 and the level changes matched the folder faders within about 2 dB. Effects on the folder buses (EQ, channel strips, a dynamic resonance suppressor) stayed within that.
- With a host's play rate other than 1 there is no estimate (section 5.6).

### 3.3 Exact (REAPER): optional, later

MixDome is built for every DAW, and nothing may depend on one host. An Exact layer for REAPER is therefore optional and would never change what MixDome does in other hosts. What it would be:

REAPER gives plug-ins its API. Each Node finds its own track (`getReaperParent(1)`), and the Stage reads, on REAPER's main thread, what ReaperForVisual reads: faders, pans with REAPER's measured pan matrices, width, pan modes and laws, envelopes at the play position, sends with their volume, pan, mute and mode, folders, mute and solo, VCA, trim and pre-FX stages. Each part is carried up its path to the master as ReaperForVisual's `rfv_heard.lua` does; a bus's effect gain comes from the bus's own Node (its measured output over what its inputs predict). ReaperForVisual measured this at X 0.00 deg and heard Z 0.92 dB median per section on the band, with its crest model; true powers from Nodes can only bring it closer. The Stage would never write to the project.

### 3.4 Which layer a part uses

In every host alike: Estimated once the solve has had a second of the part's sound since it appeared or since the solve forgot it, and the part is in the solve (not a bus); Own before that and for a bus, marked so in the window. The solve forgets a part after 3 s without a frame from it, three times its memory, so a short rest keeps the layer. The fit (how much of the mix the parts explain where the part sounds) is shown in its details, and over the whole mix in the window's top bar (section 7); it decides no layer. In REAPER every part became Estimated within 1.54 s of its first scene with sound, and a part added while playing within 1.45 s. A part with less than a second of sound in all (a reversed cymbal) stays Own.

## 4. Threads and data path

```
Node, audio thread      measure block -> write record to its slot ----------+
Stage, audio thread     measure the mix -> write record to its own slot ----+--> link (shared memory)
Stage, analysis thread  every 50 ms on a clock: slots, align, estimate <----+
                        layers, scene -> scene into the link's scene block
Stage, UI thread        window open only: a 10 ms timer (about 64 a second) reads the scene
                        block from the link; a new scene -> JSON -> the page (one at a time:
                        the next when the page says it drew the last)
```

Rules for every audio thread: no allocation, no lock, no system call, no logging; atomics and copies into memory prepared beforehand only. Shared memory is mapped when the plug-in is set up, never while processing. Denormals are flushed to zero.

## 5. The link

### 5.1 Shared memory

- A named piece of shared memory of fixed size, never grown. On Windows it is a section of the paging file (`CreateFileMapping`), named `Local\MixDome-<layout>-<the DAW's process ID>`, layout 6. It holds a header page, one Stage slot, 512 Node slots, the scene block and the viewer block (section 5.3). A slot is 126 976 bytes (31 pages, each slot on pages of its own), the scene block 106 496 bytes (26 pages) and the viewer block 36 864 bytes (9 pages): 65.3 MB reserved per DAW session. The system commits real memory only for pages that are written (about 2.5 MB for 20 Nodes). A build with another layout attaches to nothing, because the layout number is in the name and the sizes are in the header.
- Shared memory, rather than the binary's own memory, because Bitwig can run plug-ins in sandbox processes and REAPER can bridge them. Shared memory works across processes and costs the same within one.
- The session is the DAW's process ID. A plug-in in a helper process (REAPER's `reaper_host`, Bitwig's plug-in host and audio engine) walks up its parent processes to the DAW. This works with REAPER's separate process (`reaper_host64.exe`); Bitwig has not been tried. A link lasts while an instance holds it. When REAPER was killed while playing, its helper process ended 10 s later and the link with it; REAPER's next start made a new one. A helper process that dies leaves slots whose owner's process no longer exists; section 5.2 says how they are reused.
- One file knows the operating system: `core/link/os_win.cpp` makes or opens the memory, finds the DAW's process, tells whether a process is alive, and sleeps a thread until a given moment (the analysis's clock, section 5.2). The rest of the link is plain C++.

### 5.2 Slots

- Claim: a compare-and-swap of the slot's owner word from 0 to the instance's random 64-bit token, when the instance is created, and when it is made active without a slot. The slot's pages are written then, so the audio thread meets no fresh memory.
- Heartbeat, with no clock on the audio thread: a counter the owner bumps every processed block. A Node watching the Stage counts the samples it has processed since the counter last moved; after 2 s of audio without the Stage's heartbeat it goes idle (section 5.5). No audio thread makes a system call. The Stage's analysis thread, an ordinary thread, calls a Node "not running" after 5 s without its heartbeat, by the C++ standard library's steady clock.
- The analysis clock: the thread steps every 50 ms on that clock, each step due 50 ms after the last was due. A sleep of 50 ms after each step ended on the system timer's tick and gave 16 to 19.4 steps a second, so the sleep ends on its moment by a high-resolution waitable timer, which needs no finer system tick: 0.6 to 0.7 ms late in median and 2.6 ms at most in REAPER, minimized or not. Where Windows has no such timer (before Windows 10 1803) a plain sleep is used.
- A slot's life: a slot belongs to its instance until the instance is ended. A Node the host stops calling keeps its slot, its identity and its config. A slot held by a host that keeps a removed plug-in alive (for its undo history) is given back when the host lets the instance go. A slot is taken from another process only when its owner's process no longer exists: a Node's claim takes such a slot before the lowest free one (an owner in the Node's own process is alive by definition; another process is looked at once per claim), and the Stage looks at the process of a Node not running at most every 2 s and leaves a part whose process has gone off the stage until its slot is claimed again.
- Taken over at activation: Fender Studio Pro, on some song loads, makes every plug-in twice, loads the second set's state while the first still holds the slots, makes the two sets active by turns, and ends the first only when the song closes. So an instance made active (VST3's `setActive`) takes over its slot, the Stage's or the Node slot carrying its identity, from an instance of its own process that is not active. This is a fresh claim (a new generation, none of the last owner's records) that carries over what the user set, and what the host said of the new instance's own track if it has said anything, else the slot's. The instance it was taken from takes the slot back when the host makes it active again, or claims another and writes its own labels and settings there. Each process keeps for itself which of its instances are active, outside the shared memory, so only an instance of the same process is taken from. The Stage's analysis thread ends when its instance no longer holds slot 0, and two Stages' steps never overlap. In Studio Pro, on a doubled load the second set holds the 17 slots, with the saved identities, 1.3 s after the load began, and on closing the first set takes them back. In REAPER no activation took a slot over in 1605 activations. `tools/activation_test` (a ctest) loads the built plug-in with no DAW and calls it in these orders: Studio Pro's doubled load and its close, a copy of an active Node, a copy of a Node made inactive, and two Stages. 13 of its 45 checks fail with the take-over turned off.
- One Stage per session: a second Stage finds the Stage's slot taken, passes audio and writes nothing. Both windows show the first Stage's scene; when the first Stage is removed the slot stays free, and the second's window empties and says "Waiting for the Stage…". A Stage without the slot claims it when the host makes it active and the slot is free, or takes it over when the Stage holding it is of the same process and not active. REAPER's bypass makes no such call, and neither do REAPER's project tabs. A host that makes a project's plug-ins inactive while another project plays would give the stage to the playing project's Stage; this has not been seen in a host.
- Identity: each instance keeps a random 128-bit ID in its saved state (state version 2). A saved ID that another living instance already carries is a copy (a duplicated track), and the newer instance keeps the ID it was born with. The exception: if the newer one was loaded before it was ever active and, when it is made active, the holder is not, both are the same part's instances (Studio Pro's two sets), and it takes the holder's slot over with that ID. In REAPER, 64 of 64 IDs were kept over save and reopen, and a duplicated track got an ID of its own. In Studio Pro the 17 saved IDs were kept over four opens of a song. A copy of a Node made inactive (in Cubase, an insert deactivated and its track duplicated) is taken by this rule for the part's other instance: it takes the ID and the slot, and the original, made active again, becomes the copy with a new ID. The settings are the same in both, so only which of the two carries the ID changes (tested by `tools/activation_test`, not yet in a host).
- Config, Stage to Node: a block of 384 bytes per slot with its own sequence number, written by the Stage's analysis. The Node looks at the number once a block and applies a change on its processing thread. It carries the frame offset (section 5.6).
- Labels: two more small areas in each slot. What the host says of the track (the name, at most 95 bytes of UTF-8 cut at a character's edge; the colour; the index) comes from VST3's channel context: the Node's controller receives it and hands it to its processor through VST3's message channel, and the processor, the area's only writer, writes it. What the user set (a name, a colour, a role among part, bus and return, hidden, and which of them are set) is written by the Stage's window, or by the Node when its saved state is loaded. With two writers, perhaps in two processes, its sequence number is taken by compare-and-swap, and a writer gives up after a bounded wait rather than hang on one whose process ended halfway. The Node saves what the user set in its own state (version 3), read straight from the slot when the host asks for the state, so a setting made with the transport stopped is saved. Both areas are cleared when a slot is claimed. The header's `labelsSeq` goes up with every write, and the window watches it. A stress test of 113 million writes by two processes against a reader in a third found none torn.

### 5.3 Records

One writer per slot (its owner), many readers. Every record has a sequence number written before and after its body (a sequence lock); a reader takes it only if both match and are even.

| Record | Every | Holds |
|---|---|---|
| Hop | 20 ms of audio, on the timeline: a hop ends at each multiple of the hop length (882 samples at 44.1 kHz, 960 at 48 kHz), so every Node's hops cover the same samples and the records do not depend on the block size; the first hop after a jump is shorter | timeline position of its first sample (project time while the transport runs; while it is stopped the timeline runs on from where it was); samples measured since set-up; sample rate; frames; sum L², sum R², sum L·R (double); peaks L, R; flags (playing, offline, bypassed, silent, after a jump, mono) |
| Frame | every analysis frame (2048 samples at 44.1 and 48 kHz: 23.4 a second at 48 kHz), when not silent | timeline position of its first sample (each frame starts at a multiple of the frame length, plus the Node's offset); samples measured since set-up; flags; per band (the estimator's 8, section 3.2), summed over every bin of the band: power left and right, cross power, each of the three also weighted by log2 of the frequency (for Y), and the three K-weighted: 9 doubles a band, 576 bytes; the complex spectrum of both channels, every second bin up to 20 kHz, the two halves in turn (below) |

The cross sums are what a mix of left into right needs (section 3.2): a side that hears a L + b R has the power a² PL + b² PR + 2ab C.

Every second bin is sent, the two halves in turn: a frame whose index on the frame grid is even sends every second bin from the first at or above 20 Hz, an odd one the bins between (flagged, its first bin one higher; at 48 kHz it has one real bin fewer, its last slot sent as zeros). Since the grid follows the Node's offset, a Node's frame and the mix's of the same moment carry the same half: 427 bins at 48 kHz, 464 at 44.1 kHz, at most 568 at any rate, as float, in room for 576. On the band's render, one half alone failed two sections in X (1.13 and 1.40 deg) and the other half one in Z (1.15 dB); alternating frame by frame passed every section (0.47 deg and 0.38 dB over all; every bin: 0.39 and 0.37). The halves cost the analysis nothing measurable.

The band powers come from every bin because the estimator places a part by its gain per band times the part's exact power in that band, and the sent bins cannot give that power: with every second bin, a steady tone on a kept bin reads 1.2 dB high and on a skipped bin 1.8 dB low (Hann window). Which bins are sent matters little to the estimate, so a Node counts from 20 Hz and needs to know nothing of the Stage's bands.

Each cell of a ring carries the sequence number of its record: record n is written as number 2n + 1, then the record, then number 2n + 2, so a reader also learns that a ring lapped it. A stress test of 512 writers and a reader for 10 minutes (17 thousand million hops written, 274 million read and checked) found none torn, in one process and across two.

Rings: 64 hop records (1.3 s) and 12 frame records (0.5 s) per slot. A hop record is 64 bytes and a frame record 9 840 bytes (7 456 of them used at 48 kHz): about 127 KB a slot with its header, config block and sequence numbers, rounded to whole pages. The payload is about 178 KB a second per Node at 48 kHz. Every second bin is as accurate as every bin; every fourth is not.

The scene block comes after the slots. Only the Stage's analysis thread writes it, behind one sequence number (odd while being written): the scene's number, what the last analysis step took and the mean since the Stage began, when it was written (the steady clock in microseconds, its low 32 bits; on Windows the performance counter, the same in every process), the solves made so far, the response its windows were taken with, and one entry per slot in use. An entry (200 bytes) holds the slot; flags (the mix, running, silent, lag known, own timeline, Estimated, found a bus, in the solve, offline); where its two windows end on the timeline; the frame offset set for it; the windows' sums (sum L², R², L·R over the hops; P, M and K, left and right, over the frames) and how many records each window holds; the Own X, Y, Z and width; the lag with its peak height; the Estimated X, Y, Z and width; its heard plain powers per side and their cross; its heard K-weighted powers per side over the long window; and the fit. The link's header holds the response the window wrote (normal, fast, slow; any other value is read as normal). `tools/link_dump --scene` prints the scene as JSON; it is the tests' view into the Stage (`--response` writes the header's setting as the window does).

The viewer block is written by the Stage's controller on its UI thread while its window is open, and read by tests (`tools/link_dump --viewer`); the analysis thread does not read it. It holds counters (windows opened, closed and failed; timer ticks; scenes seen, handed to the page, drawn and unanswered; the UI thread's time handing them over; the page's reports, the parts in them checked against the scene handed over and those that differed; how often the names went to the page and at which `labelsSeq`; the keys a host offered the view and those it kept), two histograms in 1 ms bins (from the analysis's writing of a scene to its drawing, the wait for the timer's tick included, and from the timer's first sight of it), and the page's newest report (JSON, up to 32 KB, behind its own sequence number; a longer one, from about 230 parts, is not kept).

### 5.4 Why complex spectra

Band powers alone fail even on a mix of faders and pans (X 5.4 deg, Z 2.5 dB in median), because many parts' power envelopes move together. The complex spectra carry the phase and fine structure that tell the parts apart. Their cost is measured in section 10.

### 5.5 Idle

When a Node has processed 2 s of its own audio without the Stage's heartbeat, it stops its FFTs and keeps only the sums, so a project with Nodes and no Stage costs almost nothing (0.005 to 0.007 % of a core at 48 kHz). In REAPER with 64 Nodes, when the Stage is removed, hops go on and frames stop; when it comes back, frames return.

### 5.6 Alignment

The Estimated layer compares phases, so each Node's frames and the mix's must cover the same samples. Offline, delaying the mix by 1 sample still passed the gate (X 0.93 deg); 4 samples failed it (X 1.33 deg); 16 samples read X 3.1 deg and Z 2.1 dB. So frames start at fixed positions of the project timeline (multiples of the frame length), and the Stage and every Node cut the same frames. The Stage measures each Node's remaining lag from the cross-spectra it already holds and sets a per-Node offset through the config channel.

What a position means in each host: in REAPER 7.85, a Node's frame and the Stage's frame at the same timeline position hold the same moment of audio, to a few hundredths of a sample wherever the lag can be told. This holds for plain tracks, a plug-in with 4 096 samples of latency before a Node or on the master before the Stage, a folder, a send to a bus, a loop, and processing ahead of time on or off: REAPER hands each plug-in a position that already allows for the latency before it. In Cubase LE 15, a Node on one track against the Stage on Stereo Out reads 0.000 samples, also behind a latent plug-in (TDR SlickEQ, 183 samples); with 16 stems, the sum of the files at the positions the scene names equals what the Stage measured on Stereo Out to 0.0000 dB. In Fender Studio Pro, a part behind its Pro EQ's linear-phase low cut (31.3 ms) sits at offset 0 and is Estimated. So nothing has to be corrected in these hosts; the Stage's lag reading is there for hosts that do less, and as a check.

How far ahead a Node runs is not a lag: REAPER writes the Nodes' records up to about 14 400 samples (0.3 s) before the Stage's of the same position (when the records are written, not what they hold). The Stage therefore keeps each Node's newest 16 spectra and pairs a Node's frame with the mix's of the same position once both are there.

The lag reading (`core/stage/analyzer`): per Node, the cross-spectrum with the mix over every bin from 20 Hz of frames of equal position, with forgetting (0.99 a pair of frames, about 4 s). The two halves of the bins are kept apart: a pair touches only its half's bins and forgets them by 0.99 squared, so each remembers as long, and a pair of different halves, made just as an offset moved, is passed over. Each bin is divided by the root of the two powers; whitening bin by bin read a bass at hundreds of samples, since where a Node is a small part of the mix a bin's phase says nothing about it. The result is taken back to time on a grid twice as fine, the peak searched within a quarter of a frame either way and refined by a parabola. A reading comes every 24 pairs (about a second), every 96 once the lag is known.

A lag is believed at a peak height of 20 or more (peak over the mean of the searched span) after 3 like readings in a row (within 0.25 sample). It moves a Node's frames only when it is 0.9 sample or more, by the nearest whole number of samples, once per stable lag; the part under a sample stays in the scene. The cross-spectrum starts again after a move. These numbers come from REAPER and Cubase sessions where every true lag is 0: believed readings lay within 0.56 sample, the largest on a guitar behind a bus EQ, whose phase reads as a lag (a minimum-phase EQ shifts phase by frequency, which no frame offset removes); single readings at such peaks reached 0.82 (a piano among parts that play the same chords); at peaks of 8 to 20, readings went up to 3 samples astray; below 8 (a bass amplifier, room microphones, a loop) they are noise. Moving from a rounded 0.5 on made that guitar hunt by one sample and back. Low and sustained parts (bass, synth pad, kick microphones) seldom reach a peak of 20. In REAPER and Cubase they are aligned anyway, since positions are true; in a host that does less, the Stage could not align them.

A host position that does not follow the audio (`core/measure`): a block whose position is not where the last one ended is a jump, and starts the frame again. After 8 blocks in a row that each look like a jump (REAPER at a play rate of 1.5 moves the position by 96 every 64-sample block), the Node gives up the host's position, runs on its own count of samples and flags its records (`kFlagFreeTimeline`). It trusts the position again after one second of blocks that follow each other. Such a Node still has its Own values, but its frames are left out of alignment and of the estimate: the mix's frames wait for it only while its count is behind theirs (two analysis steps at most) and then go in without it, and the part stays Own. With a host's play rate other than 1 the Stage runs on its own count too, its frames have no moment to pair, and the estimate takes none: every part stays Own, marked "own clock", and the window says so.

The offset over a new set-up: a host sets its plug-ins up again on a change of sample rate or block size (Cubase also on a change of its ASIO-Guard level). The Node keeps its frame offset over it (`Measurer::prepare`). The Stage sets a part's offset to 0 itself, and writes it, when the part's frame size or bins change, and finds the lag again (4.3 to 4.75 s in REAPER from 44.1 to 96 kHz and back).

A Stage added again: the Nodes keep the offsets the previous Stage wrote, so a new Stage starts each part, at its first frame, from the offset its slot's config holds (0 for a slot just claimed). If the rate changed while no Stage was there, the offset so taken is the other rate's, and the lag reading moves it as any other, within a quarter of a frame either way. In REAPER, with a Node heard 300 samples late and the Stage added again 10 times, the part sat at -300 in each new Stage's scene 1 s after and was Estimated 2 s after.

## 6. Node

- Channels: mono (left = right) or stereo. Of a wider bus, the first two channels are measured, and flagged.
- Per sample: sum L², R², L·R and peaks, in double accumulators per block.
- Window: the last N samples of both channels in a circular buffer, N = 2048 at 44.1 and 48 kHz, 4096 at 88.2 and 96 kHz, 8192 above (about 43 ms each time).
- Every frame, back to back, unless it is silent (peak under -100 dBFS): a Hann window and one complex FFT of z = L + iR (both channels at once); the band sums and every second bin of both channels into the frame record, the half its index on the frame grid gives (section 5.3). Frames start at multiples of the frame length on the project timeline, moved by the Stage's offset for this Node (section 5.6).
- FFT: MixDome's own radix-2 FFT in double precision, with no dependency. It equals numpy on every track of both songs: the sent bins differ by at most 1.2e-7 of the frame's largest. The whole measuring, sums and frames, costs 0.040 to 0.043 % of a core at 48 kHz for block sizes 32 to 1024 (section 10).
- Audio: passed through untouched, with no latency and no tail.
- Bypass: flagged in the records. REAPER does not call a bypassed plug-in, so its part falls silent within 0.5 s, and a bypassed Stage stops the stage (the Nodes go idle 2 s after). Cubase calls a bypassed plug-in with its bypass parameter, so a bypassed Node keeps measuring, its records flagged.
- Offline rendering: flagged in the records. The Stage passes over records flagged offline: the part is marked offline and silent, the estimate keeps what it learnt, the window says "The host is rendering", and the stage comes back when playing resumes.
- No window: the Node's controller makes no view, and everything the user sets is set in the Stage's window. A WebView per Node would cost tens of MB each.
- Its track's name and colour, and what the user set: the controller takes VST3's channel context and hands it to the processor, which writes it into the slot (section 5.2). The saved state, version 3, holds the bypass switch, the identity and what the user set for the part, read from the slot when the host asks for it. None of this runs on the audio thread.

## 7. Stage

- Audio: measures the mix exactly like a Node, in its own slot, and passes it through.
- Analysis thread: every 50 ms on a fixed clock, 20 steps a second (section 5.2), whether the window is open or not. A slower step while the window is closed would lose frames, since a Node's ring holds 0.5 s of them; with the estimate the thread is within its budget at 20 steps a second, and the open window's cost is within the runs' spread (1.59 and 1.64 % of a core open against 1.55 and 1.61 % closed). It is an ordinary thread of the Stage's own, started when the Stage has its slot and joined before the slot is given back (in `terminate`, or in the destructor for a host that never calls it). It shares nothing with the audio thread but the link. Each step (`core/stage/analyzer`):
  - follows every slot's two rings, starting again when a slot's generation changes (a new owner) and skipping what a lapped ring lost; keeps each part's last 64 hops and 80 frames (each frame as its sums per band; 80 for the slow response's 2 s) and its newest 16 spectra (the Stage's own 24). A part's sums over each window are kept as the window slides (suffix sums and a running sum, nothing ever subtracted), so the slow response costs what the normal one does;
  - lines each Node's frames up with the mix's by timeline position, reads each Node's lag and sets its offset (section 5.6);
  - works out each part's Own values (section 2's windows) and flags silent parts and parts not running (no heartbeat for 5 s);
  - feeds every frame of the mix into the estimate (section 3.2) with each Node's frame of the same moment (a Node's frame at q is the mix's at q less its offset). A frame waits at most two steps for a Node that has not reached that moment (a Node silent there sends none, and one whose heartbeat stood still for 0.5 s is not waited for);
  - spreads the solve's pieces over the steps: a piece is begun while the step has spent under 400 microseconds on them. Past 64 parts the share is 400 microseconds times the square of (parts / 64), at most 2 ms, so 128 and 256 parts keep 20 steps a second. Reads the user's roles again when the labels change, and works out each part's Estimated values and its layer (sections 3.2 and 3.4);
  - writes the scene: per part its slot, flags, Own values, lag, peak height and offset, Estimated values, heard powers and fit, and the mix's own values (section 5.3). Names, colours and roles are not in the scene: the window reads them from the slots.
- Window: the Stage's editor (`adapters/vst3/stage_view`, a VST3 view in the window the host makes for the plug-in) holds `ui/host/stage_window`, a child window with choc's WebView (WebView2 on Windows) in it. The page (`ui/web`) is adapted from ReaperForVisual's stage (`stage.js`, `stage_map.js`, three.js r170), with its REAPER half replaced: it takes the pushed scene. It is bundled into the binary at build time (`cmake/embed_page.cmake`) and served from memory.
  - The Stage's controller opens the link itself and reads the scene block behind its sequence number, without a lock, in whatever process the host runs the controller (`kDistributable`); it needs no message from the processor. A timer on the UI thread, asked for 10 ms, looks at the scene block's sequence number. Windows fires a timer on its clock's tick (15.6 ms unless some program asks for a finer one), so this is about 64 times a second in fact, measured in REAPER, Cubase and outside a host; asked for 16 ms, it came about 40 times a second with gaps up to 33 ms.
  - A new scene goes to the page as compact JSON, at most one waiting: the page answers after the screen frame that drew it, and the next is handed over then. Once a second the page reports what it drew. What the window does is counted in the link's viewer block (section 5.3). From the analysis's writing of a scene to its drawing takes about 15 ms at the median and 24 ms at the 95th percentile (section 10).
  - WebView2's user data goes to `%LOCALAPPDATA%\MixDome\WebView2`. choc's default, `%APPDATA%\<host>`, is shared with every choc-based plug-in in the host; MixDome's one change to choc makes the folder settable (`external/choc/MIXDOME.md`).
  - Nothing runs while no window is open: no timer and no WebView2 process.
  - The top bar says what the host does: "The host is rendering", or "The host plays at another rate: the mix cannot be lined up, parts shown as on their own tracks". A window whose link has no Stage in slot 0 empties and says "Waiting for the Stage…".
  - Without a WebView2 runtime, the window says what is missing and how to get it.
- The page has a dark theme (the default) and a light one, chosen under Settings or taken from Windows' setting for apps. Both take their colours from combination 343 of Sanzo Wada's 配色總鑑 (A Dictionary of Color Combinations), set once in `index.html`: ivory buff (白茶), deep grayish olive (生壁色), Vandar Poel's blue (縹色) and burnt sienna (栗梅). Each colour covers an area that suits its place in the combination and is used in lighter and darker steps of its own hue. In the dark theme the ground is in dark steps of 生壁色 and the text in steps of 白茶; in the light theme the ground is in pale steps of 白茶 and the text in dark steps of 生壁色. In both, 縹色 marks the listening triangle and a few marks, and 栗梅, kept to small areas, the ears and the selection. The states and the parts' palette are other colours of the same book: light ones on the dark ground, deep ones on the light ground (`stage.js`, `PALETTES`). The native window behind the page, seen until WebView2 has drawn the page, is painted in the page's background colour; the page tells it the theme (`mixdomeTheme`), which is kept in `%LOCALAPPDATA%\MixDome\stage-theme` so that a window opened later starts in it.
- The stage: a floor of 40 degrees each side with rings at 0, -10, -20 and -30 dB against the mix; on the back wall the height scale (lines at 100 Hz, 1 kHz and 10 kHz) and ear level at 3 kHz, the ear canal's resonance, where hearing is most sensitive (`stage_map.EAR_Y`). The speakers stand at plus and minus 30 degrees with their tweeters at ear level, on stands, and the listener's head and ears are at ear level too; the speakers and the head are drawn see-through, so that parts behind them stay visible. Lines join the speakers and the ears (the listening triangle). The room's lines are faint, so that the parts stand out from them. Each part has a mark on the floor and a line up to it. A part is drawn fainter the further it is under the loudest part shown (`stage_map.weightOf`: full for the loudest, 0.3 from 21 dB under it), so a quiet, wide part does not draw the eye as a loud one does, and a wide part is drawn thinner still, as a veil (by the square root of its radius over its breadth, down to 0.45), so that it does not cover the parts inside it. A label is the part's name after a dot of its colour, with no box but a halo of the ground's colour; it is boxed only while its part is selected or under the mouse, it is fainter with its part, and a name past 16 characters is cut (the list and the details give it whole). Labels go above a part, else beside or below it, wherever they overlap no label placed before them, nearest parts first, at most 80; a label carries one mark ("own", "silent", "bus" and so on), and the rest are in the part's details. A key in the corner explains the shapes; it starts open in a window at least 700 pixels high.
- How much of the mix the parts explain: the top bar shows the parts' fits (section 3.2) averaged with each part's power in the mix as weight (`stage_map.mixFit`), eased over about a second, for Estimated parts that are not buses. Under 60 % for 6 s, a notice says that a compressor, limiter or tape effect after the Stage, or tracks without a Node, would explain it; it can be hidden until the figure has been back over 75 %. On the mixed song of section 3.2 the figure read 96 to 100 % with the Stage first on the premaster bus.
- The panel on the right: the selected part's details at its top (where it is heard, its width, its level in the mix, its spectral centre, its layer and fit, and its editor), and under them the list of parts: every part as a row, nearest first (by level in the mix, as on the stage), with how far left or right (a share of the way to a speaker, 100 % at the speaker), its level in the mix in dB with a bar from -40 to 0 dB, its spectral centre in Hz and its width. The mix itself comes first for comparison, and parts under the floor, silent parts, parts not heard since the window opened and parts the user hid follow under their own headings. The numbers change four times a second; the order at most once a second, by each part's sort level, which follows its level only when that moves more than 1.5 dB away, so parts close in level do not swap back and forth. The order holds still while the mouse is over the list. A row under the mouse lights its part on the stage, and a click selects it. The List button shows or hides the panel (kept in the page's own storage); while it shows, the stage uses the rest of the window, and while it is hidden the selected part's details float at the bottom left.
- Settings: a part's own (name, colour, role, hidden) in its Node's state (section 5.2). The Stage's ways of looking (the response, the hide-under threshold and the theme, under the Settings button; the panel shown; the key open) are kept per user in the page's own storage, not per project. The camera's view is not kept: each window opens in 3D. The analysis's own figures (its cost a step, the page's a frame, each part's lag and offset) are shown only when asked for in About.
- The Estimated layer in the window: a part is drawn and listed with its Estimated values when it is Estimated, else with its own. Its details say which ("In the mix: after its fader, pan and width and the buses it goes through, as estimated from the mix", or "Own: not estimated yet, so drawn as it sounds on its own track, before its fader and pan") and, when Estimated, how much of the mix the parts explain where it sounds (kept from when it was last heard while it is silent). A bus the Stage finds is marked "bus?", and its details offer "Mark as bus" and "It is a part". Response (Fast, Normal, Slow) sets section 2's windows, each button's tooltip giving them. The About text describes the axes, ear level, the layers, the response, and that a Node on a bus must be marked a bus.
- Names and settings in the window: each part's name and colour are the user's if set, else the host's, else "Node N" and the palette's colour (a host colour that is a plain grey, as Cubase gives a track without one, counts as none). Buses and returns are drawn as outlines and listed under their own heading. Hidden parts leave the stage and wait in the list. The selected part's details hold its editor, and a double-click on a name in the list renames it: the row's field is drawn over the cells beside it while it is open, the list holds its order while a name is typed (a row that moved would lose the keyboard), the editor stays as it is while its name is typed, and a field that loses the keyboard keeps what was typed. A setting is written into the link, and the host is told the project changed by `setDirty`, which REAPER and Cubase both honour (REAPER may add an undo step that undoes nothing visible). The host's own undo does not undo a setting. While a text field of the page has the keyboard, the page says so, and the view keeps any key a host offers it (`onKeyDown`), so a key typed into a name does not reach the host's shortcuts.

## 8. REAPER adapter (optional, later: section 3.3)

- REAPER is detected through `IReaperHostApplication` (available to VST3 plug-ins since REAPER 5.02).
- Each Node resolves its track (`getReaperParent(1)`) and writes the track's GUID into its slot; the Stage maps parts to tracks by it.
- The Stage registers a main-thread timer through REAPER's `plugin_register` (to be checked from a plug-in loaded after REAPER started) and reads the API there; the analysis thread gets an immutable snapshot.
- Names and colours come from VST3's channel context, as in every host; the API adds nothing there.
- Read only: no call that changes the project.

## 9. Hosts

| Host | Format | Names and colours | Notes |
|---|---|---|---|
| REAPER 7.85, 7.86 | VST3 | VST3 channel context: the track's name, its colour (none for a track without one), its index and GUID, on adding, on opening and on every rename | Estimated, as in every host; Exact optional later. Tested: its separate plug-in process, renders, changes of rate and block size, two project tabs, the process killed. A bypassed plug-in is not called. |
| Cubase LE 15 | VST3 | VST3 channel context: the channel's name, its colour (the mixer's grey for a track without one, given sign-extended), its index, on inserting, on opening and on every rename | Estimated; Own includes fader and pan in post-fader slots. A bypassed plug-in is still called, and a change of its ASIO-Guard level sets every plug-in up again. An insert deactivated (Alt-click on its bypass) is made inactive and active again and keeps its slot and generation; a reopened project makes each plug-in once. Its mixdown carries Stereo Out's mute (LE exports Stereo Out alone). |
| Fender Studio Pro 8 (formerly Studio One) | VST3 | VST3 channel context: the channel's name, its colour (with its alpha byte), its index, on inserting and on opening | Estimated (16 tracks of 16, fit 1; its stereo pan a linear balance, as Cubase's). It scans the per-user VST3 folder as well as the common one. On some song loads it makes every plug-in twice and makes the two sets active by turns (section 5.2). A bypassed plug-in is not called. It calls process while stopped. Its mixdown carries Main's mute. |
| Ableton Live, Bitwig | VST3 | VST3 channel context (reported to work) | Estimated; not tested yet |
| FL Studio | VST3 | not sent by the host: the name is typed in the Stage | Estimated; not tested yet |
| Logic Pro | AU only | | needs AUv2 and macOS |
| Pro Tools | AAX only | | needs AAX |

## 10. Performance budgets

Measured on an AMD Ryzen 7 5700X3D.

| What | Budget | Measured |
|---|---|---|
| Node, audio thread | at most 0.1 % of one core at 48 kHz | 0.037 to 0.042 % at 48 kHz, 0.036 to 0.041 % at 44.1 kHz, 0.073 to 0.080 % at 96 kHz (`bench/measure_bench`: 60 s of audio at block sizes 32 to 1024, the median of 7 runs on one pinned core) |
| Node with no Stage | under 0.02 % | 0.005 to 0.007 % at 48 kHz, 0.011 to 0.014 % at 96 kHz |
| Stage, audio thread | as a Node | as a Node |
| Stage, analysis thread | at most 2 % of one core with 64 parts | REAPER, 64 parts: 1.30 %, 1.49 % over an hour; `bench/analyzer_bench`: 1.09 to 1.11 %; Cubase LE with 10 parts: 0.136 %; Studio Pro with 16 parts: 0.185 % |
| Stage, analysis thread, more parts | 128 parts within 5 % of one core | REAPER at 20.0 steps a second: 128 parts 3.33 % (2.0 solves a second), 256 parts 15.62 % (1.65 solves a second); `analyzer_bench`: 3.80 and 16.64 % |
| All of it, 64 Nodes and a Stage | within 5 % of one core, MixDome's own code | REAPER's performance meter gives the 64 Nodes' and the Stage's processing 0.59 % of its CPU (the analysis thread is not in it). A host's own cost of carrying an instance comes on top: in REAPER 0.25 to 0.6 % of a core per instance by process CPU time, the same for a pass-through Node as for REAPER's own JS volume |
| Window | nothing while closed; the page's cost is in WebView2's processes, not the host's | open: the host's UI thread 99 to 123 microseconds per scene with 37 parts (REAPER), 60 with 16 (Cubase); the page 0.2 to 0.3 ms a screen frame (95th percentile 0.4 to 0.5), its list 0.5 ms a refresh with 37 rows, four a second; the page as it is now, 0.3 ms a screen frame (95th percentile 0.6) with 14 parts in REAPER 7.86, its list 0.2 ms. From the analysis's writing to the drawing over an hour in REAPER: median 15 ms, 95th percentile 24 ms (10 of 72 468 scenes over 50 ms); in Cubase 14 and 26 ms |
| Memory | link 65.3 MB reserved for 512 slots, real memory only for slots in use (127 KB each); nothing grows while running | REAPER with 64 Nodes and the window open for an hour: +1.6 MB, flat from the 30th minute. The Stage removed and added 50 times: up and down by about 2 MB with no trend (REAPER's own ReaEQ does the same) |

The analysis thread is timed inside the thread (the scene's `stepMicros`) and from outside by its cycle count (`tools/threads_in.py`). Windows' thread times are counted in 15.6 ms ticks and charge a whole tick to a thread that wakes on it, so for this thread they read anywhere from 0.05 to 3.18 % in runs of one kind.

The complex spectra's share of the estimate, measured before the C++ estimator existed (numpy on one core, 64 Nodes, every second bin): Gram updates 0.33 % and solves 0.78 %, an upper bound. In the C++ analysis, three changes that leave every number the same (keeping half the Gram, comparing channels sixteen bins at a time, pairing the lag two bins at a time) took the bench from 650 to 700 microseconds a step down to 505.

## 11. Accuracy gates

| Layer | Gate, median per section, on both songs |
|---|---|
| Own, against each track's own stem after its effects | Z within 0.3 dB; X within 0.5 deg; Y within 0.1 octave; width within 0.02 |
| Estimated, against the share truth | X within 1 deg; Z within 1 dB; where it fails, written down with the reason. Passed in every section of both songs in REAPER (section 3.2); the heard width of the top-level stereo parts within 0.05 of the truth's correlation on the band, but not for the second song's piano (a limit of the model) |
| Exact (REAPER), against the share truth | ReaperForVisual's numbers or better: X 0.00 deg, Z within 1 dB |

The truth comes from ReaperForVisual's tools (`truth_build`, `truth_stats`, `truth_share`) and from mixes made in Python from the multitracks, whose gains are known by construction.

## 12. Code layout

```
core/measure       sums, FFT, bands, hop and frame records (plain C++20, no host types)
core/link          shared memory, slots, records, labels, the scene; os_win.cpp for Windows
core/stage         the analyzer (alignment, the Own layer, the scene), the estimator, NNLS, Gram kernels
adapters/vst3      the two plug-ins: processor, controller, the Stage's view, state, channel context
ui/web             the stage page and three.js, bundled at build time
ui/host            the window: choc's WebView, the scene pushed to the page
tests              the core's tests (doctest), link stress tests, the page's maths (Node.js)
bench              benchmarks of the measuring, the estimator and the analysis
tools              build, packaging, activation_test, and tools that inspect a running link
installer          the Inno Setup script
cmake              the page's bundling
external           choc and doctest
```

An `adapters/reaper` folder would hold the optional Exact layer (section 3.3).

Build: CMake and Ninja with MSVC, C++20, x64, static runtime (`/MT`, so hosts need no Visual C++ redistributable), through `tools\build.cmd`. The SDK's CMake gives every target its own flags, `/fp:fast` among them. MixDome's own code sets `/fp:precise` for itself, since the measuring must equal its Python reference and give the same records whatever the block size. The estimator's SSE2 paths keep the plain code's order of operations and give the same bits, and no multiply and add is fused outside the AVX2 kernel, which is held to the others within single precision's rounding. The core builds and tests without any DAW.

## 13. Dependencies and licences

| Part | Licence | Source |
|---|---|---|
| VST3 SDK 3.8.1 (pluginterfaces, base, public.sdk, cmake; vstgui is not built) | MIT | Steinberg's package; used from `MIXDOME_VST3SDK` (default `../VST_SDK/vst3sdk`); not in the repository |
| choc: the 17 files its WebView needs, at commit `8af031c` (2026-10-23), with one change (`external/choc/MIXDOME.md`) | ISC; inside it Microsoft's `WebView2Loader.dll` 1.0.2365.46 as bytes, under Microsoft's own BSD-style licence | github.com/Tracktion/choc |
| three.js r170 | MIT | copied from ReaperForVisual's `web/vendor/three` (from npm's tarball, checked by SHA-512) into `ui/web/vendor/three` |
| doctest 2.5.3 (tests only) | MIT | github.com/doctest/doctest; the single header and its licence in `external/doctest` |
| pluginval (a test tool, never linked or shipped) | GPL-3.0 | Tracktion; a separate download |
| Inno Setup 7.1.1 (makes the installer; its setup and uninstall code are in the installer, not in the plug-in) | Inno Setup's own licence | jrsoftware.org |
| WebView2 runtime | Microsoft's | part of Windows 11; not shipped |
| MixDome | AGPL-3.0-only, with an additional permission under section 7 for Microsoft's WebView2 loader (its text in the README) | |

## 14. What is not in the first version

Control of the mix (never); sections of a song (REAPER only gives markers, later); a measure of how near or far a part sounds (later, kept apart from Z); a setting for what a silent part does (later); surround; macOS, CLAP, AUv2 and AAX; a window per Node; any cloud or network feature.
