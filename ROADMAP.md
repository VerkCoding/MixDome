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

## Done: 0.0.3 (beta), sure where it matters

What is drawn as sure must be right, and as much of the mix as possible should be.

- MixDome Bus First and MixDome Bus Last, at the start and the end of each bus with effects, and the Stage last on the master. From the sound alone the Stage finds which parts go into which bus, with their faders and pans, works out what each bus's effects do to each part from moment to moment, and draws a part as sure only when its level is known to within 1 dB through every bus on its way. On made mixes with known answers, 99.97 % of what was drawn as sure was right over 46 mixes of three songs and 100 % over 9 of a song not used before, with 80 to 95 % drawn as sure where the session was set up as advised. In REAPER, on a project with a known answer for every part and only gains on its buses, 93.5 % of the readings were drawn as sure after the first 15 seconds; on a real project of 52 parts with its own effects, 40 % of the parts' sounding seconds (74 % by loudness), held back mostly by parts 20 dB and more under the mix.
- That work on two threads of the Stage, beside the audio and never in its way, with a share of a core it keeps to, and lighter while the window is closed or the host stopped.
- Every plug-in rests on silence, with no Stage, and while the host renders.
- With Nodes alone, each part judged on its own by how far off its level can be, instead of the mix as a whole: on 223 made mixes 27 % drawn as sure (8 % before) and 97.9 % right in the worst (39 % before); plain sums of 28 to 64 tracks 99 % within 1 dB (31 to 53 % before).
- The values after the master's processing compared at the same moment for every part; a part flipped after its Node lined up by the size of its reading; a part's role kept when its settings cannot be read for a moment; a part's confidence read again as soon as it starts to sound.
- MixDome FX Return, last on each effect return: a Node marked as a return from the start. A bypassed Bus First, Bus Last or Node counts as missing, and the parts are sure again within seconds of turning it on.
- The window redrawn around the buses: the parts and buses as a tree on the left with Follow and Solo on each row, the details and the key on the right, each panel hidden on its own; one sign per part for why it is faint or what it is; colour by, labels, show, Hold, Snapshot and Compare; the height on the ear's ERB scale with ear level at 2 kHz and the band from 1 to 3.5 kHz; a part drawn as sure only after 2 seconds of being sure.
- The user guide rewritten, and a technical document of how MixDome works and how it is tested.
- Tested in REAPER 7.86 on Windows 11.

## Next: what 0.0.3 left open

- Roles found by themselves (Auto): a bus by the sound it shares with its members, and the Node after the master's processing used without asking when that is clear.
- The tap's offset set to 0 when a Node becomes the After master Node.
- The detector of processing after the Nodes tested on bus compressors: one led by a loud part, and while parts enter every few seconds.
- The faint start and the loop jump seen in REAPER with Nodes alone: the cause found.
- The link: two Nodes that claim a free place at the same moment never share it; a process that stops halfway through writing a part's settings never blocks the others; the analysis stops at once when the Stage is removed.
- The page reloaded by itself when its WebView2 process fails or the page itself fails.
- More than 256 parts measured, then bounded or written down; after refused memory, the next tries spaced out.
- Nodes on a free timeline left out of the estimate, so that no frame of the mix waits for them.
- Hearing's turns shared among the parts that sound.
- The work on the buses within its budget in the worst case (about 9 % of a core at 64 parts against 5 %, and 20 % at 128 against 12 %).
- Bus First, Bus Last and FX Return tried in Cubase and Fender Studio Pro, and in a host that names no channel.
- The window told which plug-in a part is, so that an FX Return is named as one in its details and the role buttons offer what fits it (now *Part* gives the choice back as for a Node).
- The pictures in the user guide retaken with FX Returns on the returns.
- A tape whose wow and flutter swing the sound faster and deeper than can be followed (Abbey Road J37 with its wow and flutter turned far up: about half a millisecond, 19 times a second) named as moving the sound in time. Its parts are drawn faint with the general reason now; by their powers alone it looks like a chorus.

## After them: phase, then tone

- Phase: for the parts that share sound (two microphones of one source, a DI and its amplifier, bleed between microphones), how each pair sums in each band, as it is and as it would in phase, with the delay and polarity where a single delay explains it; and what each part and the mix lose when summed to mono. Measured and shown only: MixDome changes nothing in the mix.
- Tone (EQ), after phase: what MixDome can show of each part's spectrum beside the mix's, of where the parts crowd each other, and of what processing after a Node does to a part's tone. Its contents are decided before any of it is built.

## Then: 0.1

- Faster to be sure again after the Stage is moved back before processing it had been placed after (up to about 15 seconds of playing now, with Nodes alone).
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
- A detector of gain moves alone, to fade fewer parts where sound from no Node follows the music.
- A measure of how near or far a part sounds, kept apart from its level.
- Hearing for size and faintness too: a part's loudness instead of its level.
- A setting for what a silent part does (for example, keep its last place).
- Sections of a song, where a host gives markers.

Not planned: any control of the mix, a window per Node, or network features.
