# MixDome

English | [Tiếng Việt](README.vi.md)

MixDome shows the stage of your mix in 3D while it plays: where each part sits from left to right, how high it sits in frequency, its level in the mix, and how wide it is. It also says how sure it is of these numbers, and draws a part in full only when it is sure.

[![The Stage's window while a song plays: the stage in 3D, the trumpet selected, then the Top and Front views](docs/images/stage-en.webp)](docs/images/stage-en.mp4)

*Twenty seconds of a song in REAPER, without sound ([as a video](docs/images/stage-en.mp4)). Every track and return has a Node, and one more sits last on the master, so the stage shows the parts as heard. The dynamics on the song's buses are bypassed here, because the Stage [cannot follow them yet](#known-limits).*

It is two VST3 plug-ins in one file:

- **MixDome Node** goes last on each track you want on the stage. It measures the track and passes its audio through unchanged.
- **MixDome Stage** goes on the master track, before any processing there. It measures the mix, reads every Node and draws the stage in its window.

MixDome never changes your audio, your mix or your project. It runs only on your computer, sends nothing over the network and needs no account. It is free and open source software under the AGPL-3.0.

Version 0.0.2.5 is a beta for Windows. It changes only the window of 0.0.2: Vietnamese beside English, two more themes, and a layout in which nothing moves as the figures change. It was tested in REAPER, and version 0.0.1 also in Cubase and Fender Studio Pro (see [Hosts](#hosts)). Other DAWs that load VST3 plug-ins should work, and reports of how they do are welcome.

VST and Cubase are trademarks of Steinberg Media Technologies GmbH. REAPER is a trademark of Cockos Incorporated. Other product names are trademarks of their owners. MixDome is not made by any of these companies.

## Contents

- [What you need](#what-you-need)
- [Install](#install)
- [Your first session](#your-first-session)
- [Where to put the plug-ins](#where-to-put-the-plug-ins)
- [Reading the stage](#reading-the-stage)
- [Sure and faint parts](#sure-and-faint-parts)
- [The top bar](#the-top-bar)
- [A part's details](#a-parts-details)
- [The list](#the-list)
- [The master's processing](#the-masters-processing)
- [Hearing and Signal](#hearing-and-signal)
- [Buses and returns](#buses-and-returns)
- [The window](#the-window)
- [When something looks wrong](#when-something-looks-wrong)
- [One Stage per session](#one-stage-per-session)
- [Hosts](#hosts)
- [What it costs](#what-it-costs)
- [Privacy](#privacy)
- [Uninstall](#uninstall)
- [Known limits](#known-limits)
- [Help and feedback](#help-and-feedback)
- [Licence](#licence)

## What you need

- 64-bit Windows. Tested on Windows 11; Windows 10 has not been tried.
- A DAW that loads VST3 plug-ins.
- Microsoft Edge WebView2 for the Stage's window. Windows 11 already has it. If the window says that WebView2 could not be started, install Microsoft's "WebView2 Runtime" (the Evergreen version, from Microsoft's WebView2 page) and open the window again. The Nodes and the Stage keep measuring without it; only the window needs it.

## Install

With the installer: close your DAW, then run `MixDome-0.0.2.5-setup.exe`. It needs administrator rights and puts `MixDome.vst3` in `C:\Program Files\Common Files\VST3`, the folder every DAW scans. The DAW must be closed because Windows does not let a program replace a plug-in that another program has loaded.

This beta is not signed, so Windows may show "Windows protected your PC" when you run the installer. If you downloaded it from MixDome's GitHub page, choose *More info*, then *Run anyway*.

From the zip: copy the folder `MixDome.vst3` from the zip into `C:\Program Files\Common Files\VST3`. Windows asks for administrator rights.

Then let your DAW find the plug-ins:

- REAPER: *Options > Preferences > Plug-ins > VST*, then *Re-scan*.
- Cubase and Studio Pro look for new plug-ins each time they start.

Both plug-ins are listed under VerkCoding, among the analyzers.

## Your first session

1. Put MixDome Node on every track you want on the stage, last in the track's effects. On a track with more than two channels it measures the first two.
2. Put a Node last on each effect return as well, such as a reverb or a delay. Once it shows in the window, click it and choose *Return* (see [Buses and returns](#buses-and-returns)).
3. Put MixDome Stage on the master track (in some DAWs called the output channel or Main), first in its effects, before any processing there. If your tracks go through a bus or folder with its own processing before the master, such as a premaster bus with a compressor or a limiter, put the Stage first on that bus instead.
4. If the master has processing after the Stage, such as a compressor, a limiter, tape or a mastering chain, put one more MixDome Node last on the master, after everything, and set it to *After master* (see [The master's processing](#the-masters-processing)). The stage then shows the parts as you hear them.
5. Open the Stage's window and play.

Each part appears as soon as it is heard. For the first second it is drawn as it sounds on its own track, marked "own". For the next few seconds it is drawn faint and marked "measuring", until MixDome is sure of its numbers. After that it is drawn in full, unless something makes its numbers less sure, and its details then say what.

## Where to put the plug-ins

MixDome works out where each part sits by comparing the parts with the mix. It reads no routing from the DAW, so it works the same way in every host, and it needs to hear every source of sound in the mix.

| In your session | Put there |
|---|---|
| Each track that plays | A Node, last in the track's effects |
| Each effect return (reverb, delay) | A Node, last on the return, marked *Return* |
| A bus or group you want to see as well | A Node, last on the bus, marked *Bus*. The tracks in it keep their own Nodes. |
| The master | The Stage, first in its effects |
| A premaster bus with its own processing | The Stage, first on that bus instead of on the master |
| A compressor, limiter, tape or mastering chain on the master | One more Node, last on the master after everything, set to *After master* |

On a track, the Node hears everything the track's effects do, compressors included, so put it after all of them.

Between the Nodes and the Stage, MixDome follows faders and pans, width controls, polarity flips, mid/side processing, wideners, EQs and the buses the parts go through. Meters after the Stage do no harm.

It cannot follow processing between the Nodes and the Stage that changes level over time: a compressor, limiter, saturation or tape. When the Stage finds such processing, it draws the parts faint, as less sure, and the top bar says "After processing the Stage cannot follow". On the master, keep the Stage before that processing and add an After master Node. A compressor on a bus after its tracks' Nodes cannot be followed yet, and the parts that go through it are drawn faint.

## Reading the stage

| What you see | What it means |
|---|---|
| Left or right | Where you hear the part. The speakers stand at 30° on each side. |
| Low or high | Where you hear the part in frequency, from 20 Hz at the floor to 20 kHz at the top (see [Hearing and Signal](#hearing-and-signal)). The scale is on the back wall. Your ears and the speakers' tweeters are at 3 kHz, where hearing is most sensitive, so a part drawn above your ears is heard above 3 kHz. |
| Near and big, or far and small | The part's level in the mix, against the whole mix. The rings on the floor mark 0, -10, -20 and -30 dB. Quieter parts are also drawn fainter. This is level, not distance: a quiet part is drawn far back whatever it sounds like. |
| Stretched sideways | A wide part: its left and right have little in common. A mono part is round. |
| An outline | A bus or a return. |
| Faint, its label in italic | Still being measured, or less sure. Its label and its details say which (see [Sure and faint parts](#sure-and-faint-parts)). |
| A mark on the floor | Where the part stands, with a line up to it, so that left, right and level can be read from any angle. |
| A thin upright bar | In Hearing, on the part selected or under the mouse: from where a quarter of its loudness lies to where three quarters do. |

The *Key* in the corner of the window sums this up.

Each part is drawn where the mix puts it: after its fader, pan and width, the buses it goes through and effects on its way such as an EQ or a widener. Until MixDome has heard about a second of a part, it draws the part as it sounds on its own track, before its fader and pan, and marks it "own". A part that falls silent moves back and fades away.

## Sure and faint parts

MixDome would rather draw a right part faint than a wrong one in full. A part is drawn in full only when all of these hold:

- MixDome has had the part for at least 4 seconds, and its level in the mix has held within 0.5 dB over the last 2 seconds;
- its confidence is 95 % or more (see [A part's details](#a-parts-details));
- the Nodes explain 95 % or more of the mix where it sounds;
- nothing after the Nodes moves the levels in a way the Stage cannot follow, and not much of the mix comes from no Node;
- most of its sound lies where the rest of the mix is not far louder.

Otherwise it is drawn faint and marked:

- *measuring*: MixDome is still settling on it. This takes about 4 seconds after a part begins and after the Stage starts or is moved, and about 2 seconds after its level moves, as in a fader ride.
- *less sure*: something makes its numbers less certain. Its details give the reason, one line each:
  - processing after the Nodes moves the parts' levels in a way the Stage cannot follow, such as a compressor, limiter or tape after them (a reverb or delay return without a Node can look the same);
  - much of the mix comes from no Node, and MixDome may take some of it for this part;
  - another part sounds nearly the same, such as a double or a second microphone on the same instrument;
  - the Nodes explain under 95 % of the mix where it sounds: sound from no Node there, or a part MixDome has not fitted yet, as with two parts of nearly the same sound that begin together;
  - much of it lies where the rest of the mix is far louder, so its level there cannot be read well.
- *own*: not worked out from the mix yet, so drawn as it sounds on its own track.

A faint part's numbers are still in its details, marked "measuring" or "less sure": read them as a hint, not a measurement. Because MixDome errs on the side of faint, a reverb on a return without a Node, or several parts whose levels move together, can make parts faint whose numbers are right.

A part's details may also carry these marks:

- *silent*: nothing is heard from it now. It moves back and fades away.
- *anti-phase*: its left and right are out of phase. It is heard wider than the speakers, and the two cancel in mono.
- *own clock*: its host's play position does not follow the audio (a play rate other than normal), so it is left out of lining up with the mix.

## The top bar

From left to right, the top bar shows the status, the point the stage is measured at and how much of the mix the Nodes explain, then the buttons. Each has a place of its own, whose width depends only on the window's width, so nothing in the bar moves while the music plays.

The status counts the parts, for example "10 parts heard, 2 measuring, 1 not drawn": the parts heard now, how many of them are still being measured, and how many are not drawn because they lie more than *Hide under* below the loudest part (see [The window](#the-window)). It may also say:

- "Waiting for the Stage…": no MixDome Stage is running in this DAW session. This happens, for example, when the window belongs to a second Stage and the first one was removed.
- "No Node yet", or "Nothing heard now".
- "The host is rendering": while your DAW renders, the stage is empty. It comes back when the DAW plays again.

The point names where the stage's numbers are measured:

| The top bar says | Meaning |
|---|---|
| As heard, after the master's processing | An After master Node is in use. Its tooltip says how much of the sound the processing adds that is not the parts, such as saturation and noise. |
| Before the master's processing | There is no After master Node. The stage is right for the mix before the master's processing, which may sound different. |
| After processing the Stage cannot follow | The Stage found a compressor, limiter or tape after the Nodes. The parts are drawn faint. If it is on the master, put the Stage before it and add an After master Node. A reverb or delay return without a Node can look the same: put a Node last on each return and mark it Return. |

The figure, for example "97 % explained by the Nodes", is how much of the mix's power the parts with a Node explain. The rest is sound from no Node: a track or return without one, noise, or an effect that changes over time, like a modulated reverb or a doubler. It is close to 100 % when every track and return that plays has a Node. It turns from green to amber under 85 % and to red under 60 %. While most parts heard are still being measured, it reads "measuring", since it reads low by itself then. It also reads low for a while after parts begin, until MixDome has fitted them.

A line under the top bar gives the mix's own numbers, for example "Mix: centred, 64 % wide, heard centre 1.20 kHz", or "Mix as heard" with an After master Node. While the DAW renders, it says that the stage comes back when the DAW plays again. While the DAW plays faster or slower than normal, it says "The host plays at another rate": the mix cannot be lined up with the tracks, so every part is shown as it sounds on its own track.

A notice takes the same line, marked "!", with its first sentence:

- Processing after the Nodes moves the levels in a way the Stage cannot follow: what it may be, and what to do.
- Much of the mix comes from no Node.
- "The Nodes explain only 52 % of the mix": the figure has stayed under 60 % for 6 seconds while the parts were settled.

*More* opens the whole notice under the line, and *Hide* closes the notice until its cause comes back.

In a narrow window, such as the plug-in's window as it opens, the point reads "As heard", "Before processing" or "Processing not followed", the figure reads "94 % explained", the status gives only the parts heard, and Settings, List and About show their icons. Narrower than 760 pixels, the status, the point and the figure take a second row. Each tooltip gives the whole.

## A part's details

The panel on the right has three areas, one under the other, each of its own height: the selected part's name, colour and role; the numbers of the part under the mouse, or of the selected part; and [the list](#the-list). Nothing in one area moves another.

Point at a part, on the stage or in the list, or click it, to see its numbers. They are always in the same places:

| Figure | What it gives |
|---|---|
| Heard at | Left or right, in degrees from the centre. |
| Width | 0 % for a point, 100 % from speaker to speaker. |
| Level | The part against the whole mix, in dB. |
| Heard centre | Where the ear hears it: the height in Hearing. |
| Spectral centre | Where its power lies: the height in Signal. |
| Loudness | In sones: 2 sones sound twice as loud as 1. |
| Heard out | How far its level stands over where the average listener stops picking it out of the mix (see [Hearing and Signal](#hearing-and-signal)). |
| Confidence | How far its numbers stand on the mix itself. It is lower when little of the part's sound reaches the mix, or when another part sounds nearly the same: there MixDome leans on what a mix usually is (a fader, a pan and the same chain for every part) more than on the sound. |
| Explained | How much of the mix the Nodes explain where this part sounds. |

A figure MixDome does not have reads "-". Values it is not sure of are set in italic, and a mark beside the name says why: "measuring", "less sure" or "own", or "last heard" for a part that has fallen silent.

Under the figures comes the part's loudness in each octave band, with what covers it (see [Hearing and Signal](#hearing-and-signal)). Below that, in a box that scrolls:

- the reasons of [Sure and faint parts](#sure-and-faint-parts);
- whether it is heard out, and the parts that cover it most;
- *Shares its sound with* another part, when the two sound nearly the same in the mix, such as a double, a copy or two microphones on one instrument. Their level together is sure; how it splits between them is less so;
- where the middle half of its loudness lies;
- where its numbers are measured: in the mix after its fader, pan and width, the buses it goes through and the effects on its way, and after the master's processing when an After master Node is in use.

At the top of the panel, for the selected part, you can:

- type its name (left empty, it takes the track's name as the DAW gives it);
- pick its colour with the round button, or *track* for the track's colour;
- set what it is: *Part*, *Bus*, *Return* or *After master*;
- *Hide* it: it leaves the stage and waits in the list under "Hidden by you", where *Show* puts it back.

While no part is selected these controls stay where they are, greyed out. With the list closed, the name, colour, role and numbers show in a box of fixed size at the bottom left of the window while a part is selected or under the mouse.

## The list

The panel on the right lists every part with its numbers. *Order*, at the top of the list, chooses how:

- *Track* (the default): in the DAW's track order, so a row never moves. A part that falls silent, is not heard yet or lies more than *Hide under* below the loudest part keeps its row, dimmed, with the reason in its tooltip.
- *Nearest*: by level in the mix, as on the stage. Parts not drawn, silent parts and parts not heard yet follow under their own headings. The order changes at most once a second, and holds still while the mouse is over the list, so a click lands on the row it was aimed at.

| Column | Meaning |
|---|---|
| # | With *Track*, the track's number, where the DAW gives one. With *Nearest*, the part's place by level. |
| Part | Its name, in its colour on the stage. |
| L/R | How far towards a speaker. 100 % is at the speaker; more is beyond it. |
| Level | Its level in the mix, in dB. The bar runs from -40 dB to 0 dB. |
| Centre | The heard centre in Hearing, the spectral centre in Signal. |
| Width | 0 % for a point, 100 % from speaker to speaker. |

The first row is the whole mix, for comparison: the parts' levels are against it. In either order, buses and returns, the After master Node and parts hidden by you follow under their own headings. The columns keep their widths whatever the numbers.

Double-click a name to rename the part.

## The master's processing

The Stage, first on the master, hears the mix before the master's processing. A compressor, limiter, saturation, tape or mastering chain there changes the balance of the parts: in one mixed song, about half of the parts' levels per octave moved by more than 1 dB through its mastering chain.

To see the parts as you hear them after that processing:

1. Keep the Stage first on the master, or first on the premaster bus.
2. Put one more MixDome Node last on the master, after everything, even after the limiter.
3. In the Stage's window, click that Node and choose *After master*. When MixDome finds a Node that holds the whole mix, it asks you itself, with the buttons *After master*, *Bus* and *It is a part*. Until you answer, that Node is kept out of the analysis.

Every part's place, width, level and Hearing are then as heard after the master's processing, and the top bar says "As heard, after the master's processing". The After master Node is not drawn as a part. The list shows it under its own heading, with how much the processing changes the level. Only one Node is used as After master; a second one set so says which one is in use.

Because the processing delays the sound, the stage then shows a moment late: in REAPER, after a mastering chain with about 0.16 seconds of latency, about a third of a second.

If you move the Stage after such processing while the song plays, parts turn faint within a second or so. If you then move it back, parts can stay faint for about 40 seconds of playing, and the top bar names the processing meanwhile.

## Hearing and Signal

The two buttons in the top bar choose what the height means:

- *Hearing* (the default) puts a part where your ear finds its loudness: the centre of its loudness at its level in the mix, after the ear's sensitivity to each frequency at your listening level. A kick is heard near 1 kHz, from its click, although most of its power is in its thump.
- *Signal* puts a part where its power lies: its spectral centre. The same kick sits near 40 Hz.

The list's Centre column follows the choice, and a part's details give both. In Hearing, the selected part or the one under the mouse also gets a thin bar from where a quarter of its loudness lies to where three quarters do.

Hearing assumes you listen on speakers in front of you at the level set in *Settings > Listening*. With an After master Node it hears each part as it comes out of the master's processing; without one, at its level at the Stage, before that processing, and a part's details say which. It uses a standard loudness model (Moore and Glasberg's, behind ISO 532-2). The height is each part's loudness as if nothing else played: in a full mix the model would hear almost every part as covered by the rest, which is not what listeners report.

What covers a part is shown in its details instead, for the part you select or point at:

- Under each octave band, how far the part stands above (+) or under (-) the threshold that the rest of the mix sets there. The band is drawn in the part's colour when it is 3 dB or more over, paler within 3 dB of the threshold, and grey when it is under.
- *Heard out*: how far the part's level is above (+) or under (-) where the average listener stops picking it out of the mix. This comes from a published listening test with 656 listeners (Hake and others, 2023). At 0 dB the average listener only just picks it out. People differ from the average by several dB either way, and a part under 0 dB can still be heard as part of the sound of the mix.
- *Covered most by*: the parts that cover it most, with their shares. What goes with the part in the mix (its other microphones, its doubles, the buses it goes through) is heard with it and never counts as covering it. A part that is partly the same sound, such as another microphone of the same instrument or one that its bleed reaches, is marked "(partly the same sound)", and only the rest of its sound counts.

These values take about a second of the part's sound to work out, and they follow the music: a part that plays in bursts is judged at its bursts.

## Buses and returns

### Buses

If you put a Node on a bus or a group track, mark it as a bus: click the part, then *Bus*. A bus is left out of the analysis and drawn as an outline, as it sounds on its own track; the parts that go through it keep their own places. If you leave it as an ordinary part, the parts that go through that bus read far too quiet.

When MixDome finds a part that other parts explain, it asks whether the part is a bus ("This looks like a bus"), with the buttons *Mark as bus* and *It is a part*. Until you answer, that part is kept out of the analysis. *It is a part* tells MixDome not to ask about it again.

### Returns

Put a Node last on each effect return, such as a reverb or a delay, and mark it as a return: click the part, then *Return*. MixDome counts a return as a sound of its own, since a reverb's output is not just its sends turned up, so the return's sound is explained and does not make the parts less sure. Marked as a return, it is drawn as an outline and listed with the buses.

A return without a Node is sound from no Node: the figure in the top bar reads lower, and parts can be drawn faint. The Stage may even take the reverb for processing it cannot follow. On a mixed song with a plate, a room and a delay return, a Node on each brought the share of the mix the Nodes explain to 99.7 % or more.

## The window

- *3D*, *Top* and *Front* change the view. Drag on the stage to turn it, and use the mouse wheel to move closer or further away.
- *Signal* and *Hearing* choose what the height means (see [Hearing and Signal](#hearing-and-signal)).
- *Settings* holds five choices:
  - *Response* sets how fast the parts follow the music. Normal places each part by its last half second (left or right, and width) and its last second (height and level). Fast uses half those times, Slow twice.
  - *Listening*: how loud you listen, for Hearing. *Normal* means pink noise at -20 dBFS in one channel plays at 83 dB SPL from its speaker (a common studio calibration); *Quiet* is 10 dB under that and *Loud* 10 dB over.
  - *Hide under*: parts more than this many dB under the loudest part are not drawn, so noise floors and bleed do not clutter the stage. It goes from 20 to 60 dB; the default is 40 dB.
  - *Theme*: *Dark* (the default), *Light*, *Pure black*, *Pure white*, or *Windows*, which follows the dark or light setting Windows has for apps. Pure black and Pure white set the same accents and part colours as Dark and Light on a black or a white ground.
  - *Language*: *English*, *Tiếng Việt* (Vietnamese), or *Windows* (the default), which follows Windows' display language. In Vietnamese, numbers take a decimal comma, as in 1,38 kHz.
- *List* shows or hides the panel on the right (see [A part's details](#a-parts-details) and [The list](#the-list)).
- *About* gives a short version of this page. *Show analysis details*, at its end, adds a line under the top bar with the analysis's own numbers, for reports.

The four themes, at the same moment of the same song:

| Dark | Light |
|---|---|
| ![The Stage's window in the Dark theme](docs/images/stage-dark-en.png) | ![The Stage's window in the Light theme](docs/images/stage-light-en.png) |
| **Pure black** | **Pure white** |
| ![The Stage's window in the Pure black theme](docs/images/stage-black-en.png) | ![The Stage's window in the Pure white theme](docs/images/stage-white-en.png) |

Click a part, on the stage or in the list, to see its numbers, to give it your own name or colour, to mark it as a part, a bus, a return or *After master*, or to hide it. You can also double-click a name in the list to rename it.

Each part starts with its track's name and colour as the DAW gives them. What you set yourself is saved with the project, in that part's MixDome Node, and comes back when you open the project again. The DAW's undo does not undo these settings. *Settings*, the panel, the list's order and the key are kept for you on this computer, not with the project.

## When something looks wrong

| What you see | What to try |
|---|---|
| Every part is faint, and the top bar says "After processing the Stage cannot follow" | Something between the Nodes and the Stage changes level over time. If the Stage sits after a compressor, limiter or tape on the master, move it first on the master and add an After master Node. A reverb or delay return without a Node looks the same: put a Node last on each return and mark it Return. A compressor on a bus after its tracks' Nodes cannot be followed yet. |
| The figure stays low, or "The Nodes explain only ... % of the mix" | Some sound comes from no Node: a track or return without one, noise, or a modulated effect. Put a Node last on each track and return that plays. Just after the Stage starts, give it time: two parts of nearly the same sound that begin together can take 20 seconds or more. |
| Parts that go through a bus read far too quiet | The Node on the bus is not marked as a bus. Click it and choose *Bus*. |
| A part asks "This looks like a bus" or "This holds the whole mix" | Answer it. Until you do, it is kept out of the analysis. |
| Two parts are faint and one says "Shares its sound with" the other | They sound nearly the same, such as a double. Their level together is right; the split between them is less sure. |
| A part is missing from the stage | Look in the list: it may be more than *Hide under* below the loudest part (raise the setting), silent, not heard yet, or hidden by you. |
| Every part is marked "own" | The DAW plays at a rate other than normal, or MixDome has not heard a second of the parts yet. |
| The window says "Waiting for the Stage…" | No MixDome Stage is running in this session. Put one on the master. |
| The window says that WebView2 could not be started | Install Microsoft's WebView2 Runtime (see [What you need](#what-you-need)). |
| In Cubase, a bypassed Node stays on the stage | Cubase still calls a bypassed plug-in. Deactivate the Node instead (see [Hosts](#hosts)). |

## One Stage per session

A DAW session has one stage. A second MixDome Stage, for example in a second project tab, passes its audio through and shows the first Stage's stage. A session can hold up to 512 Nodes.

## Hosts

Versions 0.0.2 and 0.0.2.5 were tested in REAPER 7.86 on Windows 11. Version 0.0.1 was tested in REAPER 7.85 and 7.86, Cubase LE 15 and Fender Studio Pro 8; the plug-ins meet the host in 0.0.2 as they did in 0.0.1, and the notes below come from those tests.

| Host | Version | Notes |
|---|---|---|
| REAPER | 7.85 and 7.86 | A bypassed plug-in is not called at all. A bypassed Node's part falls silent, and a bypassed Stage stops the stage. |
| Cubase | LE 15 | A bypassed plug-in is still called, so a bypassed Node keeps measuring and stays on the stage. To take it off, deactivate it (Alt-click its bypass button). A track's mute acts after its effects, so the Node on a muted track still hears the track while the mix does not; MixDome then finds no trace of that part in the mix and gives it no level. |
| Fender Studio Pro | 8 | A bypassed plug-in is not called, as in REAPER. When it opens a song, Studio Pro sometimes loads every plug-in twice and then uses the second set. MixDome follows the set in use, so each part keeps its identity and settings. When you close such a song, Studio Pro may ask twice whether to save it. |

## What it costs

- A Node uses about 0.04 % of one processor core at 48 kHz (0.08 % at 96 kHz), and almost nothing while there is no Stage in the session.
- The Stage's analysis runs on its own thread, never on the audio thread, and below normal priority, so that on a busy computer the picture slows, never the sound. It uses about 4.4 % of one core with 64 parts, 10.5 % with 128 and 30 % with 256; about 0.4 % more with an After master Node at 64 parts (0.7 % at 128); and about 0.3 % more while you select or point at a part (measured on an AMD Ryzen 7 5700X3D). It holds about 16 MB of memory with 64 parts, 40 MB with 128 and 117 MB with 256, and next to nothing runs while the DAW is stopped.
- Each DAW session reserves 65.3 MB of memory for the link between the Nodes and the Stage. Windows only commits memory for the Nodes in use, about 127 KB each. While the Stage's window is open it runs in Microsoft Edge WebView2's own processes; nothing runs for it while it is closed.

## Privacy

MixDome sends nothing anywhere, and the Stage's page loads nothing from outside the plug-in. It writes nothing to disk except what your DAW saves with your project and the window's own data in `%LOCALAPPDATA%\MixDome`.

## Uninstall

Open Windows *Settings > Apps > Installed apps*, find MixDome and choose *Uninstall*. The uninstaller asks whether to remove the window's data in `%LOCALAPPDATA%\MixDome` as well. It can only see the data of the account it runs as: if Windows asked for another account's password to run it, your own data stays, and you can delete that folder yourself.

If you copied the plug-in from the zip, delete `MixDome.vst3` from `C:\Program Files\Common Files\VST3`.

Projects saved with MixDome still open without it. The DAW reports the plug-ins as missing, and the audio is unchanged.

## Known limits

- MixDome never controls the mix: it has no control over faders, pans or anything else.
- Level is not distance. What makes a part sound near or far, such as its reverb or its attacks, is not measured.
- Stereo only: surround is not drawn.
- Windows and VST3 only for now: no macOS, AU, AAX or CLAP.
- Two Nodes that carry nearly the same signal, such as a doubled take or two microphones on one source, share their total level correctly but not the split between them.
- Two parts of nearly the same sound that begin together, such as two piano parts in an intro, can take 20 seconds or more to be worked out after the Stage starts. Meanwhile the figure in the top bar reads low and the parts are drawn faint.
- Processing after the Nodes that changes level over time cannot be followed: the parts are drawn faint, as less sure. On the master, keep the Stage before it and add an After master Node. A compressor on a bus after its tracks' Nodes cannot be followed yet.
- A reverb or delay return without a Node can be taken for processing the Stage cannot follow. Either way the parts are drawn faint; a Node on each return, marked Return, avoids it.
- With an After master Node the stage shows a moment late, by the master processing's delay (about a third of a second in REAPER after a mastering chain).
- After the Stage has been moved after processing and back, parts stay faint for about 40 seconds of playing.
- With 256 parts, a fader ride in the first half minute after the Stage starts can take about 13 seconds to follow.
- Without an After master Node, Hearing works on the level at the Stage, before the master's processing. If a limiter there adds level, set *Listening* to match what you actually hear, or add the After master Node.
- Hearing assumes speakers in front of you and normal hearing. It does not model the help that panning gives in hearing a part out, or how familiar the music is to you.
- The heard-out margin comes from a test with lead vocals, guitar, bass and piano. For drums and effects it is the same model, not a tested figure.

## Help and feedback

Open an issue on [MixDome's GitHub page](https://github.com/VerkCoding/MixDome/issues). Please include your DAW and its version, your Windows version, and what you did and saw. A screenshot of the window helps, with *About > Show analysis details* on if the numbers look wrong.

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

To build MixDome yourself or to help with it, see [CONTRIBUTING.md](CONTRIBUTING.md). How it works is in [DESIGN.md](DESIGN.md), and what comes next in [ROADMAP.md](ROADMAP.md).
