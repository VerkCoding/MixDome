# Changelog

## 0.0.2 (beta), not yet released

- Hearing, a second measure of height and now the default: where the ear finds a part's loudness, after the ear's sensitivity to each frequency at your listening level (Moore and Glasberg's loudness model, behind ISO 532-2). Signal, the spectral centre as before, is one click away in the top bar. The list's Centre column follows the choice, and a part's details give both, with its loudness, where the middle half of it lies, and its loudness per octave band.
- *Listening* under Settings: Quiet, Normal or Loud, Normal being pink noise at -20 dBFS heard at 83 dB SPL.
- The height scale runs from 20 Hz to 20 kHz, with lines at 20, 50, 100, 200 and 500 Hz and 1, 2, 5, 10 and 20 kHz.
- What covers a part, for the part you select or point at: under each octave band, how far it stands above or under the threshold the rest of the mix sets; how far it is heard out, against where the average listener of a published listening test (656 listeners) stops picking an instrument out of a mix; and the parts that cover it most. A part's other microphones, doubles and buses never count as covering it, and a part that is partly the same sound is marked so.
- The details above the list keep one height, so the list no longer moves under a still mouse.
- The link between the Nodes and the Stage has a new layout (7). Close your DAW before installing, as for any update; projects saved with 0.0.1 open as before.

Known limits added: Hearing works on the level at the Stage, before the master's processing; it assumes speakers in front and normal hearing; the heard-out margin was tested on vocals, guitar, bass and piano, not on drums or effects.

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
