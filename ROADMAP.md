# MixDome: roadmap

MixDome is built in steps. Each step has one purpose and a check that can be measured, and the next step starts when that check has passed. How it works is in [DESIGN.md](DESIGN.md).

## Done: 0.0.1 (beta)

- The estimate proven offline before any code: on two real mixes, the Stage can place each part from the mix and the parts' spectra alone, with no routing information.
- The two plug-ins, the Node's measuring, and the link between the Nodes and the Stage in shared memory.
- The Stage's analysis: alignment to the sample, the Own layer and the Estimated layer, with the buses it finds.
- The Stage's window: the stage in 3D with the listener's ears at 3 kHz, dark and light themes in colours from Sanzo Wada's 配色總鑑, a panel with the selected part and the list of parts, names, colours, roles and hiding saved with the project, a key to the shapes, and the share of the mix the parts explain, with a warning when it stays low (the usual sign of processing after the Stage).
- Holding up in real sessions: renders, bypass, changes of sample rate and block size, play rates other than 1, up to 256 Nodes, a Stage removed and added again, a crashed helper process.
- Tested in REAPER, Cubase and Fender Studio Pro on Windows 11; an installer and a zip.

## Done: 0.0.2 (beta)

- Hearing: a part's height where the ear finds its loudness (Moore and Glasberg's model, at a listening level set in Settings), beside Signal, the spectral centre; the height scale 20 Hz to 20 kHz.
- What covers a part, for the part selected or pointed at: its margin over the rest's threshold per octave band, how far it is heard out against the listeners of a published test, and the parts that cover it most, its own other microphones and buses never among them.
- Hearing's heights listened to on ten pairs of parts that Signal and Hearing put in opposite order, six soloed and four in the mix, and the display accepted as it is.
- A new estimate: complex filters per narrow band, taken only as far as the data back them, with a fast gain for fader rides and the mix's time shift undone. It follows polarity, mid/side, wideners and EQs after a Node and tape flutter; on a mixed song 87 % of cells within 1 dB, against 16 %. Each part's confidence and the part it shares its sound with.
- Safe, quick and light: the link read as untrusted input, broken inputs and refused memory survived, nothing done while the host is stopped, the analysis below normal priority, no long step up to 128 parts.
- A Node's frames moved only by a lag the reading stands clear on, never to a second peak a period of the part away (a bass), and a move after which the part's fit falls undone.
- The master tap: a Node last on the master, set to After master, through which the Stage shows every part as heard after the master's processing.
- Parts drawn as sure only when their figures are: in full only when settled, confident, followed and explained (95 % of the mix where they sound); otherwise faint with the reason. A detector of processing after the Nodes that the Stage cannot follow, told apart from sound from no Node. The top bar names the point the stage shows.
- Tested in REAPER 7.86 on Windows 11; the user guide reorganised.

## Done: 0.0.2.5 (beta), the window

The window only; the analysis and its figures stay as in 0.0.2.

- Fixed areas, so that nothing in the window moves or jumps as the figures change: in the plug-in's window, with the list shown and a part selected, none of the top bar's chips, the editor, the details' cells or the list's rows and columns moved while a dense song played in REAPER. The list in track order, which never moves, with nearest first a click away. Labels on the stage that keep their side.
- Vietnamese beside English, in the window and in the user guide, which now has pictures and a short video.
- Two more themes: Thuần Trắng (pure white) and Thuần Đen (pure black), with Light's and Dark's colours from the same book on a plain ground.
- Tested in REAPER 7.86 on Windows 11.

## Next: 0.0.3, fixes

What is drawn as sure must be right, so these come before phase.

- The values after the master's processing compared at the same moment of the song for every part, one that rests for a while included. A Node that becomes the After master Node starts with no shift of its own.
- A part whose polarity is flipped after its Node lined up by the size of its reading, so that a bass is never shifted half a period away; its polarity kept for phase.
- A part's role (such as After master) kept when its settings cannot be read for a moment.
- A part's confidence read again as soon as it starts to sound, so that a part that doubles another is never drawn as sure on an old figure.
- The detector of processing after the Nodes tested on bus compressors: one led by a loud part, and while parts enter every few seconds.
- The faint start: on one song in REAPER every part stayed faint for about 40 seconds of playing after playback began, and turned faint again when a loop jumped back to its start, with no dynamics left on the buses. The cause found, and the wait shortened if nothing after the Nodes calls for it.
- The link: two Nodes that claim a free place at the same moment never share it; a process that stops halfway through writing a part's settings never blocks the others; the analysis stops at once when the Stage is removed.
- The page reloaded by itself when its WebView2 process fails or the page itself fails.
- More than 256 parts measured, then bounded or written down; after refused memory, the next tries spaced out.
- Nodes on a free timeline left out of the estimate, so that no frame of the mix waits for them.
- Hearing's turns shared among the parts that sound.
- Bus compressors measured (gentle, heavy, parallel), to decide whether a Node last on a bus as its tap comes before phase.

## After them: phase, then tone

- Phase: for the parts that share sound (two microphones of one source, a DI and its amplifier, bleed between microphones), how each pair sums in each band, as it is and as it would in phase, with the delay and polarity where a single delay explains it; and what each part and the mix lose when summed to mono. Measured and shown only: MixDome changes nothing in the mix.
- Tone (EQ), after phase: what MixDome can show of each part's spectrum beside the mix's, of where the parts crowd each other, and of what processing after a Node does to a part's tone. Its contents are decided before any of it is built.

## Then: 0.1

- Faster to be sure again after the Stage is moved back before processing it had been placed after (about 40 seconds of playing now).
- The notice for a reverb or delay return without a Node named as sound from no Node: the Stage now often calls it processing after the Nodes (the parts are drawn faint either way, and the notice says a return without a Node can look the same).
- Two parts of nearly the same sound that begin together (two piano parts in an intro) fitted faster: from a cold start the estimate takes about 20 seconds now.
- A sturdier window: WebView2's loader linked into the plug-in instead of loaded from memory.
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
- A Node last on a bus as the tap for its parts, as the master's tap is for the mix, so that a bus compressor after its tracks' Nodes is followed.
- A detector of gain moves alone, to fade fewer parts where sound from no Node follows the music.
- A measure of how near or far a part sounds, kept apart from its level.
- Hearing for size and faintness too: a part's loudness instead of its level.
- A setting for what a silent part does (for example, keep its last place).
- Sections of a song, where a host gives markers.

Not planned: any control of the mix, a window per Node, or network features.
