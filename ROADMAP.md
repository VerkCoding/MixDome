# MixDome: roadmap

MixDome is built in steps. Each step has one purpose and a check that can be measured, and the next step starts when that check has passed. How it works is in [DESIGN.md](DESIGN.md).

## Done: 0.0.1 (beta)

- The estimate proven offline before any code: on two real mixes, the Stage can place each part from the mix and the parts' spectra alone, with no routing information.
- The two plug-ins, the Node's measuring, and the link between the Nodes and the Stage in shared memory.
- The Stage's analysis: alignment to the sample, the Own layer and the Estimated layer, with the buses it finds.
- The Stage's window: the stage in 3D with the listener's ears at 3 kHz, dark and light themes in colours from Sanzo Wada's 配色總鑑, a panel with the selected part and the list of parts, names, colours, roles and hiding saved with the project, a key to the shapes, and the share of the mix the parts explain, with a warning when it stays low (the usual sign of processing after the Stage).
- Holding up in real sessions: renders, bypass, changes of sample rate and block size, play rates other than 1, up to 256 Nodes, a Stage removed and added again, a crashed helper process.
- Tested in REAPER, Cubase and Fender Studio Pro on Windows 11; an installer and a zip.

## Next: 0.1

- The lag reading kept from moving a Node's frames while the fit is low.
- A sturdier window: WebView2's loader linked into the plug-in instead of loaded from memory, and the page reloaded by itself when its WebView2 process fails.
- A steadier picture of parts that move a lot from one moment to the next: the left and right of a kick, and the width of overheads and effect returns.
- A truth check on a real mix for the errors still seen there: kick and bass microphones a few degrees off centre, two snare tracks of one snare, and the width of overheads.
- Code signing for the installer and the plug-in (SignPath Foundation, with builds on GitHub's runners from the public repository).
- What beta users report.
- Windows 10.
- Cubase cases not tried yet: a copy of a deactivated Node, and two projects open at once.

## Later

- More plug-in formats, each planned like a step of its own: CLAP first (REAPER, Bitwig, Studio Pro), then macOS with AUv2 (Logic), then AAX (Pro Tools), which also needs Avid's SDK licence confirmed and PACE signing.
- The window stays on WebView2. Drawing it natively would cost several weeks and move the risk of a crash into the DAW's own process; it is reconsidered only if the WebView2 route causes real problems.
- An optional Exact layer for REAPER, which would read REAPER's routing through its API. It would never change what MixDome does in other hosts.
- A measure of how near or far a part sounds, kept apart from its level.
- A setting for what a silent part does (for example, keep its last place).
- Sections of a song, where a host gives markers.

Not planned: any control of the mix, a window per Node, or network features.
