# Changelog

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
