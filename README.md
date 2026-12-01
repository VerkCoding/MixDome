# MixDome

MixDome shows the stage of your mix in 3D while it plays: where each part sits from left to right, how high it sits in frequency, its level in the mix, and how wide it is.

It is two VST3 plug-ins in one file:

- **MixDome Node** goes last on each track you want on the stage. It measures the track and passes its audio through unchanged.
- **MixDome Stage** goes on the master track, before any processing there. It measures the mix, reads every Node and draws the stage in its window.

MixDome never changes your audio, your mix or your project. It runs only on your computer, sends nothing over the network and needs no account. It is free and open source software under the AGPL-3.0.

Version 0.0.2 is a beta for Windows. It has been tested in REAPER, Cubase and Fender Studio Pro (see [Hosts](#hosts)). Other DAWs that load VST3 plug-ins should work, and reports of how they do are welcome.

VST and Cubase are trademarks of Steinberg Media Technologies GmbH. REAPER is a trademark of Cockos Incorporated. Other product names are trademarks of their owners. MixDome is not made by any of these companies.

## What you need

- 64-bit Windows. Tested on Windows 11; Windows 10 has not been tried.
- A DAW that loads VST3 plug-ins.
- Microsoft Edge WebView2 for the Stage's window. Windows 11 already has it. If the window says that WebView2 could not be started, install Microsoft's "WebView2 Runtime" (the Evergreen version, from Microsoft's WebView2 page) and open the window again. The Nodes and the Stage keep measuring without it; only the window needs it.

## Install

With the installer: close your DAW, then run `MixDome-0.0.2-setup.exe`. It needs administrator rights and puts `MixDome.vst3` in `C:\Program Files\Common Files\VST3`, the folder every DAW scans. The DAW must be closed because Windows does not let a program replace a plug-in that another program has loaded.

This beta is not signed, so Windows may show "Windows protected your PC" when you run the installer. If you downloaded it from MixDome's GitHub page, choose *More info*, then *Run anyway*.

From the zip: copy the folder `MixDome.vst3` from the zip into `C:\Program Files\Common Files\VST3`. Windows asks for administrator rights.

Then let your DAW find the plug-ins:

- REAPER: *Options > Preferences > Plug-ins > VST*, then *Re-scan*.
- Cubase and Studio Pro look for new plug-ins each time they start.

Both plug-ins are listed under VerkCoding, among the analyzers.

## Your first session

1. Put MixDome Node on every track you want on the stage, last in the track's effects. On a track with more than two channels it measures the first two.
2. Put MixDome Stage on the master track (in some DAWs called the output channel or Main), first in its effects, before any processing there. If your tracks go through a bus or folder with its own processing before the master, such as a premaster bus with a compressor or a limiter, put the Stage first on that bus instead.
3. Open the Stage's window and play.

MixDome works out where each part sits by comparing the parts with the mix. Compressors, limiters, saturation and tape effects between the Nodes' tracks and the Stage break that comparison, and the stage then shows wrong positions and levels. Meters after the Stage do no harm. Effects on the tracks before their Nodes, and on buses between the Nodes and the Stage, are fine in most cases.

The top bar of the window shows how much of the mix the parts explain, for example "97 % explained". It is close to 100 % when every track that plays has a Node and the Stage comes before any processing on the master. If it stays under 60 %, the window says so and suggests where the Stage should go.

## Reading the stage

| What you see | What it means |
|---|---|
| Left or right | Where you hear the part. The speakers stand at 30° on each side. |
| Low or high | Where you hear the part in frequency, from 20 Hz at the floor to 20 kHz at the top (see [Hearing and Signal](#hearing-and-signal)). The scale is on the back wall. Your ears and the speakers' tweeters are at 3 kHz, where hearing is most sensitive, so a part drawn above your ears is heard above 3 kHz. |
| Near and big, or far and small | The part's level in the mix, against the whole mix. The rings on the floor mark 0, -10, -20 and -30 dB. Quieter parts are also drawn fainter. This is level, not distance: a quiet part is drawn far back whatever it sounds like. |
| Stretched sideways | A wide part: its left and right have little in common. A mono part is round. |
| An outline | A bus or a return. |
| A mark on the floor | Where the part stands, with a line up to it, so that left, right and level can be read from any angle. |

The *Key* in the corner of the window sums this up.

Each part is drawn where the mix puts it: after its fader, pan and width and the buses it goes through. MixDome works this out from the mix itself and reads no routing from the DAW, so it works the same way in every host. Until it has heard about a second of a part, it draws the part as it sounds on its own track, before its fader and pan, and marks it "own". A part that falls silent moves back and fades away.

## Hearing and Signal

The two buttons in the top bar choose what the height means:

- *Hearing* (the default) puts a part where your ear finds its loudness: the centre of its loudness at its level in the mix, after the ear's sensitivity to each frequency at your listening level. A kick is heard near 1 kHz, from its click, although most of its power is in its thump.
- *Signal* puts a part where its power lies: its spectral centre. The same kick sits near 40 Hz.

The list's Centre column follows the choice, and a part's details give both. In Hearing, the selected part or the one under the mouse also gets a thin bar from where a quarter of its loudness lies to where three quarters do.

Hearing assumes you listen on speakers in front of you at the level set in *Settings > Listening*. It uses a standard loudness model (Moore and Glasberg's, behind ISO 532-2). The height is each part's loudness as if nothing else played: in a full mix the model would hear almost every part as covered by the rest, which is not what listeners report.

What covers a part is shown in its details instead, for the part you select or point at:

- Under each octave band, how far the part stands above (+) or under (-) the threshold that the rest of the mix sets there. The band is drawn in the part's colour when it is 3 dB or more over, paler within 3 dB of the threshold, and grey when it is under.
- *Heard out*: how far the part's level is above (+) or under (-) where the average listener stops picking it out of the mix. This comes from a published listening test with 656 listeners (Hake and others, 2023). At 0 dB the average listener only just picks it out. People differ from the average by several dB either way, and a part under 0 dB can still be heard as part of the sound of the mix.
- *Covered most by*: the parts that cover it most, with their shares. What goes with the part in the mix (its other microphones, its doubles, the buses it goes through) is heard with it and never counts as covering it. A part that is partly the same sound, such as another microphone of the same instrument or one that its bleed reaches, is marked "(partly the same sound)", and only the rest of its sound counts.

These values take about a second of the part's sound to work out, and they follow the music: a part that plays in bursts is judged at its bursts.

## Buses and returns

If you put a Node on a bus or a group track, mark it as a bus: click the part, then *Bus*. If you leave it as an ordinary part, the parts that go through that bus read far too quiet.

When MixDome finds a part that other parts explain, it asks whether the part is a bus, with the buttons *Mark as bus* and *It is a part*. It changes nothing until you answer.

A Node on an effect's return can be marked as a return.

## The window

- *3D*, *Top* and *Front* change the view. Drag on the stage to turn it, and use the mouse wheel to move closer or further away.
- *Signal* and *Hearing* choose what the height means (see [Hearing and Signal](#hearing-and-signal)).
- *Settings* holds four choices:
  - *Response* sets how fast the parts follow the music. Normal places each part by its last half second (left or right, and width) and its last second (height and level). Fast uses half those times, Slow twice.
  - *Listening*: how loud you listen, for Hearing. *Normal* means pink noise at -20 dBFS in one channel plays at 83 dB SPL from its speaker (a common studio calibration); *Quiet* is 10 dB under that and *Loud* 10 dB over.
  - *Hide under*: parts more than this many dB under the loudest part are not drawn, so noise floors and bleed do not clutter the stage. The default is 40 dB.
  - *Theme*: *Dark* (the default), *Light*, or *Windows*, which follows the dark or light setting Windows has for apps.
- *List* shows or hides the panel on the right. At its top are the details of the part under the mouse, or else of the selected part. Below them, every part is listed with its numbers, nearest first. The list holds still while the mouse is over it, and its order changes at most once a second.
- *About* gives a short version of this page.

Click a part, on the stage or in the list, to see its numbers, to give it your own name or colour, to mark it as a part, a bus or a return, or to hide it. You can also double-click a name in the list to rename it.

Each part starts with its track's name and colour as the DAW gives them. What you set yourself is saved with the project, in that part's MixDome Node, and comes back when you open the project again. The DAW's undo does not undo these settings. *Settings*, the panel and the key are kept for you on this computer, not with the project.

The top bar of the window may say:

- "Waiting for the Stage…": no MixDome Stage is running in this DAW session. This happens, for example, when the window belongs to a second Stage and the first one was removed.
- "The host is rendering": while your DAW renders, the stage is empty. It comes back when the DAW plays again.
- "The host plays at another rate": while the DAW plays faster or slower than normal, the mix cannot be lined up with the tracks, so every part is shown as it sounds on its own track.

## One Stage per session

A DAW session has one stage. A second MixDome Stage, for example in a second project tab, passes its audio through and shows the first Stage's stage. A session can hold up to 512 Nodes.

## Hosts

Tested for this beta:

| Host | Version | Notes |
|---|---|---|
| REAPER | 7.85 and 7.86 | A bypassed plug-in is not called at all. A bypassed Node's part falls silent, and a bypassed Stage stops the stage. |
| Cubase | LE 15 | A bypassed plug-in is still called, so a bypassed Node keeps measuring and stays on the stage. To take it off, deactivate it (Alt-click its bypass button). A track's mute acts after its effects, so the Node on a muted track still hears the track while the mix does not; MixDome then finds no trace of that part in the mix and gives it no level. |
| Fender Studio Pro | 8 | A bypassed plug-in is not called, as in REAPER. When it opens a song, Studio Pro sometimes loads every plug-in twice and then uses the second set. MixDome follows the set in use, so each part keeps its identity and settings. When you close such a song, Studio Pro may ask twice whether to save it. |

## What it costs

- A Node uses about 0.04 % of one processor core at 48 kHz (0.08 % at 96 kHz), and almost nothing while there is no Stage in the session.
- The Stage's analysis runs on its own thread, never on the audio thread. It uses about 1.4 % of one core with 64 parts, 4 % with 128 and 17 % with 256, and about 0.3 % more while you select or point at a part (measured on an AMD Ryzen 7 5700X3D).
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
- Processing on the master after the Stage, such as a limiter or a tape effect, makes the stage wrong. Keep the Stage before it.
- Hearing works on the level at the Stage, before the master's processing. If a limiter there adds level, set *Listening* to match what you actually hear.
- Hearing assumes speakers in front of you and normal hearing. It does not model the help that panning gives in hearing a part out, or how familiar the music is to you.
- The heard-out margin comes from a test with lead vocals, guitar, bass and piano. For drums and effects it is the same model, not a tested figure.

## Help and feedback

Open an issue on [MixDome's GitHub page](https://github.com/VerkCoding/MixDome/issues). Please include your DAW and its version, your Windows version, and what you did and saw.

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
