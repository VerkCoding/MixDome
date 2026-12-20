# MixDome

English | [Tiếng Việt](README.vi.md)

MixDome draws your mix as a stage in 3D while it plays. Each part sits where you hear it from left to right, as high as you hear it in frequency, as near as it is loud in the mix, and as wide as it sounds. MixDome also says how sure it is of each part, and draws a part in full only when its level in the mix is known to within 1 dB.

[![The Stage's window while a song plays: the stage in 3D, the trumpet selected with its details, then the Top and Front views](docs/images/stage-en.webp)](docs/images/stage-en.mp4)

*Twenty seconds of a song in REAPER, without sound ([as a video](docs/images/stage-en.mp4)): the stage in 3D, the trumpet selected and the details shown, then the Top and Front views. Every track and return has a Node, each bus with effects has a Bus First and a Bus Last, and the Stage is last on the master. The parts marked ~ go through a bus whose effects are not followed closely enough at that moment, most of them the drum bus.*

Version 0.0.3 is a beta for 64-bit Windows. It was tested in REAPER 7.86 (see [Hosts](#hosts)). It is free and open source software under the AGPL-3.0, runs only on your computer and sends nothing over the network.

## Contents

- [What MixDome is](#what-mixdome-is)
- [Why it exists](#why-it-exists)
- [What you need](#what-you-need)
- [Install](#install)
- [Your first session](#your-first-session)
- [Where to put the plug-ins](#where-to-put-the-plug-ins)
- [Reading the stage](#reading-the-stage)
- [Sure and faint parts](#sure-and-faint-parts)
- [The window](#the-window)
- [Hearing and Signal](#hearing-and-signal)
- [Buses and returns](#buses-and-returns)
- [Using it well](#using-it-well)
- [When something looks wrong](#when-something-looks-wrong)
- [Known limits](#known-limits)
- [Hosts](#hosts)
- [What it costs](#what-it-costs)
- [Privacy](#privacy)
- [Uninstall](#uninstall)
- [How it works](#how-it-works)
- [Disclaimer](#disclaimer)
- [Help, feedback and contributing](#help-feedback-and-contributing)
- [Licence](#licence)

## What MixDome is

MixDome is five VST3 plug-ins in one file:

- **MixDome Node** goes last on each track you want on the stage. It measures the track and passes its audio through unchanged.
- **MixDome FX Return** goes last on each effect return, such as a reverb or a delay. It is a Node that is marked as a return from the start.
- **MixDome Bus First** and **MixDome Bus Last** go at the start and at the end of each bus that has effects of its own, on the same channel. From the two, MixDome works out what the bus does to each part that goes through it.
- **MixDome Stage** goes last on the master. It measures the mix, reads every Node and every bus, and draws the stage in its window.

What it is not:

- **Not a mixing assistant.** It does not tell you what to change, does not score a mix and does not say whether a mix is good. It shows where the parts are; what to do about it is your call.
- **Not a controller.** It never touches your faders, pans, effects or project, and never changes your audio: each of its plug-ins copies its input to its output as it is (a render was the same to the bit with MixDome and without it in REAPER, Cubase and Studio Pro).
- **Not a loudness meter for delivery.** Its levels are each part against the whole mix, not LUFS or true peak.
- **Not a replacement for listening.** It is a second view of what you hear, with its own limits (see [Known limits](#known-limits)).

## Why it exists

A meter tells you about the whole mix, a spectrum analyser about frequencies. Neither tells you where one part ends up inside the mix after all that happens to it on the way: its fader and pan, the compressor on its bus, the limiter on the master. Rooms, headphones and tired ears make that hard to judge by ear alone.

MixDome draws it, part by part, as heard at the end of the chain. It does so from the sound alone: it reads no routing from the DAW, so it works the same way in any host that loads VST3 plug-ins.

A wrong picture drawn with confidence is worse than none. So MixDome works out how far off each part's level can be, and draws a part in full only when that is within 1 dB. A part it is not sure of is drawn faint, with a sign that says why. Many faint parts have right numbers; MixDome would rather leave a right part faint than draw a wrong one in full.

## What you need

- 64-bit Windows. Tested on Windows 11; Windows 10 has not been tried.
- A DAW that loads VST3 plug-ins.
- Microsoft Edge WebView2 for the Stage's window. Windows 11 already has it. If the window says that WebView2 could not be started, install Microsoft's "WebView2 Runtime" (the Evergreen version, from Microsoft's WebView2 page) and open the window again. The plug-ins keep measuring without it; only the window needs it.

## Install

With the installer: close your DAW, then run `MixDome-0.0.3-setup.exe`. It needs administrator rights and puts `MixDome.vst3` in `C:\Program Files\Common Files\VST3`, the folder every DAW scans. The DAW must be closed because Windows does not let a program replace a plug-in that another program has loaded.

This beta is not signed, so Windows may show "Windows protected your PC" when you run the installer. If you downloaded it from MixDome's GitHub page, choose *More info*, then *Run anyway*.

From the zip: copy the folder `MixDome.vst3` from the zip into `C:\Program Files\Common Files\VST3`. Windows asks for administrator rights.

Then let your DAW find the plug-ins:

- REAPER: *Options > Preferences > Plug-ins > VST*, then *Re-scan*.
- Cubase and Studio Pro look for new plug-ins each time they start.

The five plug-ins are listed under VerkCoding, among the analyzers.

## Your first session

1. Put MixDome Node on every track you want on the stage, last in the track's effects. On a track with more than two channels it measures the first two.
2. Put MixDome FX Return last on each effect return, such as a reverb or a delay (see [Buses and returns](#buses-and-returns)).
3. On each bus or folder that has effects of its own, such as a drum bus with a compressor or a premaster bus, put MixDome Bus First first in its effects and MixDome Bus Last last, after every other effect. A bus without effects needs neither.
4. Put MixDome Stage last on the master track (in some DAWs called the output channel or Main), after its compressor, limiter or mastering chain. If the master has effects, put a Bus First first on the master as well. Reference or room correction plug-ins go after the Stage.
5. Open the Stage's window and play.

Each part appears as soon as it is heard. For the first second it is drawn as it sounds on its own track, marked ○ (own). For the next seconds it is drawn faint and marked … (settling) while MixDome follows its sound to the Stage, which takes about 10 seconds after the window opens. After that it is drawn in full when its level is sure, and otherwise faint, with a sign and its details saying why.

The set-up line at the top of the left panel says how the session stands, for example "6/6 buses with both ends · 9/12 parts sure". If a bus is missing one of its ends, the line under the top bar names it and says what to put where.

Projects set up for 0.0.2, with Nodes only and the Stage first on the master, work as before (see [Nodes alone](#nodes-alone)).

## Where to put the plug-ins

MixDome works out where each part sits from the sound itself, by comparing what each Node, each bus and the master hear. It reads no routing from the DAW, so it needs to hear every source of sound in the mix.

| In your session | Put there |
|---|---|
| Each track that plays | A Node, last in the track's effects |
| Each effect return (reverb, delay) | An FX Return, last on the return |
| A bus or folder with effects of its own | A Bus First, first in its effects, and a Bus Last, last in them, on the same channel |
| A bus or folder without effects | Nothing |
| The master | The Stage, last in its effects, and a Bus First first in them if there are any |

On a track, the Node hears everything the track's effects do, compressors included, so put it after all of them.

With a Bus First and a Bus Last on a bus, MixDome finds which parts go into the bus, with their faders and pans, and works out what the bus's effects do to each of them: an EQ, a compressor, a limiter, saturation, as they change from moment to moment. It does the same for the master, from its Bus First to the Stage. Faders and pans on the way, and buses inside buses, are followed too. Meters after the Stage do no harm.

What it cannot follow closely enough leaves the parts concerned faint, with the reason in their details: effects that add much sound of their own, such as a reverb or a widener on a bus, or that change faster than it follows, such as a multiband compressor working hard. A delay that moves (tape wow and flutter, a drift) is read and taken out, and a filter that moves (a phaser, an auto-filter) is followed, so that the parts behind them can be sure; where what moves still leaves much, the bus is named as such. A chorus adds sound of its own and leaves its parts faint. A part whose sound reaches the mix by two ways at once, such as a send before the fader to a parallel bus, is faint as well.

### Nodes alone

Without any Bus First or Bus Last, MixDome compares the parts with the mix the Stage hears, as 0.0.2 did. Put the Stage first on the master then, before its compressor, limiter or tape, and one more Node last on the master, after everything, set to *After master*. MixDome then carries each part through what the master's processing does to the mix, and the top bar says "As heard, after the master's processing". The stage shows a moment late, by the processing's delay (about a third of a second in REAPER after a mastering chain with about 0.16 seconds of latency). When MixDome finds a Node that holds the whole mix, it asks you itself, with the buttons *After master*, *Bus* and *It is a part*; until you answer, that Node is kept out of the analysis.

Between the Nodes and the Stage it follows faders and pans, width controls, polarity flips, mid/side processing, wideners, EQs and plain buses. Processing that changes level over time there, such as a compressor on a bus, leaves the parts it moves faint, and only those. A Node on a bus must then be marked as a bus (see [Buses](#buses)).

## Reading the stage

| What you see | What it means |
|---|---|
| Left or right | Where you hear the part. The speakers stand at 30° on each side. |
| Low or high | Where you hear the part in frequency, from 20 Hz at the floor to 20 kHz at the top (see [Hearing and Signal](#hearing-and-signal)). The height runs on the scale of the ear's own filters (the ERB scale), so the middle of the range, where most of a mix is heard, takes most of the wall. The scale at the stage's left edge reads the heights at the speakers' distance. |
| Your ears and the light band | Your ears and the speakers' tweeters are at 2 kHz. The light band on the wall and floor, from 1 to 3.5 kHz, is where hearing listens closest: the voice, the attack of most instruments, and the start of the ear's most sensitive range. |
| Near and big, or far and small | The part's level in the mix, against the whole mix. The rings on the floor mark 0, -10, -20 and -30 dB. Quieter parts are also drawn fainter. This is level, not distance: a quiet part is drawn far back whatever it sounds like. |
| Stretched sideways | A wide part: its left and right have little in common. A mono part is round. |
| An outline | A bus or a return. |
| Faint, with a sign | Less sure, or still being measured. The sign says which kind of reason (see [Sure and faint parts](#sure-and-faint-parts)). |
| A mark on the floor | Where the part stands, with a line up to it, so that left, right and level can be read from any angle. |
| A thin upright bar | In Hearing, on the part selected or under the mouse: from where a quarter of its loudness lies to where three quarters do. |

Each part's label carries its name only, with a sign before it when there is something to say. The key, at the bottom of the right panel, explains every sign.

Each part is drawn where the mix puts it: after its fader, pan and width, the buses it goes through and the effects on its way. Until MixDome has heard about a second of a part, it draws the part as it sounds on its own track, before its fader and pan. A part that falls silent moves back and fades away.

## Sure and faint parts

Each part is judged on its own: something that puts one part in doubt leaves the others as they are.

With Bus First and Bus Last in the session, a part is sure when its level in the mix is worked out from the sound to within 1 dB: it has been followed to the Stage for a few seconds, every bus on its way adds up at its start, and what the effects of every bus on its way do to it is followed closely enough at its end.

With Nodes alone, a part is sure when all of these hold: MixDome has had it for at least 4 seconds and its level has held within 0.5 dB over the last 2; how far off its level can be is 0.6 dB or less and does not jump from moment to moment; and the Nodes explain 99.5 % or more of the mix where it sounds.

A part that becomes sure is drawn in full only after it has stayed sure for 2 seconds on end, so that it does not blink; it turns faint at once when it is no longer sure.

A faint part carries a sign for the kind of reason. Its details give the reason itself, one line each:

| Sign | Kind | Reasons |
|---|---|---|
| ! | Set-up | It goes through a bus with a Bus First and no Bus Last. A bus, or the master, hears sound its parts do not make up (a track without a Node, or effects on the master before the Stage and no Bus First). Its sound is found in no bus and not at the Stage (it leaves by another output, or goes through a channel with effects that has no Bus First and Bus Last). It goes into more than one bus at once, as with a send before the fader. With Nodes alone: much of the mix comes from no Node. |
| ~ | Effect | What the effects of a bus on its way do to it now is not followed closely enough (they add sound of their own, change fast, or move the sound in time faster and deeper than can be followed). A bus on its way moves the sound in time or sweeps a filter. With Nodes alone: processing after the Nodes moves its level in a way the Stage cannot follow. |
| … | Settling | MixDome is still following it to the Stage or settling on it, it has been sure for less than 2 seconds, or there was no time to work it out (the computer is busy, or the session is very large). |
| ≈ | Overlap | The mix does not tell its level apart from the other parts' well enough: another part sounds nearly the same, such as a double or a second microphone on one instrument, or it lies far under them. With Nodes alone: the Nodes explain under 99.5 % of the mix where it sounds. |

Signs that say what a part is, rather than why it is faint:

| Sign | Meaning |
|---|---|
| ○ | Own: drawn as it sounds on its own track, not worked out from the mix yet. |
| ▢ | A bus, or a whole bus drawn as one shape. |
| ↩ | A return. |
| ? | MixDome asks what it is: click it. |
| · | Silent now. |
| ± | Anti-phase: its left and right cancel in mono. |

A faint part's numbers are still in its details, set in italic: read them as a hint, not a measurement.

How sure "sure" is, measured on made mixes where each part's true level is known all the way to the output (a Node on every track, the sound handed over in blocks as a host would, nothing known beforehand, one reading per part each second):

- With Bus First and Bus Last on every bus with effects, on 46 mixes of three songs: no reading drawn as sure was off by more than 1 dB (the furthest, 0.94 dB). Where the session was set up as above, 84 % of the readings were sure, 97 % weighted by loudness. With a widener on two buses, 77 %; with multiband compression on every bus, 66 %; with reverb on two buses, 36 %.
- On 123 runs with tape, phasers, choruses, filters that move, clippers and saturators, on the master or on a bus: no reading drawn as sure was off by more than 1 dB.
- In REAPER 7.86 with real effects on buses and on the master (REAPER's phaser, chorus and sweeping filter, and Abbey Road J37 tape with its wow and flutter), checked against renders of each part alone: no reading drawn as sure was off by more than 1 dB.
- With Nodes alone, on 223 mixes with 31 kinds of processing: 99.95 % of the readings drawn as sure were within 1 dB, 97.9 % in the worst mix; 27 % of the readings were sure.

These are made mixes and one real host. Other effects and other sessions can do worse; if you find one, please report it (see [Help, feedback and contributing](#help-feedback-and-contributing)).

## The window

The window has a top bar, the stage in the middle, and two panels: *Parts and buses* on the left and *Details* on the right. Each panel hides on its own, by the arrow at its top or its button in the top bar, to a thin rail at the window's edge; click the rail to bring it back. The panels keep their state on this computer. The first time, the right panel is hidden in windows narrower than 1280 pixels, such as the plug-in's window as it opens (960 by 620). Nothing opens or closes a panel by itself: with the details hidden, their rail shows a dot while a part is selected.

### The top bar

From left to right: the status, the point the stage is measured at, how sure the stage is, then the buttons. Each item has a place of its own, so nothing in the bar moves while the music plays.

- The status counts the parts, for example "12 parts heard, 1 not drawn": the parts heard now, and how many are not drawn because they lie more than *Hide under* below the loudest. It may also say "Waiting for the Stage…" (no MixDome Stage runs in this session), "No Node yet", "Nothing heard now", or "The host is rendering" (the stage is empty while the DAW renders, and comes back when it plays again).
- The point names where the numbers are measured:

  | The top bar says | Meaning |
  |---|---|
  | As heard at the Stage | There is a Bus First or a Bus Last in the session: each part as the mix has it where the Stage is, after the buses and the master's effects before it. Shown about 1.5 seconds after you hear it; the tooltip says by how much. |
  | As heard, after the master's processing | Nodes alone, with an After master Node. Its tooltip says how much of the sound the processing adds that is not the parts, such as saturation and noise. |
  | Before the master's processing | Nodes alone, without an After master Node. The stage is right for the mix before the master's processing, which may sound different. |
  | After processing the Stage cannot follow | Nodes alone: the Stage found a compressor, limiter or tape after the Nodes. The parts it moves are faint. |

- How sure: with Bus First and Bus Last, "9 of 12 parts sure", the parts heard that are drawn as sure. With Nodes alone, "97 % explained by the Nodes", how much of the mix's power the parts with a Node explain; the rest is sound from no Node (a track or return without one, noise, a modulated effect). It turns amber under 85 % and red under 60 %, and reads "measuring" while most parts are still settling.
- *Signal* and *Hearing* choose what the height means.
- *3D*, *Top* and *Front* change the view. Drag on the stage to turn it, and use the mouse wheel to move closer or further away.
- *Settings*, *Parts* (the left panel), *Details* (the right panel) and *About*. In windows narrower than 1280 pixels they show only their icons; under 760 pixels the status, the point and how sure take a second row, in short forms. Each tooltip gives the whole.

A line under the top bar gives the mix's own numbers, for example "Mix: 1.0° L, 30 % wide, heard centre 1.29 kHz". A notice takes the same line, marked "!", with its first sentence: what is missing at a bus, by its name ("Drums has no Bus Last", "Drums has no Bus First", "Drums is not found at the Stage", "Drums hears more than its parts make up", "Drums moves the sound in time"), or with Nodes alone, processing the Stage cannot follow, much of the mix from no Node, or "The Nodes explain only 52 % of the mix". *More* opens the whole notice with what to do, and *Hide* closes it until its cause comes back. While the DAW plays faster or slower than normal, the line says so: the mix cannot be lined up with the tracks, and every part is shown as it sounds on its own track.

### Parts and buses (the left panel)

At the top, the set-up line: how many buses have both ends, and how many of the parts heard are sure.

The list shows every part. *Order* chooses how:

- *Tree* (the default): as the sound goes to the mix, from the master down, each bus with what goes into it, each bus's rows in the DAW's track order, so a row never moves. Parts after the master's processing follow under their own heading. A part whose bus is not known yet sits at the top level.
- *Nearest*: by level in the mix, as on the stage, sorted again at most once a second and held still while the mouse is over the list. Buses, parts not drawn, silent parts, parts not heard yet and parts hidden by you follow under their own headings.

Each row has, from left to right:

- **Follow** (the eye): draw the part on the stage or not. A bus's eye sets every part it carries. It is saved with the project, as *Hide* is, and the analysis goes on either way: a part you do not draw still counts in the mix and still makes the others sure or not.
- **Solo** (the round button): draw only the soloed rows; a bus's solo draws the bus and all that goes through it. It lasts while the window is open. The mix row's solo lets every solo go.
- The part's name in its colour, its sign, and its level in the mix in dB, with a bar from -40 to 0 dB. A bus row has a button that draws the whole bus as one shape instead of its parts, and back; that choice is saved with the project, in its Bus Last.

The first row is the whole mix, for comparison. Click a row to select the part; double-click a name to rename it.

Under the list, what the stage draws, all of it the view only:

- *Colour*: *Own*, each part in its own colour; *Bus*, in the colour of the bus it goes into (straight into the master in grey); *Sure*, sure parts in one colour, faint ones in another, settling ones in grey; *Reason*, faint parts in their reason's colour, as their sign and the key have it.
- *Labels*: *All* names; *Loud*, the names of the parts within 12 dB of the loudest; *Selected*, the selected part's name and the one under the mouse. The others keep only their sign.
- *Show*: *All* parts heard, or *Sure only*. The others are still analysed and listed.
- *Hold*: holds the picture still while the analysis goes on; the picture catches up when you let go.
- *Snapshot A*: keeps where every part is now. *Compare* then draws A beside the parts as they are: an outline where each was, and a line to where it is. A part's details add how far it has moved since A, in degrees, dB and height. Useful before and after a change: a fader, an EQ, a compressor.

Colour, Labels and Show are kept on this computer; Hold, Snapshot A and Compare last while the window is open.

### Details (the right panel)

At the top, for the selected part:

- its name (left empty, it takes the track's name as the DAW gives it);
- its colour, with the round button, or *track* for the track's colour;
- what it is: *Part*, *Bus*, *Return* or *After master*;
- *Hide*, which stops drawing it, the same as its eye in the list.

These stay in place, greyed out, while no part is selected.

Then the numbers of the part under the mouse, or of the selected part, always in the same places. While no part is selected, the same boxes give the mix's own numbers.

| Figure | What it gives |
|---|---|
| Heard at | Left or right, in degrees from the centre. |
| Width | 0 % for a point, 100 % from speaker to speaker. |
| Level | The part against the whole mix, in dB. |
| Heard centre | Where the ear hears it: the height in Hearing. |
| Spectral centre | Where its power lies: the height in Signal. |
| Loudness | In sones: 2 sones sound twice as loud as 1. |
| Heard out | How far its level stands over where the average listener stops picking it out of the mix (see [Hearing and Signal](#hearing-and-signal)). |
| Confidence | How far off its level in the mix can be, in dB, as MixDome reads it from the sound. |
| Explained | With Nodes alone, how much of the mix the Nodes explain where this part sounds. |

A figure MixDome does not have reads "-". Under the figures comes the part's loudness in each octave band, with what covers it. Below, in a box that scrolls: the reasons it is faint, whether it is heard out and the parts that cover it most, *Shares its sound with* another part when the two sound nearly the same (their level together is sure, how it splits between them less so), where the middle half of its loudness lies, and where its numbers are measured and how late they are shown.

At the bottom, the key: what the shapes, the height, the band and every sign mean. Click its title to fold it.

### Settings and About

*Settings* holds five choices, kept on this computer:

- *Response*: how fast the parts follow the music. Normal places each part by its last half second (left or right, and width) and its last second (height and level). Fast uses half those times, Slow twice.
- *Listening*: how loud you listen, for Hearing. *Normal* means pink noise at -20 dBFS in one channel plays at 83 dB SPL from its speaker (a common studio calibration); *Quiet* is 10 dB under that and *Loud* 10 dB over.
- *Hide under*: parts more than this many dB under the loudest part are not drawn, so noise floors and bleed do not clutter the stage. From 20 to 60 dB; 40 dB by default.
- *Theme*: *Dark* (the default), *Light*, *Pure black*, *Pure white*, or *Windows*, which follows Windows' dark or light setting for apps.
- *Language*: *English*, *Tiếng Việt* (Vietnamese), or *Windows* (the default), which follows Windows' display language. In Vietnamese, numbers take a decimal comma, as in 1,38 kHz.

*About* gives a short version of this page. *Show analysis details*, at its end, adds a line under the top bar with the analysis's own numbers, for reports.

The four themes, at the same moment of the same song:

| Dark | Light |
|---|---|
| ![The Stage's window in the Dark theme](docs/images/stage-dark-en.png) | ![The Stage's window in the Light theme](docs/images/stage-light-en.png) |
| **Pure black** | **Pure white** |
| ![The Stage's window in the Pure black theme](docs/images/stage-black-en.png) | ![The Stage's window in the Pure white theme](docs/images/stage-white-en.png) |

Each part starts with its track's name and colour as the DAW gives them. What you set for a part yourself (name, colour, role, drawn or not) is saved with the project, in that part's MixDome Node, and comes back when you open the project again. The DAW's undo does not undo it.

## Hearing and Signal

The two buttons in the top bar choose what the height means:

- *Hearing* (the default) puts a part where your ear finds its loudness: the centre of its loudness at its level in the mix, after the ear's sensitivity to each frequency at your listening level. A kick is heard near 1 kHz, from its click, although most of its power is in its thump.
- *Signal* puts a part where its power lies: its spectral centre. The same kick sits near 40 Hz.

Both are drawn on the same ERB scale, and a part's details give both.

Hearing assumes you listen on speakers in front of you at the level set in *Settings > Listening*. It uses a standard loudness model (Moore and Glasberg's, behind ISO 532-2). The height is each part's loudness as if nothing else played: in a full mix the model would hear almost every part as covered by the rest, which is not what listeners report. With Bus First and Bus Last, or an After master Node, it hears each part as it comes out of the master's processing; with Nodes alone and no After master Node, at its level at the Stage, before that processing.

What covers a part is shown in its details instead:

- Under each octave band, how far the part stands above (+) or under (-) the threshold that the rest of the mix sets there (masking by Moore, Glasberg and Baer). The band is drawn in the part's colour when it is 3 dB or more over, paler within 3 dB, and grey under.
- *Heard out*: how far the part's level is above (+) or under (-) where the average listener stops picking it out of the mix, from a published listening test with 656 listeners (Hake and others, 2023). At 0 dB the average listener only just picks it out. People differ from the average by several dB either way, and a part under 0 dB can still be heard as part of the sound of the mix.
- *Covered most by*: the parts that cover it most, with their shares. What goes with the part in the mix (its other microphones, its doubles, the buses it goes through) is heard with it and never counts as covering it. A part that is partly the same sound is marked "(partly the same sound)", and only the rest of its sound counts.

These values take about a second of the part's sound to work out, and they follow the music: a part that plays in bursts is judged at its bursts.

## Buses and returns

### Buses

Put a Bus First at the start and a Bus Last at the end of each bus that has effects of its own. The two are paired by their channel: the channel's name and number, as far as the DAW gives them. A bus with only one of the two is named in the line under the top bar. With a Bus First and no Bus Last, the parts that go through the bus are faint (!); with a Bus Last and no Bus First, the whole bus is drawn as one shape, since nothing is known of its parts. Where the bus's effects change its sound, the bus that holds it does not add up either, and the parts that go through that one are faint as well. A Bus First or Bus Last that the DAW does not call (bypassed in REAPER, for one) counts as missing until it is called again, and a few seconds after that the bus's parts are worked out again. Bypassing the whole effect chain of a bus's channel leaves a bus with no effects of its own, which needs neither.

A Node on a bus is not needed with Bus First and Bus Last; if one is there, mark it as a bus, or take it off. With Nodes alone you can put a Node on a bus to see it: click it, then *Bus*. It is then left out of the analysis and drawn as an outline, as it sounds on its own track. Left as an ordinary part, the parts that go through that bus read far too quiet.

When MixDome finds a part that other parts explain, it asks whether it is a bus, with the buttons *Mark as bus* and *It is a part*. Until you answer, that part is kept out of the analysis. *It is a part* tells MixDome not to ask about it again.

### Returns

Put a MixDome FX Return last on each effect return, such as a reverb or a delay. It is a Node marked as a return from the moment it is added, so it is never taken for a bus. A Node on a return does the same once you mark it: click the part, then *Return*. Either way you can mark it otherwise in the window, and the project keeps what you chose. MixDome counts a return as a sound of its own, since a reverb's output is not just its sends turned up, so the return's sound is explained and does not make the parts less sure. It is drawn as an outline.

A return without a Node is sound from no Node: the bus or the master it goes into hears more than its parts make up, and the parts that sound with it are faint.

## Using it well

- **Put a Node on every source.** Every track that plays, and an FX Return on every return. MixDome hears the mix as the sum of what it knows; what it does not know makes the rest less sure.
- **Give it time.** About 10 seconds after the window opens, after a part begins and after you change the mix. Play a passage through rather than jumping around: a jump starts the reading afresh.
- **Read sure parts as measurements, faint parts as hints.** A faint part's sign says what kind of thing stands in the way; its details say exactly what, and often what to do.
- **Compare, rather than stare.** Take *Snapshot A*, make one change, and *Compare*: how far each part moved is easier to judge than where it is.
- **Narrow the view, not the mix.** *Solo* and *Follow* change only what is drawn, so you can look at one bus at a time while you listen to the whole mix.
- **Bypass what moves the sound in time while you read.** Tape wow and flutter, vibrato and strong modulation are what MixDome follows least well. Bypass them while you read the stage, then switch them back on: they hardly change the levels.
- **Set *Listening* to how loud you actually listen,** so that Hearing's heights and *Heard out* match what you hear.
- **Remember what the stage is.** Near means loud in the mix, not close in space. The heights are where the ear finds each part, not where it ought to be. There is no right shape for a mix.

## When something looks wrong

| What you see | What to try |
|---|---|
| Parts that go through a bus are faint with "!" | The bus lacks one of its ends, or something goes into it without a Node. The line under the top bar names the bus: put the missing Bus First or Bus Last on the same channel, or a Node on the track or return that has none. A bypassed Bus First or Bus Last counts as missing: turn it on again, or bypass the effects between the two instead. |
| A bus "is not found at the Stage" | Its sound leaves by another output, or goes through a channel with effects that has no Bus First and Bus Last. |
| A bus "hears more than its parts make up" | A track or return goes into it without a Node (a bypassed Node counts as none), or a part reaches it by a second way, such as a send. |
| Parts behind a bus are faint with "~" | An effect on that bus adds sound of its own (reverb, chorus, widener) or changes fast (a multiband compressor working hard). Read them as hints, or bypass the effect while you read. |
| A bus "moves the sound in time" | An effect on it moves the sound in time or sweeps a filter (tape wow and flutter, vibrato, a drift, an auto-filter). Bypass it while you read the Stage. The notice goes about 15 seconds after it is bypassed. |
| Most parts stay faint with "…" | Give it about 10 seconds of playing. If it lasts, the computer may be too busy: the Stage's work runs below normal priority and gives way to the audio. |
| Two parts are faint with "≈" and one "Shares its sound with" the other | They sound nearly the same, such as a double. Their level together is right; the split between them is less sure. |
| With Nodes alone, the top bar says "After processing the Stage cannot follow" | The Stage sits after a compressor, limiter or tape. Put Bus First and Bus Last on that bus, or move the Stage first on the master and add an After master Node. A reverb or delay return without a Node can look the same. |
| With Nodes alone, the figure stays low | Some sound comes from no Node: a track or return without one, noise, or a modulated effect. Just after the Stage starts, two parts of nearly the same sound that begin together can take 20 seconds or more. |
| Parts that go through a bus read far too quiet | A Node on the bus is not marked as a bus. Click it and choose *Bus*, or take it off when the bus has a Bus First and a Bus Last. |
| A part shows "?" | MixDome asks whether it is a bus, or whether it holds the whole mix. Click it and answer; until then it is kept out of the analysis. |
| A part is missing from the stage | Look in the list: it may be more than *Hide under* below the loudest part, silent, not heard yet, not followed (its eye off) or left out by a solo. |
| Every part shows "○" | The DAW plays at a rate other than normal, or MixDome has not heard a second of the parts yet. |
| The window says "Waiting for the Stage…" | No MixDome Stage runs in this session. Put one on the master. |
| The window says that WebView2 could not be started | Install Microsoft's WebView2 Runtime (see [What you need](#what-you-need)). |
| In Cubase, a bypassed Node stays on the stage | Cubase still calls a bypassed plug-in. Deactivate the Node instead (see [Hosts](#hosts)). |

## Known limits

- **A tape whose wow and flutter are turned far up is not told apart.** Abbey Road J37 with its wow and flutter far up swings the sound by about 0.5 ms twenty times a second, faster and deeper than MixDome follows. The bus is not named as moving the sound in time; its parts stay faint with the general reason (~). At the usual depth such a tape is followed. Bypass it while you read the stage.
- A chorus, a reverb or a widener on a bus adds sound of its own, and a multiband compressor working hard changes faster than MixDome follows: the parts behind them are left faint.
- A part that reaches the mix by two ways at once, such as a send before the fader to a parallel bus, is faint.
- A reverb or delay return without a Node is sound from no Node, and the parts it sounds with are faint.
- With Bus First and Bus Last, the stage is shown about 1.5 seconds after you hear it, and parts become sure about 10 seconds after the window opens or the mix changes. A part that becomes sure is drawn so 2 seconds later still, so a part that is sure only in short moments stays faint.
- MixDome errs on the side of faint: many faint parts have right numbers. In sessions with heavy processing on every bus, few parts may be drawn as sure.
- Two Nodes that carry nearly the same signal, such as a doubled take or two microphones on one source, share their total level correctly but not the split between them.
- Two parts of nearly the same sound that begin together, such as two piano parts in an intro, can take 20 seconds or more to be worked out after the Stage starts.
- With Nodes alone, processing after the Nodes that changes level over time cannot be followed closely: the parts it moves are faint. With an After master Node the stage shows a moment late, by the master processing's delay. With 256 parts, a fader ride in the first half minute after the Stage starts can take about 13 seconds to follow.
- In the worst case the work on the buses takes more than its budget: about 9 % of a core with 64 parts against 5 %, and 20 % with 128 against 12 %. At 128 parts it can reach its limit of 20 %, and then a few of the quietest parts are left faint.
- Level is not distance. What makes a part sound near or far, such as its reverb or its attacks, is not measured.
- Hearing assumes speakers in front of you and normal hearing. It does not model the help that panning gives in hearing a part out, or how familiar the music is to you. Without Bus First and Bus Last or an After master Node, it works on the level at the Stage, before the master's processing. The heard-out margin comes from a test with lead vocals, guitar, bass and piano; for drums and effects it is the same model, not a tested figure.
- Stereo only: surround is not drawn.
- Windows and VST3 only for now: no macOS, AU, AAX or CLAP.
- Tested in REAPER 7.86. Bus First, Bus Last and FX Return have not been tried in a full session in other DAWs yet (see [Hosts](#hosts)).

## Hosts

Version 0.0.3 was tested in REAPER 7.86 on Windows 11. Before it was built, the way it lines up a bus's two ends with the Nodes was tried with a test plug-in in REAPER 7.85, Cubase LE 15 and Fender Studio Pro 8, and lined up to the sample in each. Version 0.0.1 was tested in all three, and the notes below come from those tests. Other DAWs that load VST3 plug-ins should work; reports of how they do are welcome.

Bus First and Bus Last are paired by the channel's name and number as the DAW gives them; in a DAW that gives neither, two buses of one name are paired in the order MixDome meets them.

| Host | Version | Notes |
|---|---|---|
| REAPER | 7.85 and 7.86 | A bypassed plug-in is not called at all. A bypassed Node counts as missing: its part falls silent, and its track's sound, which still plays, is sound from no Node. A bypassed Bus First or Bus Last counts as missing (see [Buses](#buses)), and a bypassed Stage stops the stage. |
| Cubase | LE 15 | A bypassed plug-in is still called, so a bypassed Node keeps measuring and stays on the stage. To take it off, deactivate it (Alt-click its bypass button). A track's mute acts after its effects, so the Node on a muted track still hears the track while the mix does not; MixDome then finds no trace of that part in the mix and gives it no level. |
| Fender Studio Pro | 8 | A bypassed plug-in is not called, as in REAPER. When it opens a song, Studio Pro sometimes loads every plug-in twice and then uses the second set. MixDome follows the set in use, so each part keeps its identity and settings. When you close such a song, Studio Pro may ask twice whether to save it. |

A DAW session has one stage. A second MixDome Stage, for example in a second project tab, passes its audio through and shows the first Stage's stage. A session can hold up to 512 Nodes.

## What it costs

Measured on an AMD Ryzen 7 5700X3D.

- A Node, a Bus First or a Bus Last uses about 0.05 % of one processor core at 48 kHz (up to 0.1 % at 96 kHz), the copy of its sound for the Stage included. It rests on silence, and uses almost nothing while there is no Stage in the session or while the DAW renders.
- The Stage's work runs on two threads of its own, never on the audio thread, and below normal priority, so that on a busy computer the picture slows, never the sound.
  - Comparing the parts with the mix: about 4.3 % of one core with 64 parts (5.1 % if every part is stereo), 9.8 % with 128 (13.2 %) and 30 % with 256.
  - Working out the buses from the sound, with Bus First and Bus Last: about 9 % of one core on a real mix, and up to about 15 % on mixes with multiband compression on every bus. In the worst case, with every part stereo and playing all the time, about 9 % with 64 parts and 20 % with 128. It never takes more than about 20 % of a core, and drops to about 1 % while the Stage's window is closed and 0.3 % while the DAW is stopped.
  - It holds about 16 MB of memory with 64 parts and 40 MB with 128 for the comparison, and up to 450 MB with 128 parts for the buses at their busiest.
- Each DAW session reserves 65.3 MB of memory for the link between the plug-ins and the Stage, and Windows only commits memory for those in use, about 127 KB each. Each plug-in keeps the last seconds of its sound for the Stage, 1.2 MB at 44.1 and 48 kHz. While the Stage's window is open it runs in Microsoft Edge WebView2's own processes; nothing runs for it while it is closed.

## Privacy

MixDome sends nothing anywhere, and the Stage's page loads nothing from outside the plug-in. It needs no account. It writes nothing to disk except what your DAW saves with your project and the window's own data in `%LOCALAPPDATA%\MixDome`.

## Uninstall

Open Windows *Settings > Apps > Installed apps*, find MixDome and choose *Uninstall*. The uninstaller asks whether to remove the window's data in `%LOCALAPPDATA%\MixDome` as well. It can only see the data of the account it runs as: if Windows asked for another account's password to run it, your own data stays, and you can delete that folder yourself.

If you copied the plug-in from the zip, delete `MixDome.vst3` from `C:\Program Files\Common Files\VST3`.

Projects saved with MixDome still open without it. The DAW reports the plug-ins as missing, and the audio is unchanged.

## How it works

In short: each Node and each bus end keeps the last seconds of its sound in memory shared on your computer. The Stage lines these up in time with what it hears, finds from the sound which parts go into which bus, and learns what each bus does to its sum (a filter, a gain that moves, a delay that moves) from the bus's two ends. It then carries each part, on its own, through its fader, its buses and the master, and measures it where the Stage is. How far off each step can be is added up as the part's doubt in dB; a part is sure when that is at most 1 dB. The height in Hearing comes from Moore and Glasberg's loudness model; what covers a part, from Moore, Glasberg and Baer's masking.

Nothing is hidden: the whole design, with its figures and what was tried and given up, is in [DESIGN.md](DESIGN.md); how it is tested, the made mixes and how they are scored, in [docs/TECHNICAL.md](docs/TECHNICAL.md); what comes next in [ROADMAP.md](ROADMAP.md); and every change in [CHANGELOG.md](CHANGELOG.md).

## Disclaimer

MixDome is a measuring aid. It comes with no warranty of any kind, to the extent the law allows (see sections 15 and 16 of the [licence](LICENSE)). Its figures are estimates worked out from sound, with the limits described above; they can be wrong, most of all for faint parts and in sessions unlike those it was tested on. Do not rely on it alone for decisions that matter: listen, and check on the systems your music will be played on. MixDome does not judge whether a mix is good, and nothing it shows is advice about your music.

VST and Cubase are trademarks of Steinberg Media Technologies GmbH. REAPER is a trademark of Cockos Incorporated. Abbey Road and J37 are trademarks of their owners, as are the other product names here. MixDome is not made by, endorsed by or connected with any of these companies.

## Help, feedback and contributing

Open an issue on [MixDome's GitHub page](https://github.com/VerkCoding/MixDome/issues). Please include your DAW and its version, your Windows version, and what you did and saw. A screenshot of the window helps, with *About > Show analysis details* on if the numbers look wrong. A session where a part drawn as sure is clearly wrong is the most useful report of all.

To build MixDome yourself or to help with it, see [CONTRIBUTING.md](CONTRIBUTING.md).

## Licence

- MixDome is licensed under the [GNU Affero General Public License v3.0 only](LICENSE). Use it for any audio work, paid or not: the music, mixes and renders you make with it are yours.
- The name "MixDome" is not licensed under the AGPL. A modified version must use another name.
- Includes the Steinberg VST3 SDK (MIT licence), [choc](https://github.com/Tracktion/choc) (ISC licence) with Microsoft's WebView2 loader (Microsoft's redistributable licence), [three.js](https://threejs.org/) (MIT licence), and, as data, numbers of the loudness model behind Hearing from two open implementations of it (BSD-2-Clause and GPL-3.0). See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
- For other licensing terms, contact the author.

Copyright (C) 2026 VerkCoding.

### Additional permission for the WebView2 loader

The Stage's window starts Microsoft Edge WebView2 through Microsoft's loader, a binary without source. MixDome's licence therefore carries this additional permission:

> Additional permission under GNU AGPL version 3 section 7
>
> If you modify this Program, or any covered work, by linking or combining it with Microsoft's WebView2 loader (WebView2Loader.dll, or a modified version of it, also where it is carried inside the Program as data and loaded from memory), containing parts covered by the terms of the Microsoft WebView2Loader.dll redistributable file license, the licensors of this Program grant you additional permission to convey the resulting work.
