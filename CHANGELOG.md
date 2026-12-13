# Changelog

## 0.0.2.5 (beta), 2026-12-13

The window only: the analysis and its figures are those of 0.0.2.

- Vietnamese beside English, for every text of the window, under *Settings > Language*: English, Tiếng Việt, or Windows' display language (the default). In Vietnamese, numbers take a decimal comma, as in 1,38 kHz. The user guide in Vietnamese, README.vi.md, comes with README.md in the installer and the zip.
- Two more themes under *Settings > Theme*: Pure black and Pure white, with the accents and part colours of Dark and Light on a plain black or white ground.
- Nothing in the window moves as the figures change. The status, the point and the figure each have a place of their own in the top bar. The mix's own numbers and the notices share one line under it. In the panel, the editor, the details and the list each have a height of their own, the details' figures always in the same cells and the list's columns at fixed widths. Labels on the stage keep their side, and a label left out for want of room comes back only after it has had room for half a second.
- The list in the DAW's track order by default, so that a row never moves; *Order > Nearest* sorts by level in the mix as before. A part silent, not heard yet or under *Hide under* keeps its row, dimmed.
- The selected part's name, colour and role at the top of the panel, in place and greyed out while no part is selected.
- In a window under 520 pixels high the panel scrolls as a whole; under 760 pixels wide the status, the point and the figure take a second row of the top bar.
- Pictures of the four themes and a short video of the window in the user guide, in both languages, and with it in the installer and the zip.
- Tested in REAPER 7.86 on Windows 11.

## 0.0.2 (beta), 2026-12-09

- Hearing, a second measure of height and now the default: where the ear finds a part's loudness, after the ear's sensitivity to each frequency at your listening level (Moore and Glasberg's loudness model, behind ISO 532-2). Signal, the spectral centre as before, is one click away in the top bar. The list's Centre column follows the choice, and a part's details give both, with its loudness, where the middle half of it lies, and its loudness per octave band.
- *Listening* under Settings: Quiet, Normal or Loud, Normal being pink noise at -20 dBFS heard at 83 dB SPL.
- The height scale runs from 20 Hz to 20 kHz, with lines at 20, 50, 100, 200 and 500 Hz and 1, 2, 5, 10 and 20 kHz.
- What covers a part, for the part you select or point at: under each octave band, how far it stands above or under the threshold the rest of the mix sets; how far it is heard out, against where the average listener of a published listening test (656 listeners) stops picking an instrument out of a mix; and the parts that cover it most. A part's other microphones, doubles and buses never count as covering it, and a part that is partly the same sound is marked so.
- The details above the list keep one height, so the list no longer moves under a still mouse.
- A new way of working out where each part sits in the mix. It follows a polarity flip, mid/side processing, wideners and EQs after a Node, and tape flutter on the master, and tells apart parts that play together better. On a mixed song, 87 % of the parts' levels per octave and second are within 1 dB of the truth, against 16 % before. A fader ride is followed within about 2 seconds.
- The figure in the top bar is how much of the mix the Nodes explain, and when it stays low its notice names the rest as sound from no Node (a track or return without one, noise, a modulated effect) rather than processing. A part's details give its confidence and how much of the mix the Nodes explain where it sounds, and name the part it shares its sound with when two sound nearly the same, such as a double.
- The stage as heard after the master's processing: put one more Node last on the master, after everything, and set it to *After master*. Every part's place, width, level and Hearing are then as heard after the compressor, limiter, tape or mastering chain there. The top bar names the point the stage shows: as heard, before the master's processing, or after processing the Stage cannot follow.
- Parts are drawn in full only when their numbers are sure, which includes the Nodes explaining 95 % or more of the mix where the part sounds. Otherwise they are drawn faint and marked "measuring" or "less sure", with the reason in their details. The Stage finds a compressor, limiter or tape after the Nodes that it cannot follow, says so, and tells it apart from sound from no Node; its notice adds that a reverb or delay return without a Node can look the same.
- The top bar fits the plug-in's window as it opens (960 pixels wide): its figure, its point and its status take short forms there, and Settings, List and About show their icons, each with the whole in its tooltip. While most parts heard are still being measured, the figure reads "measuring" instead of a low number.
- Safer and lighter analysis: what other processes write into the link is checked before use, a broken input never spoils the estimate, the analysis starts again cleanly if memory runs out, it rests while the host is stopped, and it runs below normal priority, so that on a busy computer the picture slows, never the sound. A part that repeats itself, such as a bass, is no longer lined up a period away from its place.
- The user guide (README) is reorganised and longer: where to put the plug-ins, the top bar, a part's details, the list, buses and returns, and what to try when something looks wrong.
- The link between the Nodes and the Stage has a new layout (9). Close your DAW before installing, as for any update; projects saved with 0.0.1 open as before.
- Tested in REAPER 7.86 on Windows 11.

Known limits added: without an After master Node, Hearing works on the level at the Stage, before the master's processing; Hearing assumes speakers in front and normal hearing; the heard-out margin was tested on vocals, guitar, bass and piano, not on drums or effects; a compressor on a bus after its tracks' Nodes is not followed yet (the parts are drawn faint); with an After master Node the stage shows a moment late, by the processing's delay; after the Stage has been moved after processing and back, parts stay faint for about 40 seconds of playing; with 256 parts a fader ride in the first half minute after the Stage starts can take about 13 seconds to follow; two parts of nearly the same sound that begin together can take 20 seconds or more to be worked out after the Stage starts, the figure low and the parts faint meanwhile. The Stage's analysis takes more of a core than 0.0.1's: about 4.4 % with 64 parts, 10.5 % with 128 and 30 % with 256, against 1.4, 4 and 17 %.

## 0.0.1 (beta), 2026-12-01

The first public build: a VST3 plug-in for 64-bit Windows.

- MixDome Node, on each track you want on the stage, and MixDome Stage, on the master before any processing there.
- The Stage's window draws each part left or right, high or low by its spectral centre, near or far by its level in the mix, and stretched by its width. The listener's ears and the speakers' tweeters stand at 3 kHz on the height scale.
- Each part is placed after its fader, pan and width and the buses it goes through. This is worked out from the mix itself, with no routing read from the DAW, so it works in any host. The top bar shows how much of the mix the parts explain, and the window warns when that stays low, which usually means processing after the Stage.
- A panel beside the stage shows the selected part's details and lists every part with its numbers. A key explains the shapes.
- The window has a dark and a light theme (under Settings, or as Windows is set for apps). Both take their colours from Sanzo Wada's 配色總鑑 (A Dictionary of Color Combinations): one of its four-colour combinations for the window, and other colours of the book for the parts.
- Names and colours come from the DAW. Your own names, colours, bus and return marks and hidden parts are saved with the project.
- MixDome never changes the audio: a render is the same to the bit with it and without it (checked in REAPER, Cubase and Fender Studio Pro).
- Tested in REAPER 7.85 and 7.86, Cubase LE 15 and Fender Studio Pro 8 on Windows 11. Sessions with up to 256 Nodes were tried, and 64 Nodes for an hour.
- An installer (`MixDome-0.0.1-setup.exe`) and a zip with the same files. Neither is signed, so Windows may warn before running the installer.

Known limits: the Stage's window needs Microsoft Edge WebView2 (part of Windows 11); stereo only; Windows and VST3 only; level in the mix is not distance; while a DAW plays at a rate other than normal, parts are shown as they sound on their own tracks.
