# MixDome: how it works and how it is tested

This document walks through MixDome in the order the sound goes, from a plug-in's input to the shape on the stage, and then tells how it is tested and what the tests do not cover. It names the code at each step, so that it can be read beside the source.

[DESIGN.md](../DESIGN.md) is the record behind it: every decision with its figures, the budgets and the accuracy gates, and what was tried and given up. Where this document gives a number without its whole story, the section of DESIGN.md it comes from is named.

## Contents

- [1. The problem](#1-the-problem)
- [2. The plug-ins and the link](#2-the-plug-ins-and-the-link)
- [3. Two ways to work out the mix](#3-two-ways-to-work-out-the-mix)
- [4. The work by the sound, step by step](#4-the-work-by-the-sound-step-by-step)
- [5. When a part is sure](#5-when-a-part-is-sure)
- [6. From the analysis to the window](#6-from-the-analysis-to-the-window)
- [7. How it is tested](#7-how-it-is-tested)
- [8. Limits, and why](#8-limits-and-why)

## 1. The problem

A mix is a sum. Each track goes through its own effects, its fader and pan, into buses that have effects of their own, and on to the master. Where a part sits in the mix (its level, side, height and width) is what is left of it at the end of that way, not what is on its track.

A plug-in in a DAW cannot ask the DAW for the routing: VST3 gives a plug-in its own track's name and colour, and nothing of where the track goes. So MixDome reads the routing from the sound itself. It hears each source, each bus and the mix, and works out what of each source is in the mix.

Two rules follow from that, and run through everything below:

- **What MixDome draws as sure must be right.** It is a reading the user may act on, so a part is drawn in full only where its level is known to within 1 dB, and faint, with the reason, everywhere else.
- **MixDome changes nothing.** Every plug-in copies its input to its output as it is, with no latency. The analysis runs beside the audio and never holds it up.

## 2. The plug-ins and the link

The five plug-ins (Node, FX Return, Bus First, Bus Last, Stage) are one processor class (`adapters/vst3/processor`) with a kind and a role. What differs is what the Stage does with what each one writes.

**The link** (`core/link`) is a block of shared memory that every MixDome instance of one DAW session opens by the session's process. It has 512 slots. An instance claims a slot when it is created and keeps it with its saved state, so a part keeps its identity across saves, reopens and duplicates. `os_win.cpp` is the only file that knows the operating system. The Stage reads the link as untrusted input: a slot can be half written, stale, or torn by a crash, and every reader checks sequence numbers and sizes before it trusts what it read (DESIGN.md section 5).

**What each instance writes** (DESIGN.md sections 5.3 and 5.7), on the audio thread, without a lock and without waiting:

- **Hops:** sums of left squared, right squared, left times right and the peaks, block by block. They give side and width.
- **Frames:** every 2048 samples at 44.1 and 48 kHz (about 43 ms), a Hann window and one complex FFT of `z = L + iR`, which carries both channels at once; band sums and every second bin. They give height and level for the estimate.
- **Its sound:** the last 2.7 seconds of its two channels, kept in a ring. This is what the work by the sound (section 4) reads.
- **Its labels:** the track's name, colour and index, as the host gives them through VST3's channel context, and what the user set in the window (a name, a colour, a role, followed or not).

A Node's whole measuring costs about 0.04 % of one core at 48 kHz (`bench/measure_bench`, DESIGN.md section 10). An instance with no Stage in the session, or on silence, or while the host renders, does next to nothing.

## 3. Two ways to work out the mix

The Stage works out the mix in one of two ways, by what is in the session (`core/stage/sound_scene`, DESIGN.md section 5.11).

**Nodes alone** (`core/stage/estimator`, DESIGN.md section 3.2). With a Node on each part and nothing on the buses, the Stage compares the parts' spectra with the mix's. For each narrow band it solves for complex filters, one per part and side, by non-negative least squares over the last second, with a fast gain for fader rides and the mix's time shift undone. This follows faders, pans, EQs, polarity and mid/side processing between a Node and the Stage. What it cannot follow is a change of level from moment to moment between the Nodes and the Stage, such as a compressor on a bus: the parts that compressor moves are left faint. This is how 0.0.2 worked, and projects made for it still work this way.

**With Bus First and Bus Last.** A Bus First at the start of a bus's effects and a Bus Last at their end hear what goes in and what comes out. With both, the Stage can learn what the bus does from its own sound, and then carry each part through it. This is the work by the sound, and where there is a Bus First or a Bus Last in the session it decides what is sure. The rest of this document is mostly about it.

## 4. The work by the sound, step by step

It runs on a thread of the Stage's own, below normal priority, beside the audio (`core/stage/sound_watch`). It reads every instance's kept sound, about one second at a time, and leaves its newest answer for the window. Nothing waits for it.

### 4.1 Lined up

`core/stage/line_up` takes the same stretch of the project's time from every instance, to the sample, from inside one unbroken run of each. A block one sample off is no break, since hosts round positions after a jump. The passes of a loop are told apart by the clock. Sound heard while the host renders offline, or while it is stopped, is passed over.

### 4.2 The two ends of a bus

`core/stage/bus_pairs` pairs a Bus First and a Bus Last by their channel: the same name and the same index, as far as the host gives them. The Stage is the end of the master's Bus First. A bus with one end only is named as missing the other.

### 4.3 Who is in which bus

What a Bus First hears is the sum of what is sent to it, each sound times a fader and a pan, and nothing else. So for each bus, about once a second, `core/stage/parents` solves non-negative least squares over the sounds of all Nodes and Bus Lasts, on a window of 4 frames in 25 bands from 20 Hz to 16 kHz. The window counts only when the bus adds up, with less than 0.3 % of its sound left unexplained. A sound is in the bus when more than four times as much is left without it.

The parent of a sound is the bus it was found in most often over each bus's last 128 searches, at least twice (`ParentBook`). A sound moved to another bus while the host plays is struck out of the old one after four searches in which both added up. While a bus is not whole (its Bus Last missing or bypassed), its sound reaches the bus that holds it as its members' own, so they are found there too; when it is whole again, what was found of them there meanwhile is taken back at once (`ParentBook::undoSince`). `core/stage/sound_tree` puts these together, one window at a time.

### 4.4 Faders and pans

The same least squares on each bus's own children only, every 4 frames, with two gains to each side, so that a balance, a stereo pan and a width are all read.

### 4.5 What a bus does

`core/stage/chain` learns each bus's effects from its two ends. The effects hear the sum of the parts, so one part cannot be run through them alone; but what an EQ and a compressor did to the sum, they did to every part in it. So:

- **A filter** of 4096 taps at 48 kHz, learnt over about the last 10 seconds, one for the middle and one for the sides. That covers an EQ of either, a widener and a mono low end.
- **A gain that moves**, one for all frequencies, smoothed over 5 ms. Where that leaves four times as much unexplained, one smoothed over 0.7 ms (a limiter), or one for each of 8 overlapping bands (a multiband compressor).
- **A delay that moves** (tape wow and flutter, a drift) is read every 20 ms from the phase of the two ends' cross spectrum, to a part of a sample, and taken out before the filter and the gain are learnt. Each part is read again at the same delay.
- **A filter that moves** (a phaser, an auto-filter) is followed short frame by short frame where the filter and the gain leave at least a five-hundredth of the bus.
- **Latency inside a bus** that the host does not count is read by the sound, up to 8 frames, and undone.

### 4.6 Up to the Stage

`core/stage/shares` follows each part from the innermost bus out, a second of sound at a time: the part as its bus hears it (through its fader), then the bus's filter and gain, then the next fader, and so on to the Stage. There it is a sound of its own, and its level in each band is measured, not estimated. Its side, width and height are worked out from that sound with the same windows as a Node's own.

### 4.7 An instance that stops

An instance other than the Stage whose sound has not come for 2 seconds of the sound's own clock, while the Stage's has, is left out until it comes again (`SoundWatch::stalled`). That is a bypassed plug-in in a host that does not call it (REAPER), a muted track that a host does not process, or a project tab that does not play. A missing Bus First or Bus Last is then named as missing, and what a missing Node would have explained is sound from no Node, which is said. Without the rule, the work waited for it, and so did everything that goes the same way.

### 4.8 Its share of a core

The thread may take 20 % of one core over some seconds. Where more would be needed, fewer parts are worked out, the loudest in the mix first, down to four; the others are not sure. While the window is closed it only keeps up what takes longest to find (who is in which bus, the faders, what each bus does), every ten seconds. The measured cost is in section 8.

## 5. When a part is sure

**The doubt** (`core/stage/shares`, DESIGN.md section 5.9) is how far off a part's level can be, in dB. It is the sum of what is not explained on the part's way to the Stage, as a share of the part's own sound:

- at each bus's start, all that its children do not add up to, held against each child whole, since it could all be that child's;
- at each bus's end, what the filter and the gain do not explain, in the bands where the part is, more of it for a part that is quiet there;
- where the fast gain or the band gains were taken, how far apart the part comes out through the slow gain and through the fast one: something that moves the phase without moving any level (tape wow and flutter, a phaser, a chorus) can pass for a fast gain and put its error into the parts' levels, most of all in the bass;
- under a saturator or a clipper, how far apart the part comes out through the 5 ms gain and through a gain that follows the sum from instant to instant: such effects take the most from the sum's peaks, and a part away from them keeps more than the 5 ms gain gives it;
- a lone hit after silence through a bus that compresses, and two parts of one bus that cancel each other in a band (a bass amp and its DI opposite in phase), count more, since there the bus's sum says little of what was done to each.

**Sure** is a doubt of at most 1 dB. Never sure: a part in no bus; one heard in two buses, since one share is not all of it; one whose place is not known for part of the second; one that brings its bus less than -60 dB; a part with a gap in any sound on its way; and any part while its faders are not known.

**Why a part is faint** is the first thing missing on its way to the Stage: a bus with no Bus Last; the part, or what a bus sends on, in no bus; a part heard in two buses; else the bus that leaves most of it unexplained, at its start ("hears more than its parts make up") or at its end (what its effects do is not followed closely enough), with one kind told apart: a delay or a filter that moves. These reasons come to the window with each part.

With Nodes alone the rule is different, and stricter in what it needs (DESIGN.md section 3.2, "What is drawn as sure"): the part settled for 4 seconds, how far off its level can be at most 0.6 dB, and the Nodes explaining 99.5 % or more of the mix where it sounds.

## 6. From the analysis to the window

**The scene.** The analysis thread writes a scene into the link 20 times a second: per part its values (Own, Estimated, or by the sound), whether it is sure and why not, its bus, its doubt; the list of buses with what each lacks; the mix's own values (DESIGN.md section 5.11). Where the sound decides, what is drawn is the moment all the last answers have reached, 1.4 to 1.6 seconds behind what is heard, so that it moves evenly.

**The window** (`adapters/vst3/stage_view`, `ui/host/stage_window`, `ui/web`) is a WebView2 page bundled into the plug-in. The Stage's controller reads the scene block by its sequence number, in whatever process the host runs it, and hands it to the page, at most one waiting. Nothing runs while no window is open.

**What the page draws** (`ui/web/stage_map.js` holds the maths, tested by `tests/stage_map_test.mjs`; DESIGN.md sections 2 and 7):

- Side by the tangent law, with the speakers at 30 degrees. Level in the mix as nearness: louder is nearer. Width as spread along the arc.
- Height on the ear's ERB-number scale (Glasberg and Moore 1990), the scale the Hearing model works on, so each step of height is one width of the ear's filter. Hearing's height is the centre of the part's loudness (Moore and Glasberg's model, behind ISO 532-2); Signal's is its spectral centre.
- Ear level at 2 kHz, and a band from 1 to 3.5 kHz where hearing listens closest. The median heard centre of the mixes MixDome was tested on is about 1.3 kHz, so the ears stand near the middle of the mix, and a part drawn above them is heard above 2 kHz.
- A part goes to sure only once the analysis has called it sure for 2 seconds on end, and to faint at once. On 95 seconds of a project recorded from REAPER this cut the changes between faint and sure by 38 %, and the time drawn as sure from 45 % to 35 % of the time the parts were heard.
- Each faint part carries one sign for the kind of its first reason: set-up (!), an effect not followed (~), settling (…), overlap (≈). The key in the window explains them.

## 7. How it is tested

### 7.1 Tests in the repository

`tools\build.cmd` builds and runs them all through `ctest` (see [CONTRIBUTING.md](../CONTRIBUTING.md)):

- **`mixdome_tests`**, about 200 doctest cases, need no DAW: the measuring against a reference (`test_measurer`, `test_fft`), the link and its labels read as untrusted input (`test_link`), the estimate (`test_estimator`, `test_stage`), the Hearing model against its published values (`test_hearing`), and the work by the sound: the kept sound (`test_sound`), who is in which bus (`test_parents`), the shares through made buses, with moving delays and filters checked part by part against the truth (`test_shares`), the scene (`test_scene`), and the thread in a made session with its host's timing (`test_watch`, with `watched_host.h` and `made_session.h`). A bypassed Bus Last and a Node the host stops calling are each a test there: both fail without the fix they test.
- **Stress tests**: writers and readers on one link at full speed (`link_stress`, `sound_stress`, `labels_stress`), checking that no record and no kept sound is torn, and a session played in real time beside the thread (`watch_stress`).
- **`stage_map`**: the page's maths, under Node.js.
- **`activation`** (`tools/activation_test`): the built plug-in loaded as a host does, in the orders seen in real hosts, including Fender Studio Pro's doubled loads, for each of the five plug-ins.
- **Steinberg's validator** runs as part of the build. [pluginval](https://github.com/Tracktion/pluginval), a separate tool, is run on the bundle at strictness level 10 before a release.

### 7.2 Made mixes with a known answer

The figures for how sure "sure" is come from mixes made in Python from multitracks of real songs (three songs, and a fourth kept back as a check that the limits were not fitted to the first three). Making the mix is what gives the answer:

- Each part gets a fader and a pan, and some get rides that move their level during the song.
- Each bus's EQ is applied to each of its parts. Its compressor's gain is worked out from the bus's sum and applied to each part. A saturator's gain, from instant to instant, is worked out from the sum and applied to each part the same way. Buses go into buses, and the master has processing of its own.
- So each part's own sound at the output is known, and the parts add up to the output exactly. Each part's true level in the mix is its own sound at the output against the mix.

The sets vary one thing at a time against a session set up as advised: parts with no Node, an effect after some Nodes, the host's delay compensation off, latency not told, a part moved or sent twice, a fader shut, reverb or a widener on buses, multiband compression on every bus, hard clipping, tape (saturation, wow and flutter, hiss), drifts, jitter, a phaser, a chorus and an auto-filter on the master or on a bus, a clipper or a saturator with an EQ after it.

**Replayed** by `tools/parents_replay --live`, which runs the Stage's own code on the files: the sound handed over in blocks as a host would, with the window opened at a given moment if asked, and nothing known beforehand.

**Scored** one reading per part each second (24 frames), after the first 1.7 seconds, for every part above -40 dB of the mix: the error is the part's level as MixDome reads it against its true level, in dB of power; right is within 1 dB; sure is a doubt of at most 1 dB. Weighted by loudness as well, since a loud part counts for more on the stage than a quiet one.

The 123 runs of the safety suite, as the release reads them (DESIGN.md section 5.9):

| Runs | Readings sure | Sure readings off by more than 1 dB |
|---|---|---|
| 55 made mixes (the sets above without tape or moving effects) | 60.6 % | 0 |
| 26 with tape | 73.3 % | 0 |
| 24 with a phase that moves on the master | 76.2 % | 0 |
| 10 with such an effect on a bus | 72.7 % | 0 |
| 8 with a clipper or a saturator and an EQ after it | 71.1 % | 0 |

The furthest off of any sure reading is 0.94 dB. Where the session was set up as advised, 84.3 % of the readings were sure, 97 % by loudness. The suite is run again after every change that can touch the analysis, and its readings are compared with the last run's: a change to the window alone leaves them the same to the byte.

With Nodes alone, the same kind of scoring on 223 made mixes with 31 kinds of processing: 27.1 % of the readings sure, 99.95 % of those within 1 dB, 97.9 % in the worst mix (DESIGN.md section 3.2).

### 7.3 In a DAW

- **REAPER 7.86**: a project of 17 parts and 6 buses, every part and bus in its right place with the buses' effects off and on, over jumps and in a loop, the gains within 0.001 dB of the faders and pans; and a demo project with 12 parts sounding in 6 buses and a mastering chain, 4 to 10 of them sure from one second to the next with the window open.
- **Real effects** on buses and on the master (REAPER's phaser, chorus and sweeping filter, and Abbey Road J37 tape with its wow and flutter), checked against renders of each part alone through the same chain: no reading drawn as sure was off by more than 1 dB.
- **Faults set up by hand**: a Bus First, a Bus Last, a Node and the whole chain of a bus bypassed while playing, and an FX Return swapped in for a Node on a return. Each was named, and the parts were sure again within about 8 seconds of putting it back.
- **Cubase LE 15 and Fender Studio Pro 8** were tested with Nodes alone in earlier versions. Bus First, Bus Last and FX Return have not been tried in a full session in either.

### 7.4 What is not in the repository

The multitracks are not ours to share, and the scripts that build the made mixes and score them are not in the repository. The method above is written so that it can be repeated with any multitracks: build the mix so that each part's own sound at the output is known, replay it with `tools/parents_replay --live`, and score one reading a second.

## 8. Limits, and why

- **Effects that add sound of their own** (a reverb or a delay on a bus, a chorus): what comes out is not a filter and a gain of what went in, so the bus leaves much unexplained and its parts are faint. A reverb belongs on a return, with an FX Return on it.
- **A part that reaches the mix by two ways at once** (a send before the fader to a parallel bus): one share is not all of it, so it is never sure.
- **A source without a Node**: its bus does not add up while it sounds, and the parts of that bus are found only where it is quiet.
- **Effects that change faster than they can be followed** (a multiband compressor working hard), and a tape whose wow and flutter swing the sound faster and deeper than can be followed (J37 with its wow and flutter turned far up): faint, the second with the general reason, since by its powers alone it looks like a chorus.
- **The host's delay compensation off**, or latency after a Node that the host is not told: much less is sure (14 % of the readings in the made set).
- **Cost.** The work by the sound is over its budget in the worst case: every part stereo and sounding all the time, every bus processed, about 9 % of one core at 64 parts against 5 %, and 20 % at 128 against 12 % (`bench/tree_bench`, DESIGN.md section 10). On real mixes about 9 %, up to about 15 % with multiband compression on every bus. Past its share, fewer parts are worked out; what is sure stays as right.
- **Late by design**: the stage is shown about 1.5 seconds after it is heard, and parts become sure about 10 seconds after the window opens or the mix changes.
- **Made mixes and one host.** The figures above are measured on made mixes and in REAPER. Other effects and other sessions can do worse.

What comes next is in [ROADMAP.md](../ROADMAP.md), and every change in [CHANGELOG.md](../CHANGELOG.md).
