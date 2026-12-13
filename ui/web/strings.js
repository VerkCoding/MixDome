// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// Every text the Stage's window shows, in English and in Vietnamese. index.html names its texts
// by key (data-t for an element's text, data-tt for its tooltip, data-ta for its accessible
// name); stage.js asks for the rest by key through t(key, ...values). A function takes values
// already written as the language writes them (stage.js: dec, with a decimal comma in
// Vietnamese). A key missing in one language falls back to English.

const en = {
  // the top bar
  stage_aria: "The stage: each part where it sits",
  waiting: "Waiting for the Stage…",
  rendering: "The host is rendering",
  heard_n: (n) => `${n} part${n === 1 ? "" : "s"} heard`,
  nothing_heard: "Nothing heard now",
  nothing_heard_s: "Nothing heard",
  no_node: "No Node yet",
  and_measuring: (n) => `, ${n} measuring`,
  and_not_drawn: (n) => `, ${n} not drawn`,
  measuring_tip: "Measuring: the analysis is still settling on these parts, so they are drawn faint. It takes about 4 s after a part begins, and 2 s after its level moves.",
  pt_after: "As heard, after the master's processing",
  pt_after_s: "As heard",
  pt_unfollowed: "After processing the Stage cannot follow",
  pt_unfollowed_s: "Processing not followed",
  pt_before: "Before the master's processing",
  pt_before_s: "Before processing",
  pt_after_tip: "Each part as heard after the master's processing, measured through the Node last on the master set to After master.",
  pt_added: (share, bands) => ` The processing adds ${share} of the sound after it that no gain explains (saturation, noise)` +
    (bands ? `: ${bands}. A part's level in those bands may read a little low.` : "."),
  pt_before_tip: "Each part as the Stage's mix has it, before any processing after the Stage. If a compressor, limiter or tape comes after the Stage, " +
    "what you hear differs: put a MixDome Node last on the master and set it to After master to see the parts as heard.",
  expl_measuring: "Explained by the Nodes: measuring",
  expl_measuring_s: "Measuring",
  expl_whole: (pct) => `${pct} % explained by the Nodes`,
  expl_brief: (pct) => `${pct} % explained`,
  settling_tip: "Most parts heard are still being measured, which lowers the figure by itself: it is shown once they are settled. ",
  match_tip: "How much of the mix's power the parts with a Node explain. The rest is sound from no Node: tracks without one, noise, or effects that change over time, " +
    "such as a modulated reverb or a doubler. It also reads low for a while after parts begin, until the analysis has fitted them.",
  height: "Height",
  signal: "Signal",
  signal_tip: "Height by the signal: each part's spectral centre, where its power sits in frequency",
  hearing: "Hearing",
  hearing_tip: "Height by hearing: where the ear hears each part, the centre of its loudness at its level in the mix, after the ear's sensitivity to each frequency",
  view: "View",
  v3d_tip: "Seen from behind and above the listener",
  vtop: "Top",
  vtop_tip: "Seen from above: left to right and near to far",
  vfront: "Front",
  vfront_tip: "Seen from behind the listener: left to right and low to high",
  settings: "Settings",
  settings_tip: "Settings: Response, Listening, Hide under, Theme and Language",
  list: "List",
  list_tip: "List: the panel on the right, the selected part and the list of parts",
  about: "About",
  about_tip: "About: what the stage shows, and the licence",

  // the line under the bar
  more: "More",
  more_tip: "The whole notice",
  hide: "Hide",
  show: "Show",
  notice_hide_tip: "Hide this until it happens again",
  n_proc_line: "Processing after the Nodes moves the levels in a way the Stage cannot follow: parts drawn faint.",
  n_nonode_line: "Much of the mix comes from no Node: parts drawn faint.",
  n_low_line: (pct) => `The Nodes explain only ${pct} % of the mix.`,
  n_nonode: "Much of the mix comes from no Node: a track without one, noise, or an effect that changes over time, such as a modulated reverb or a doubler. " +
    "The parts are drawn faint, as less sure. Put a Node last on each track you want on the stage.",
  n_low: (pct) => `The Nodes explain only ${pct} % of the mix. The rest is sound from no Node: a track without one, noise, or an effect that changes over time, ` +
    "such as a modulated reverb or a doubler. Put a Node last on each track you want on the stage. " +
    "Parts the analysis has not yet fitted read low too, for a while after they begin: two parts of nearly the same sound that begin together can take 20 s or more.",
  proc_tap: "Processing after the Nodes and before the Stage moves the parts' levels in a way the Stage cannot follow, such as a compressor or other dynamic processing " +
    "on a bus after its Nodes. A reverb or delay return without a Node can look the same. The parts are drawn faint, as less sure. " +
    "The master's own processing is followed, through the Node set to After master. If a return has no Node, put one last on it and mark it Return.",
  proc_notap: "Processing after the Nodes moves the parts' levels in a way the Stage cannot follow, such as a compressor, limiter or tape after them, on the master or on a bus. " +
    "A reverb or delay return without a Node can look the same. The parts are drawn faint, as less sure. If it is on the master, put the Stage first on the master, " +
    "before it, and a Node last on the master set to After master: the parts are then shown as heard after it. If a return has no Node, put one last on it and mark it Return.",
  line_rendering: "The stage comes back when the host plays again.",
  line_ownclock: "The host plays at another rate: the mix cannot be lined up, parts shown as on their own tracks.",
  line_mix: (asHeard, where, width, hearing, centre) => `Mix${asHeard ? " as heard" : ""}: ${where}, ${width} % wide, ${hearing ? "heard" : "spectral"} centre ${centre}`,
  centre: "centre",
  centred: "centred",
  band: (lo, hi) => `${lo} to ${hi}`,
  cost_line: (us, sh, ev, d, mv, page) => `analysis ${us} µs a step · the mix's time shift ${sh} samples rms · detector ${ev}${["", " (processing)", " (no Node)"][d] || ""}` +
    `${mv === null ? "" : ` · the master's processing moves its gain up to ${mv} dB a frame`} · page ${page} ms a frame`,

  // Settings
  response: "Response",
  fast: "Fast",
  rfast_tip: "Left, right and width over the last 0.25 s; height and level over 0.5 s",
  normal: "Normal",
  rnormal_tip: "Left, right and width over the last 0.5 s; height and level over 1 s",
  slow: "Slow",
  rslow_tip: "Left, right and width over the last 1 s; height and level over 2 s",
  response_hint: "How fast the parts follow the music. Fast follows each note and phrase; Slow holds the parts steadier.",
  listening: "Listening",
  listening_aria: "Listening level",
  quiet: "Quiet",
  lquiet_tip: "Pink noise at -20 dBFS in one channel heard at 73 dB SPL from its speaker",
  lnormal_tip: "Pink noise at -20 dBFS in one channel heard at 83 dB SPL from its speaker, the usual studio level",
  loud: "Loud",
  lloud_tip: "Pink noise at -20 dBFS in one channel heard at 93 dB SPL from its speaker",
  listening_hint: "How loud you listen, for the Hearing heights: the ear hears lows and highs more as the level rises. Normal is the usual studio level, " +
    "pink noise at -20 dBFS heard at 83 dB SPL from each speaker; Quiet is 10 dB under it, Loud 10 dB over.",
  hide_under: "Hide under",
  hide_under_hint: "Parts this far under the loudest part are not drawn, so noise floors and bleed stay off the stage.",
  floor_now: (n) => `Now ${n} part${n === 1 ? " is" : "s are"} not drawn.`,
  theme: "Theme",
  dark: "Dark",
  tdark_tip: "Light text on a dark olive ground",
  light: "Light",
  tlight_tip: "Dark text on a light ivory ground",
  black: "Pure black",
  tblack_tip: "Light text on pure black",
  white: "Pure white",
  twhite_tip: "Dark text on pure white",
  tsystem_tip: "Dark or Light as Windows is set for apps",
  theme_hint: "The window's colours. Windows follows the setting for apps in Windows.",
  language: "Language",
  gsystem_tip: "Vietnamese when Windows' display language is Vietnamese, else English",
  language_hint: "The window's language. Windows follows Windows' display language.",

  // the key and the stage's own words
  key: "Key",
  key1: "Near and big: louder in the mix. Quiet parts are fainter.",
  key2: "Stretched sideways: a wide part.",
  key3: "Outline: a bus or a return.",
  key4: "Faint: less sure, or still being measured. Its details say why.",
  key_height_hearing: "Height: where you hear it. Your ears are at 3 kHz.",
  key_height_signal: "Height: spectral centre. Your ears are at 3 kHz.",
  g_ear: "3 kHz, ear level",
  g_you: "you",
  g_mix: "0 dB, the mix",
  node_n: (n) => `Node ${n}`,

  // a part's marks: its short mark, and why
  mk_bus: "bus",
  mk_return: "return",
  mk_after: "after",
  mk_mixq: "mix?",
  mk_busq: "bus?",
  mk_own: "own",
  mk_measuring: "measuring",
  mk_lesssure: "less sure",
  mk_silent: "silent",
  mk_antiphase: "anti-phase",
  mk_ownclock: "own clock",
  why_bus: "marked as a bus: it carries other parts, drawn as an outline",
  why_return: "marked as a return (an effect's return): drawn as an outline",
  why_after: "set as after the master's processing: the mix as heard, not a part, so not drawn",
  why_mixq: "it holds the whole mix, as a Node last on the master would. Click it to say what it is",
  why_busq: "other parts explain all of it: it seems to carry them. Click it to say which it is",
  why_own: "not estimated yet: drawn faint, as it sounds on its own track, before its fader and pan",
  why_measuring: "the analysis is still settling on it (it began, the Node after the master's processing came, its level is moving, " +
    "or the mix showed a sign of processing the Stage cannot follow in the last seconds): drawn faint until its level holds within 0.5 dB for 2 s",
  why_processing: "processing after the Nodes moves the parts' levels in a way the Stage cannot follow, such as a compressor, limiter or tape after them; " +
    "a reverb or delay return without a Node can look the same",
  why_nonode: "much of the mix comes from no Node, and the analysis may take some of it for this part",
  why_unfollowed: "the mix holds level changes or sound the Stage does not follow",
  why_shared: "another part sounds nearly the same, so its numbers lean on what a mix usually is more than on its sound",
  why_unexplained: "the Nodes explain under 95 % of the mix where it sounds (Explained, above): sound from no Node there, " +
    "or the analysis has not yet fitted it, as with two parts of nearly the same sound that begin together",
  why_quiet: "much of it lies where the rest of the mix is far louder, so its level there cannot be read well",
  why_silent: "nothing heard from it now: it moves back and fades away",
  why_antiphase: "its left and right are out of phase: heard wider than the speakers, and they cancel in mono",
  why_ownclock: "its host's play position does not follow the audio (a play rate other than 1): it counts on its own, and is left out of lining up with the mix",

  // the editor
  edit_aria: "The selected part's name, colour and role",
  name: "Name",
  name_tip: "The part's name. Empty: the track's name, as the host gives it",
  e_none: "Select a part to name it",
  colour_tip: "The part's colour",
  track_colour: "track",
  track_colour_tip: "The track's colour",
  hide_part_tip: "Hidden parts leave the stage and wait in the list",
  role: "Role",
  role_part: "Part",
  role_part_tip: "An instrument or voice of its own",
  role_bus: "Bus",
  role_bus_tip: "A bus: it carries other parts",
  role_return: "Return",
  role_return_tip: "A return: an effect's return",
  role_after: "After master",
  role_after_tip: "After the master's processing: a Node last on the master, after every compressor, limiter or tape. Not a part: the stage then shows the parts as heard after it",
  ask_after: "This holds the whole mix, as a Node last on the master would. Is it after the master's processing? Until you answer, it is kept out of the estimate.",
  ask_after_after_tip: "It is last on the master, after every compressor, limiter or tape: the stage then shows the parts as heard after it",
  ask_bus: "This looks like a bus: other parts explain all of it. Until you answer, it is kept out of the estimate.",
  ask_bus_tip: "Mark it as a bus: it carries other parts",
  ask_mark_bus: "Mark as bus",
  ask_part: "It is a part",
  ask_part_tip: "It is an instrument or voice of its own: the analysis will not take it for a bus",
  ask_part_after_tip: "It is an instrument or voice of its own: the analysis will not ask about it again",

  // the numbers
  detail_aria: "The part's numbers",
  d_none: "No part selected",
  d_hint: "Click a part on the stage or in the list for its numbers, and to name it, colour it, mark it as a bus or a return, or hide it.",
  d_notyet: "Not heard yet.",
  st_notyet: "not heard yet",
  st_last: "last heard",
  f_at: "Heard at",
  f_width: "Width",
  f_level: "Level",
  f_heardc: "Heard centre",
  f_specc: "Spectral centre",
  f_loud: "Loudness",
  f_out: "Heard out",
  heardout_tip: "How far its level stands over where the average listener stops picking an instrument out of a mix",
  f_conf: "Confidence",
  sure_tip: "How far its numbers stand on the mix itself. Lower when another part sounds nearly the same, or when little of its sound reaches the mix: " +
    "there the analysis leans on what a mix usually is (a fader, a pan and the same chain for every part) rather than on the sound.",
  f_expl: "Explained",
  expl_tip: "How much of the mix the Nodes explain where this part sounds",
  never: "never",
  oct_aria: "Loudness by octave band, and how far each stands over or under what the rest of the mix covers (dB)",
  oct_tip: (oct, sone, margin, over, uns) => `${oct} band: ${sone === undefined ? "nothing" : sone === null ? "under 0.05 sone" : sone}` +
    (margin !== null ? `, ${margin} dB ${over ? "over" : "under"} the threshold the rest of the mix sets` : "") +
    (uns ? ". Its level here is less sure: it lies far under the rest of the mix here" : ""),
  listen_normal: "normal",
  listen_quiet: "quiet",
  listen_loud: "loud",
  hear_note: (where, fading, listen, lo, hi, hint) => ({
    after_mix: "Loudness of the mix as heard, after the master's processing",
    own: "Loudness as on its own track",
    after: "Loudness at its level as heard, after the master's processing",
    after_less: "Loudness at its level as heard, after the master's processing, less sure",
    before: "Loudness at its level at the Stage, before the master's processing",
  }[where]) + `${fading ? ", when last heard" : ""}, at the ${listen} listening level. Half of it lies between ${lo} and ${hi}.` +
    (hint ? " With a limiter or other gain after the Stage, set Listening to how loud you hear the mix." : ""),
  cover_noplace: "What covers it cannot be worked out: its frames are not like the mix's.",
  cover_working: "Working out what covers it (about a second of its sound).",
  out_never: "The rest of the mix covers all of it, at any level near its own.",
  out_over: (v) => `Heard out: ${v} dB over where the average listener stops picking an instrument out of a mix.`,
  out_under: (v) => `Heard out: ${v} dB, under where the average listener picks an instrument out of a mix: most would not hear it as a part of its own.`,
  out_tip: "From a test of 656 listeners (Hake and others 2023, the musical scene analysis test): 0 dB is where the average one stops picking an instrument out of a mix; " +
    "people differ from it by several dB either way",
  cover_part: (name, pct, withIt) => `${name} ${pct} %${withIt ? " (partly the same sound)" : ""}`,
  covered_by: (list) => `Covered most by ${list}.`,
  covered_none: "No single part covers much of it: what does is spread over many.",
  cover_tip: "Of what covers it where the rest of the mix takes most of its loudness, the share each part makes. What goes with it in the mix " +
    "(its other microphones, its doubles, the buses it goes through) is heard with it, never as covering it; a part that is partly the same sound " +
    "(another microphone of the same instrument, or one its bleed fills) covers it only with the rest of its sound",
  share_tip: "Parts that sound nearly the same, such as a double, a copy or two microphones on one instrument, are told apart only by the little that differs between them",
  share_note: (name) => `Shares its sound with ${name}: the two sound nearly the same in the mix, so how the level splits between them is less sure than their level together.`,
  after_inuse: "After the master's processing: the mix as heard, not a part. The stage shows every part as heard after it; its numbers here are the mix's as heard, its level against the mix at the Stage.",
  after_added: (share, bands) => ` Added by the master's processing (sound no gain explains: saturation, noise): ${share}${bands ? `, most at ${bands}` : ""}.`,
  after_other: (name) => `Set as after the master's processing, but not in use: ${name} is. Only one Node is used as that.`,
  after_notyet: "Set as after the master's processing, not in use yet: it is used once it is heard with the mix. It must be last on the master, after every compressor, limiter or tape.",
  inmix_est: (where) => "In the mix: after its fader, pan and width, the buses it goes through and the effects on its way to the master" +
    (where === "after" ? ", and the master's processing: as heard" : where === "after_less" ? ", and the master's processing: as heard, less sure" : ", before the master's processing") +
    ", as estimated from the mix.",
  inmix_bus: "A bus: drawn as it sounds on its own track (the estimate leaves buses out).",
  inmix_ask: "Own: as it sounds on its own track, until you say what it is (above).",
  inmix_own: "Own: not estimated yet, so drawn as it sounds on its own track, before its fader and pan.",
  dbg_lag: (lag, known, peak, offset) => `lag against the mix ${lag} samples${known ? "" : " (not known)"}, peak ${peak}, offset ${offset}`,
  dev_show: "Show analysis details",
  dev_hide: "Hide analysis details",

  // the list
  list_aria: "The parts",
  order: "Order",
  order_track: "Track",
  order_track_tip: "In the host's track order: a row never moves",
  order_level: "Nearest",
  order_level_tip: "Nearest first: by level in the mix, as on the stage, sorted again each second",
  col_num_track_tip: "The track's number in the host",
  col_num_level_tip: "Nearest first, by level in the mix",
  col_part: "Part",
  col_part_tip: "The part (its Node), in its colour on the stage",
  col_lr: "L/R",
  col_lr_tip: "Left or right: how far towards a speaker. 100 % is at the speaker; more is beyond it",
  col_level: "Level",
  col_level_tip: "Level in the mix: the part against the whole mix, in dB (louder is nearer). The bar runs from -40 dB to 0 dB",
  col_centre: "Centre",
  col_centre_hearing_tip: "Heard centre: where the ear hears it, the centre of its loudness at its level in the mix, and so how high it is drawn",
  col_centre_signal_tip: "Spectral centre: where its sound sits in frequency, and so how high it is drawn",
  col_width: "Width",
  col_width_tip: "How wide: 0 % one point, 100 % from speaker to speaker",
  mix_row: "The mix",
  mix_row_heard: "The mix as heard",
  mix_row_tip: "The whole mix at the Stage, before any processing after it, for comparison: the levels below are against it",
  mix_row_heard_tip: "The whole mix as heard, after the master's processing, for comparison: the levels below are against it",
  head_buses: "Buses and returns: they carry other parts",
  head_after: "After the master's processing: the mix as heard, its level against the mix at the Stage",
  head_hidden: (db) => `Not drawn: more than ${db} dB under the loudest`,
  head_silent: "Silent now: as last heard",
  head_notyet: "Not heard yet",
  head_yours: "Hidden by you",
  why_row_hidden: (db) => `Not drawn: more than ${db} dB under the loudest part`,
  why_row_after: "After the master's processing: the mix as heard, not a part, so not drawn",
  why_row_silent: "Silent now: its numbers when last heard",
  why_row_notyet: "Not heard since this window opened",
  why_row_yours: "Hidden by you: click it, then Show, to put it back on the stage",
  rename_tip: "Double-click the name to rename it",
  list_empty: "No Node yet: put MixDome Node on the tracks to list them here.",

  // About
  about_html: `<h2>MixDome</h2>
  <p>MixDome draws where each part of your mix sits while it plays. Every track with a MixDome Node is a shape on the stage:</p>
  <ul>
    <li><b>Left or right</b>: where you hear it. The speakers stand at 30° on each side.</li>
    <li><b>Low or high</b>: from 20 Hz at the floor to 20 kHz at the top, by the switch in the top bar. <b>Hearing</b>, the first choice: where your ear hears the part, the centre of its loudness at its level in the mix, after the ear's sensitivity to each frequency and how a sound spreads inside the ear. <b>Signal</b>: its spectral centre, the middle of its power by frequency. Your ears and the speakers' tweeters are at 3 kHz, where hearing is most sensitive.</li>
    <li><b>Near and big</b>: its level against the whole mix. The rings on the floor mark 0, −10, −20 and −30 dB. Quieter parts are also drawn fainter.</li>
    <li><b>Stretched sideways</b>: wide, when its left and right have little in common.</li>
  </ul>
  <p>Each part is shown where the mix puts it: after its fader, pan and width, the buses it goes through and the effects on its way to the master, such as an EQ or a widener. MixDome works this out by comparing the parts with the mix, without reading the host's routing. For about the first second it shows a part as it sounds on its own track and marks it "own". The figure in the top bar says how much of the mix the Nodes explain; the rest is sound from no Node, such as a track without one, noise, or a modulated reverb or doubler.</p>
  <p>A part's details also give its confidence: how far its numbers stand on the mix itself. It is lower when little of the part's sound reaches the mix, or when another part sounds nearly the same, such as a double or a second microphone on the same instrument. Then the details name that part: the level of the two together is sure, how it splits between them less so.</p>
  <p>Put a Node last on every track you want on the stage, and the Stage first on the master, before any compressor, limiter or tape effect, or first on the premaster bus that has them. To see the parts as heard after that processing, put one more Node last on the master, after everything, and set it to <b>After master</b>: the Stage then carries each part through what the processing does to the mix. The parts are then shown a moment late, by the processing's delay (about a third of a second in REAPER after a mastering chain). The top bar names the point the stage shows: as heard, after the master's processing; before the master's processing; or after processing the Stage cannot follow, when a compressor, limiter or tape after the Nodes moves the levels in a way it cannot follow. A Node on a bus or a group track should be marked as a bus (click it, then Bus), or the parts that go through it read far too quiet. When MixDome finds a part that other parts explain, it asks whether it is a bus; when it finds a Node that holds the whole mix, whether it is After master.</p>
  <p>A part is drawn in full only when its numbers are sure: it has been measured for a few seconds and holds steady, its confidence is high, the Nodes explain nearly all of the mix where it sounds, and nothing after the Nodes moves the levels in a way the Stage cannot follow. Otherwise it is drawn faint and marked "measuring" or "less sure", and its details say why; its numbers are still there, marked less sure. After the Stage starts or is moved, parts are measuring for a few seconds. After it is moved back before processing it had been placed after, they can stay less sure for about 40 seconds of playing.</p>
  <p>Hearing follows the loudness model of Moore and Glasberg, the one behind ISO 532-2. The height is where the part's own sound sits; what the rest of the mix covers does not move it. Click a part, or point at one, for its loudness in sones (the unit of loudness: 2 sones sound twice as loud as 1), its loudness by octave, and what covers it: by octave, how far it stands over or under the threshold the rest of the mix sets (masking by Moore, Glasberg and Baer), grey where it is under; whether it is heard out; and which parts cover it most. Heard out compares its level with where the average listener stops picking an instrument out of a mix, from a test of 656 listeners (Hake and others 2023): 0 dB is that point, and people differ from it by several dB either way. What goes with the part in the mix, such as its other microphones, its doubles and the buses it goes through, is heard with it, never as covering it; each moment counts as much as the part is loud in it, so a drum is judged at its hits. Until a part is estimated its height and loudness are as on its own track. In Hearing, the part selected or under the mouse also shows a thin upright bar over the middle half of its loudness.</p>
  <p>Click a part, on the stage or in the list, for its numbers and to rename it, colour it, mark it as a part, a bus or a return, or hide it. A double-click on a name in the list also renames it. The list keeps the host's track order, so a row never moves; Nearest sorts it by level in the mix, as on the stage. These settings are saved with the project, in each part's Node; the host's undo does not undo them.</p>
  <p>Under Settings, Response sets how fast the parts follow the music. Normal uses the last half second for left, right and width, and the last second for height and level; Fast halves these times and Slow doubles them. Listening sets how loud you listen, which changes what Hearing hears. Hide under leaves out parts that are far under the loudest one, such as noise floors and bleed. Theme chooses the colours: Dark, Light, Pure black or Pure white, or Dark or Light as Windows is set. Language chooses English or Vietnamese, or follows Windows' display language. These settings, the panel, the list's order and the key are kept on this computer, not in the project.</p>
  <p>MixDome never changes the audio or the mix, and sends nothing over the network.</p>
  <p class="fine">Copyright (C) 2026 VerkCoding. Licensed under the GNU Affero General Public License v3.0 only, with no warranty, and with an additional permission for Microsoft's WebView2 loader (see the README). Source: github.com/VerkCoding/MixDome.</p>
  <p class="fine">Includes three.js r170 (MIT licence, Copyright © 2010-2024 three.js authors), and in the plug-in choc (ISC licence, Tracktion Corporation) with Microsoft's WebView2 loader (Microsoft's own licence).</p>`,
};

const vi = {
  // thanh trên cùng
  stage_aria: "Sân khấu: mỗi phần ở chỗ của nó",
  waiting: "Đang chờ Stage…",
  rendering: "Host đang render",
  heard_n: (n) => `Nghe thấy ${n} phần`,
  nothing_heard: "Lúc này không nghe thấy gì",
  nothing_heard_s: "Không nghe thấy gì",
  no_node: "Chưa có Node nào",
  and_measuring: (n) => `, ${n} đang đo`,
  and_not_drawn: (n) => `, ${n} không vẽ`,
  measuring_tip: "Đang đo: phép phân tích còn đang chốt các phần này, nên chúng được vẽ mờ. Mất khoảng 4 s sau khi một phần bắt đầu, và 2 s sau khi mức của nó đổi.",
  pt_after: "Khi nghe, sau xử lý master",
  pt_after_s: "Khi nghe",
  pt_unfollowed: "Sau khâu xử lý Stage không theo được",
  pt_unfollowed_s: "Xử lý không theo được",
  pt_before: "Trước xử lý master",
  pt_before_s: "Trước xử lý",
  pt_after_tip: "Mỗi phần như khi nghe sau xử lý master, đo qua Node cuối cùng trên master được đặt là After master.",
  pt_added: (share, bands) => ` Khâu xử lý thêm vào ${share} âm thanh sau nó mà không gain nào giải thích được (bão hoà, tiếng ồn)` +
    (bands ? `: ${bands}. Mức của một phần trong các dải đó có thể bị đọc hơi thấp.` : "."),
  pt_before_tip: "Mỗi phần như trong bản mix của Stage, trước mọi khâu xử lý đứng sau Stage. Nếu sau Stage có compressor, limiter hay tape, " +
    "những gì bạn nghe sẽ khác: đặt một MixDome Node cuối cùng trên master và chọn After master để xem các phần như khi nghe.",
  expl_measuring: "Node giải thích được: đang đo",
  expl_measuring_s: "Đang đo",
  expl_whole: (pct) => `Node giải thích được ${pct} %`,
  expl_brief: (pct) => `Giải thích ${pct} %`,
  settling_tip: "Phần lớn các phần đang nghe còn đang được đo, điều này tự nó kéo con số xuống: con số chỉ hiện khi chúng đã ổn định. ",
  match_tip: "Các phần có Node giải thích được bao nhiêu công suất của bản mix. Phần còn lại là âm thanh không thuộc Node nào: track không có Node, tiếng ồn, " +
    "hoặc hiệu ứng thay đổi theo thời gian, như reverb có điều biến hay doubler. Con số cũng thấp một lúc sau khi các phần bắt đầu, cho tới khi phép phân tích khớp được chúng.",
  height: "Độ cao",
  signal: "Tín hiệu",
  signal_tip: "Độ cao theo tín hiệu: tâm phổ của mỗi phần, nơi công suất của nó nằm theo tần số",
  hearing: "Thính giác",
  hearing_tip: "Độ cao theo thính giác: nơi tai nghe thấy mỗi phần, tâm độ to của nó ở mức của nó trong bản mix, sau độ nhạy của tai với từng tần số",
  view: "Góc nhìn",
  v3d_tip: "Nhìn từ sau lưng và phía trên người nghe",
  vtop: "Trên",
  vtop_tip: "Nhìn từ trên xuống: trái sang phải và gần ra xa",
  vfront: "Trước",
  vfront_tip: "Nhìn từ sau lưng người nghe: trái sang phải và thấp lên cao",
  settings: "Cài đặt",
  settings_tip: "Cài đặt: Độ bám, Mức nghe, Ẩn dưới, Giao diện và Ngôn ngữ",
  list: "Danh sách",
  list_tip: "Danh sách: bảng bên phải, phần đang chọn và danh sách các phần",
  about: "Giới thiệu",
  about_tip: "Giới thiệu: sân khấu cho thấy gì, và giấy phép",

  // dòng dưới thanh trên cùng
  more: "Xem thêm",
  more_tip: "Toàn bộ thông báo",
  hide: "Ẩn",
  show: "Hiện",
  notice_hide_tip: "Ẩn thông báo này cho tới khi nó xảy ra lần nữa",
  n_proc_line: "Khâu xử lý sau các Node đổi mức theo cách Stage không theo được: các phần được vẽ mờ.",
  n_nonode_line: "Phần lớn bản mix không đến từ Node nào: các phần được vẽ mờ.",
  n_low_line: (pct) => `Các Node chỉ giải thích được ${pct} % bản mix.`,
  n_nonode: "Phần lớn bản mix không đến từ Node nào: một track không có Node, tiếng ồn, hoặc một hiệu ứng thay đổi theo thời gian, như reverb có điều biến hay doubler. " +
    "Các phần được vẽ mờ, là chưa chắc. Hãy đặt một Node cuối cùng trên mỗi track bạn muốn có trên sân khấu.",
  n_low: (pct) => `Các Node chỉ giải thích được ${pct} % bản mix. Phần còn lại là âm thanh không thuộc Node nào: một track không có Node, tiếng ồn, ` +
    "hoặc một hiệu ứng thay đổi theo thời gian, như reverb có điều biến hay doubler. Hãy đặt một Node cuối cùng trên mỗi track bạn muốn có trên sân khấu. " +
    "Những phần phép phân tích chưa khớp được cũng làm con số thấp đi một lúc sau khi chúng bắt đầu: hai phần nghe gần giống nhau bắt đầu cùng lúc có thể mất 20 s hoặc hơn.",
  proc_tap: "Khâu xử lý sau các Node và trước Stage đổi mức của các phần theo cách Stage không theo được, như compressor hay xử lý động khác " +
    "trên một bus đứng sau các Node của nó. Một return reverb hay delay không có Node cũng có thể trông như vậy. Các phần được vẽ mờ, là chưa chắc. " +
    "Khâu xử lý của chính master thì vẫn được theo, qua Node đặt là After master. Nếu một return chưa có Node, hãy đặt một Node cuối cùng trên nó và đánh dấu là Return.",
  proc_notap: "Khâu xử lý sau các Node đổi mức của các phần theo cách Stage không theo được, như compressor, limiter hay tape sau chúng, trên master hoặc trên một bus. " +
    "Một return reverb hay delay không có Node cũng có thể trông như vậy. Các phần được vẽ mờ, là chưa chắc. Nếu nó nằm trên master, hãy đặt Stage đầu tiên trên master, " +
    "trước nó, và một Node cuối cùng trên master đặt là After master: khi đó các phần được cho thấy như khi nghe sau nó. Nếu một return chưa có Node, hãy đặt một Node cuối cùng trên nó và đánh dấu là Return.",
  line_rendering: "Sân khấu sẽ trở lại khi host phát tiếp.",
  line_ownclock: "Host đang phát ở tốc độ khác: không căn được bản mix, các phần được cho thấy như trên track riêng.",
  line_mix: (asHeard, where, width, hearing, centre) => `Bản mix${asHeard ? " khi nghe" : ""}: ${where}, rộng ${width} %, tâm ${hearing ? "nghe" : "phổ"} ${centre}`,
  centre: "giữa",
  centred: "ở giữa",
  band: (lo, hi) => `${lo} đến ${hi}`,
  cost_line: (us, sh, ev, d, mv, page) => `phân tích ${us} µs một bước · độ lệch thời gian của bản mix ${sh} mẫu rms · bộ dò ${ev}${["", " (xử lý)", " (không Node)"][d] || ""}` +
    `${mv === null ? "" : ` · xử lý master đổi gain tới ${mv} dB một khung`} · trang ${page} ms một khung`,

  // Cài đặt
  response: "Độ bám",
  fast: "Nhanh",
  rfast_tip: "Trái, phải và độ rộng theo 0,25 s gần nhất; độ cao và mức theo 0,5 s",
  normal: "Vừa",
  rnormal_tip: "Trái, phải và độ rộng theo 0,5 s gần nhất; độ cao và mức theo 1 s",
  slow: "Chậm",
  rslow_tip: "Trái, phải và độ rộng theo 1 s gần nhất; độ cao và mức theo 2 s",
  response_hint: "Các phần bám theo nhạc nhanh đến đâu. Nhanh theo từng nốt và từng câu; Chậm giữ các phần ổn định hơn.",
  listening: "Mức nghe",
  listening_aria: "Mức nghe",
  quiet: "Nhỏ",
  lquiet_tip: "Pink noise ở -20 dBFS trong một kênh, nghe ở 73 dB SPL từ loa của nó",
  lnormal_tip: "Pink noise ở -20 dBFS trong một kênh, nghe ở 83 dB SPL từ loa của nó, mức phòng thu thường dùng",
  loud: "To",
  lloud_tip: "Pink noise ở -20 dBFS trong một kênh, nghe ở 93 dB SPL từ loa của nó",
  listening_hint: "Bạn nghe to đến đâu, cho độ cao theo Thính giác: mức càng lớn, tai càng nghe rõ âm trầm và âm cao. Vừa là mức phòng thu thường dùng, " +
    "pink noise ở -20 dBFS nghe ở 83 dB SPL từ mỗi loa; Nhỏ thấp hơn 10 dB, To cao hơn 10 dB.",
  hide_under: "Ẩn dưới",
  hide_under_hint: "Các phần nhỏ hơn phần to nhất quá mức này không được vẽ, để tiếng ồn nền và tiếng lọt micro không lên sân khấu.",
  floor_now: (n) => `Hiện có ${n} phần không được vẽ.`,
  theme: "Giao diện",
  dark: "Tối",
  tdark_tip: "Chữ sáng trên nền ô liu tối",
  light: "Sáng",
  tlight_tip: "Chữ tối trên nền ngà sáng",
  black: "Thuần Đen",
  tblack_tip: "Chữ sáng trên nền đen thuần",
  white: "Thuần Trắng",
  twhite_tip: "Chữ tối trên nền trắng thuần",
  tsystem_tip: "Tối hoặc Sáng theo thiết lập ứng dụng của Windows",
  theme_hint: "Màu của cửa sổ. Windows theo thiết lập cho ứng dụng trong Windows.",
  language: "Ngôn ngữ",
  gsystem_tip: "Tiếng Việt khi ngôn ngữ hiển thị của Windows là tiếng Việt, ngược lại là tiếng Anh",
  language_hint: "Ngôn ngữ của cửa sổ. Windows theo ngôn ngữ hiển thị của Windows.",

  // chú giải và chữ trên sân khấu
  key: "Chú giải",
  key1: "Gần và to: to hơn trong bản mix. Phần nhỏ thì mờ hơn.",
  key2: "Kéo dãn ngang: một phần rộng.",
  key3: "Viền: một bus hoặc một return.",
  key4: "Mờ: chưa chắc, hoặc còn đang đo. Chi tiết của nó nói lý do.",
  key_height_hearing: "Độ cao: nơi bạn nghe thấy nó. Tai bạn ở 3 kHz.",
  key_height_signal: "Độ cao: tâm phổ. Tai bạn ở 3 kHz.",
  g_ear: "3 kHz, tầm tai",
  g_you: "bạn",
  g_mix: "0 dB, bản mix",

  // dấu của một phần: dấu ngắn, và lý do
  mk_bus: "bus",
  mk_return: "return",
  mk_after: "sau master",
  mk_mixq: "mix?",
  mk_busq: "bus?",
  mk_own: "riêng",
  mk_measuring: "đang đo",
  mk_lesssure: "chưa chắc",
  mk_silent: "im lặng",
  mk_antiphase: "ngược pha",
  mk_ownclock: "đồng hồ riêng",
  why_bus: "đánh dấu là bus: nó mang các phần khác, vẽ bằng viền",
  why_return: "đánh dấu là return (đường trả về của một hiệu ứng): vẽ bằng viền",
  why_after: "đặt là sau xử lý master: bản mix khi nghe, không phải một phần, nên không được vẽ",
  why_mixq: "nó chứa cả bản mix, như một Node cuối cùng trên master. Bấm vào nó để cho biết nó là gì",
  why_busq: "các phần khác giải thích được toàn bộ nó: có vẻ nó mang các phần đó. Bấm vào nó để cho biết nó là gì",
  why_own: "chưa được ước lượng: vẽ mờ, như khi nghe trên track riêng, trước fader và pan",
  why_measuring: "phép phân tích còn đang chốt phần này (nó vừa bắt đầu, Node sau xử lý master vừa xuất hiện, mức của nó đang đổi, " +
    "hoặc trong vài giây vừa qua bản mix có dấu hiệu của khâu xử lý Stage không theo được): vẽ mờ cho tới khi mức của nó giữ trong khoảng 0,5 dB suốt 2 s",
  why_processing: "khâu xử lý sau các Node đổi mức của các phần theo cách Stage không theo được, như compressor, limiter hay tape sau chúng; " +
    "một return reverb hay delay không có Node cũng có thể trông như vậy",
  why_nonode: "phần lớn bản mix không đến từ Node nào, và phép phân tích có thể nhầm một phần trong đó là của phần này",
  why_unfollowed: "bản mix có những thay đổi mức hoặc âm thanh mà Stage không theo được",
  why_shared: "một phần khác nghe gần như giống hệt, nên các con số của nó dựa vào cách một bản mix thường được làm nhiều hơn là vào âm thanh",
  why_unexplained: "các Node giải thích được dưới 95 % bản mix ở chỗ nó vang lên (ô Giải thích được, ở trên): ở đó có âm thanh không thuộc Node nào, " +
    "hoặc phép phân tích chưa khớp được nó, như khi hai phần nghe gần giống nhau bắt đầu cùng lúc",
  why_quiet: "phần lớn nó nằm ở chỗ phần còn lại của bản mix to hơn nhiều, nên mức của nó ở đó khó đọc chính xác",
  why_silent: "lúc này không nghe thấy gì từ nó: nó lùi ra sau và mờ dần",
  why_antiphase: "kênh trái và phải của nó ngược pha: nghe rộng hơn cả hai loa, và triệt tiêu nhau khi nghe mono",
  why_ownclock: "vị trí phát của host không đi theo âm thanh (tốc độ phát khác 1): nó tự đếm, và không được dùng để căn với bản mix",

  // trình sửa
  edit_aria: "Tên, màu và vai trò của phần đang chọn",
  name: "Tên",
  name_tip: "Tên của phần. Để trống: tên track, như host đặt",
  e_none: "Chọn một phần để đặt tên",
  colour_tip: "Màu của phần",
  track_colour: "track",
  track_colour_tip: "Màu của track",
  hide_part_tip: "Phần bị ẩn rời sân khấu và nằm chờ trong danh sách",
  role: "Vai trò",
  role_part: "Phần",
  role_part_tip: "Một nhạc cụ hoặc giọng riêng",
  role_bus: "Bus",
  role_bus_tip: "Một bus: nó mang các phần khác",
  role_return: "Return",
  role_return_tip: "Một return: đường trả về của một hiệu ứng",
  role_after: "After master",
  role_after_tip: "Sau xử lý master: một Node cuối cùng trên master, sau mọi compressor, limiter hay tape. Không phải một phần: khi đó sân khấu cho thấy các phần như khi nghe sau nó",
  ask_after: "Phần này chứa cả bản mix, như một Node cuối cùng trên master. Nó có nằm sau xử lý master không? Cho tới khi bạn trả lời, nó được để ngoài phép ước lượng.",
  ask_after_after_tip: "Nó nằm cuối cùng trên master, sau mọi compressor, limiter hay tape: khi đó sân khấu cho thấy các phần như khi nghe sau nó",
  ask_bus: "Phần này trông như một bus: các phần khác giải thích được toàn bộ nó. Cho tới khi bạn trả lời, nó được để ngoài phép ước lượng.",
  ask_bus_tip: "Đánh dấu là bus: nó mang các phần khác",
  ask_mark_bus: "Đánh dấu là bus",
  ask_part: "Đây là một phần",
  ask_part_tip: "Nó là một nhạc cụ hoặc giọng riêng: phép phân tích sẽ không coi nó là bus",
  ask_part_after_tip: "Nó là một nhạc cụ hoặc giọng riêng: phép phân tích sẽ không hỏi về nó nữa",

  // các con số
  detail_aria: "Các con số của phần",
  d_none: "Chưa chọn phần nào",
  d_hint: "Bấm vào một phần trên sân khấu hoặc trong danh sách để xem các con số của nó, và để đặt tên, đổi màu, đánh dấu là bus hay return, hoặc ẩn nó.",
  d_notyet: "Chưa nghe thấy.",
  st_notyet: "chưa nghe thấy",
  st_last: "lần nghe cuối",
  f_at: "Nghe ở",
  f_width: "Độ rộng",
  f_level: "Mức",
  f_heardc: "Tâm nghe",
  f_specc: "Tâm phổ",
  f_loud: "Độ to",
  f_out: "Nghe tách",
  heardout_tip: "Mức của nó cao hơn bao nhiêu so với điểm mà người nghe trung bình không còn nhận ra một nhạc cụ trong bản mix",
  f_conf: "Độ tin cậy",
  sure_tip: "Các con số của nó dựa trên chính bản mix đến đâu. Thấp hơn khi một phần khác nghe gần như giống hệt, hoặc khi ít âm thanh của nó tới được bản mix: " +
    "khi đó phép phân tích dựa vào cách một bản mix thường được làm (một fader, một pan và cùng một chuỗi cho mọi phần) hơn là vào âm thanh.",
  f_expl: "Giải thích được",
  expl_tip: "Các Node giải thích được bao nhiêu phần trăm bản mix ở chỗ phần này vang lên",
  never: "không bao giờ",
  oct_aria: "Độ to theo dải quãng tám, và mỗi dải cao hơn hay thấp hơn những gì phần còn lại của bản mix che bao nhiêu (dB)",
  oct_tip: (oct, sone, margin, over, uns) => `Dải ${oct}: ${sone === undefined ? "không có gì" : sone === null ? "dưới 0,05 sone" : sone}` +
    (margin !== null ? `, ${over ? "trên" : "dưới"} ngưỡng mà phần còn lại của bản mix đặt ra ${margin} dB` : "") +
    (uns ? ". Mức của nó ở đây chưa chắc: nó nằm thấp hơn nhiều so với phần còn lại của bản mix ở đây" : ""),
  listen_normal: "Vừa",
  listen_quiet: "Nhỏ",
  listen_loud: "To",
  hear_note: (where, fading, listen, lo, hi, hint) => ({
    after_mix: "Độ to của bản mix khi nghe, sau xử lý master",
    own: "Độ to như trên track riêng của nó",
    after: "Độ to ở mức của nó khi nghe, sau xử lý master",
    after_less: "Độ to ở mức của nó khi nghe, sau xử lý master, chưa chắc",
    before: "Độ to ở mức của nó tại Stage, trước xử lý master",
  }[where]) + `${fading ? ", lúc nghe lần cuối" : ""}, ở mức nghe ${listen}. Một nửa độ to nằm giữa ${lo} và ${hi}.` +
    (hint ? " Nếu sau Stage có limiter hay khâu tăng mức khác, hãy đặt Mức nghe theo độ to bạn nghe bản mix." : ""),
  cover_noplace: "Không tính được những gì che nó: các khung của nó không khớp với của bản mix.",
  cover_working: "Đang tính những gì che nó (khoảng một giây âm thanh của nó).",
  out_never: "Phần còn lại của bản mix che toàn bộ nó, ở mọi mức gần với mức của nó.",
  out_over: (v) => `Nghe tách: ${v} dB trên điểm mà người nghe trung bình không còn nhận ra một nhạc cụ trong bản mix.`,
  out_under: (v) => `Nghe tách: ${v} dB, dưới điểm mà người nghe trung bình nhận ra một nhạc cụ trong bản mix: phần lớn người nghe sẽ không nghe nó như một phần riêng.`,
  out_tip: "Từ một bài kiểm tra trên 656 người nghe (Hake và cộng sự 2023, bài kiểm tra phân tích cảnh âm nhạc): 0 dB là điểm mà người nghe trung bình " +
    "không còn nhận ra một nhạc cụ trong bản mix; mỗi người lệch khỏi điểm đó vài dB về hai phía",
  cover_part: (name, pct, withIt) => `${name} ${pct} %${withIt ? " (một phần là cùng âm thanh)" : ""}`,
  covered_by: (list) => `Bị che nhiều nhất bởi ${list}.`,
  covered_none: "Không phần riêng lẻ nào che nó nhiều: thứ che nó trải ra trên nhiều phần.",
  cover_tip: "Trong những gì che nó ở chỗ phần còn lại của bản mix chiếm phần lớn độ to của nó, tỷ lệ mỗi phần đóng góp. Những gì đi cùng nó trong bản mix " +
    "(các micro khác của nó, các bản double của nó, các bus nó đi qua) được nghe cùng với nó, không bao giờ tính là che nó; một phần có một phần là cùng âm thanh " +
    "(một micro khác trên cùng nhạc cụ, hoặc phần bị tiếng lọt của nó lấp vào) chỉ che nó bằng phần âm thanh còn lại",
  share_tip: "Các phần nghe gần như giống hệt nhau, như một bản double, một bản sao hay hai micro trên cùng nhạc cụ, chỉ được phân biệt qua chút khác biệt giữa chúng",
  share_note: (name) => `Chung âm thanh với ${name}: hai phần nghe gần như giống hệt trong bản mix, nên cách chia mức giữa chúng kém chắc hơn mức của cả hai cộng lại.`,
  after_inuse: "Sau xử lý master: bản mix khi nghe, không phải một phần. Sân khấu cho thấy mọi phần như khi nghe sau nó; các con số của nó ở đây là của bản mix khi nghe, mức của nó so với bản mix tại Stage.",
  after_added: (share, bands) => ` Khâu xử lý master thêm vào (âm thanh không gain nào giải thích được: bão hoà, tiếng ồn): ${share}${bands ? `, nhiều nhất ở ${bands}` : ""}.`,
  after_other: (name) => `Đặt là sau xử lý master, nhưng không được dùng: ${name} đang được dùng. Chỉ một Node được dùng như vậy.`,
  after_notyet: "Đặt là sau xử lý master, chưa được dùng: nó được dùng khi đã nghe thấy cùng bản mix. Nó phải nằm cuối cùng trên master, sau mọi compressor, limiter hay tape.",
  inmix_est: (where) => "Trong bản mix: sau fader, pan và độ rộng của nó, các bus nó đi qua và các hiệu ứng trên đường tới master" +
    (where === "after" ? ", và khâu xử lý master: như khi nghe" : where === "after_less" ? ", và khâu xử lý master: như khi nghe, chưa chắc" : ", trước xử lý master") +
    ", theo ước lượng từ bản mix.",
  inmix_bus: "Một bus: vẽ như khi nghe trên track riêng của nó (phép ước lượng bỏ qua các bus).",
  inmix_ask: "Riêng: như khi nghe trên track riêng của nó, cho tới khi bạn cho biết nó là gì (ở trên).",
  inmix_own: "Riêng: chưa được ước lượng, nên được vẽ như khi nghe trên track riêng, trước fader và pan.",
  dbg_lag: (lag, known, peak, offset) => `độ trễ so với bản mix ${lag} mẫu${known ? "" : " (chưa biết)"}, đỉnh ${peak}, offset ${offset}`,
  dev_show: "Hiện chi tiết phân tích",
  dev_hide: "Ẩn chi tiết phân tích",

  // danh sách
  list_aria: "Các phần",
  order: "Thứ tự",
  order_track: "Track",
  order_track_tip: "Theo thứ tự track của host: một hàng không bao giờ nhảy chỗ",
  order_level: "Gần nhất",
  order_level_tip: "Gần nhất trước: theo mức trong bản mix, như trên sân khấu, xếp lại mỗi giây",
  col_num_track_tip: "Số thứ tự của track trong host",
  col_num_level_tip: "Gần nhất trước, theo mức trong bản mix",
  col_part: "Phần",
  col_part_tip: "Phần (Node của nó), theo màu của nó trên sân khấu",
  col_lr: "L/R",
  col_lr_tip: "Trái hay phải: lệch về một loa bao xa. 100 % là ngay tại loa; hơn nữa là vượt ra ngoài loa",
  col_level: "Mức",
  col_level_tip: "Mức trong bản mix: phần đó so với cả bản mix, tính bằng dB (to hơn là gần hơn). Thanh chạy từ -40 dB đến 0 dB",
  col_centre: "Tâm",
  col_centre_hearing_tip: "Tâm nghe: nơi tai nghe thấy nó, tâm độ to của nó ở mức của nó trong bản mix, và vì thế nó được vẽ cao đến đâu",
  col_centre_signal_tip: "Tâm phổ: nơi âm thanh của nó nằm theo tần số, và vì thế nó được vẽ cao đến đâu",
  col_width: "Rộng",
  col_width_tip: "Rộng đến đâu: 0 % là một điểm, 100 % là từ loa này sang loa kia",
  mix_row: "Bản mix",
  mix_row_heard: "Bản mix khi nghe",
  mix_row_tip: "Cả bản mix tại Stage, trước mọi khâu xử lý sau nó, để so sánh: các mức bên dưới là so với nó",
  mix_row_heard_tip: "Cả bản mix khi nghe, sau xử lý master, để so sánh: các mức bên dưới là so với nó",
  head_buses: "Bus và return: chúng mang các phần khác",
  head_after: "Sau xử lý master: bản mix khi nghe, mức của nó so với bản mix tại Stage",
  head_hidden: (db) => `Không vẽ: nhỏ hơn phần to nhất quá ${db} dB`,
  head_silent: "Đang im lặng: như lần nghe cuối",
  head_notyet: "Chưa nghe thấy",
  head_yours: "Bạn đã ẩn",
  why_row_hidden: (db) => `Không vẽ: nhỏ hơn phần to nhất quá ${db} dB`,
  why_row_after: "Sau xử lý master: bản mix khi nghe, không phải một phần, nên không được vẽ",
  why_row_silent: "Đang im lặng: các con số của nó lúc nghe lần cuối",
  why_row_notyet: "Chưa nghe thấy từ khi cửa sổ này mở",
  why_row_yours: "Bạn đã ẩn: bấm vào nó, rồi Hiện, để đưa nó trở lại sân khấu",
  rename_tip: "Bấm đúp vào tên để đổi tên",
  list_empty: "Chưa có Node nào: đặt MixDome Node lên các track để liệt kê chúng ở đây.",

  // Giới thiệu
  about_html: `<h2>MixDome</h2>
  <p>MixDome vẽ chỗ mỗi phần trong bản mix của bạn đang đứng, trong lúc bản mix phát. Mỗi track có MixDome Node là một hình trên sân khấu:</p>
  <ul>
    <li><b>Trái hay phải</b>: nơi bạn nghe thấy nó. Hai loa đứng ở 30° mỗi bên.</li>
    <li><b>Thấp hay cao</b>: từ 20 Hz ở sàn tới 20 kHz ở đỉnh, theo nút chuyển trên thanh trên cùng. <b>Thính giác</b>, lựa chọn mặc định: nơi tai bạn nghe thấy phần đó, tâm độ to của nó ở mức của nó trong bản mix, sau độ nhạy của tai với từng tần số và cách âm thanh lan trong tai. <b>Tín hiệu</b>: tâm phổ của nó, điểm giữa công suất theo tần số. Tai bạn và tweeter của hai loa ở 3 kHz, nơi tai nhạy nhất.</li>
    <li><b>Gần và to</b>: mức của nó so với cả bản mix. Các vòng trên sàn đánh dấu 0, −10, −20 và −30 dB. Phần nhỏ hơn cũng được vẽ mờ hơn.</li>
    <li><b>Kéo dãn ngang</b>: rộng, khi kênh trái và kênh phải của nó ít điểm chung.</li>
  </ul>
  <p>Mỗi phần được vẽ ở chỗ bản mix đặt nó: sau fader, pan và độ rộng của nó, các bus nó đi qua và các hiệu ứng trên đường tới master, như EQ hay bộ mở rộng stereo. MixDome tính ra điều này bằng cách so các phần với bản mix, không đọc routing của host. Trong khoảng giây đầu, nó vẽ một phần như khi nghe trên track riêng và đánh dấu "riêng". Con số trên thanh trên cùng cho biết các Node giải thích được bao nhiêu phần trăm bản mix; phần còn lại là âm thanh không thuộc Node nào, như một track không có Node, tiếng ồn, hay reverb có điều biến hoặc doubler.</p>
  <p>Chi tiết của một phần còn cho biết độ tin cậy: các con số của nó dựa trên chính bản mix đến đâu. Độ tin cậy thấp hơn khi ít âm thanh của phần đó tới được bản mix, hoặc khi một phần khác nghe gần như giống hệt, như một bản double hay micro thứ hai trên cùng nhạc cụ. Khi đó chi tiết nêu tên phần kia: mức của hai phần cộng lại là chắc, còn cách chia mức giữa chúng thì kém chắc hơn.</p>
  <p>Đặt một Node cuối cùng trên mỗi track bạn muốn có trên sân khấu, và Stage đầu tiên trên master, trước mọi compressor, limiter hay hiệu ứng tape, hoặc đầu tiên trên bus premaster chứa chúng. Để xem các phần như khi nghe sau khâu xử lý đó, đặt thêm một Node cuối cùng trên master, sau mọi thứ, và chọn <b>After master</b>: khi đó Stage đưa mỗi phần đi qua những gì khâu xử lý làm với bản mix. Các phần sẽ hiện trễ một chút, bằng độ trễ của khâu xử lý (khoảng một phần ba giây trong REAPER sau một chuỗi mastering). Thanh trên cùng nêu điểm mà sân khấu đang cho thấy: khi nghe, sau xử lý master; trước xử lý master; hoặc sau khâu xử lý Stage không theo được, khi một compressor, limiter hay tape sau các Node đổi mức theo cách Stage không theo được. Node trên một bus hay group track cần được đánh dấu là bus (bấm vào nó, rồi Bus), nếu không các phần đi qua nó sẽ bị đọc nhỏ hơn nhiều. Khi MixDome thấy một phần mà các phần khác giải thích được, nó hỏi đó có phải bus không; khi thấy một Node chứa cả bản mix, nó hỏi đó có phải After master không.</p>
  <p>Một phần chỉ được vẽ đậm khi các con số của nó chắc chắn: đã được đo vài giây và giữ ổn định, độ tin cậy cao, các Node giải thích được gần hết bản mix ở chỗ nó vang lên, và không có gì sau các Node đổi mức theo cách Stage không theo được. Nếu không, nó được vẽ mờ và đánh dấu "đang đo" hoặc "chưa chắc", và chi tiết của nó nói lý do; các con số vẫn còn đó, được đánh dấu chưa chắc. Sau khi Stage khởi động hoặc được dời chỗ, các phần ở trạng thái đang đo trong vài giây. Nếu Stage được dời về trước khâu xử lý mà trước đó nó đứng sau, các phần có thể chưa chắc trong khoảng 40 giây phát.</p>
  <p>Thính giác theo mô hình độ to của Moore và Glasberg, mô hình đứng sau ISO 532-2. Độ cao là chỗ âm thanh riêng của phần đó nằm; những gì phần còn lại của bản mix che không làm nó dịch chuyển. Bấm vào một phần, hoặc trỏ vào nó, để xem độ to tính bằng sone (đơn vị độ to: 2 sone nghe to gấp đôi 1 sone), độ to theo từng quãng tám, và những gì che nó: theo từng quãng tám, nó cao hơn hay thấp hơn ngưỡng mà phần còn lại của bản mix đặt ra bao nhiêu (che lấp theo Moore, Glasberg và Baer), màu xám ở chỗ nó nằm dưới ngưỡng; nó có được nghe tách ra không; và những phần nào che nó nhiều nhất. Nghe tách so mức của nó với điểm mà người nghe trung bình không còn nhận ra một nhạc cụ trong bản mix, theo một bài kiểm tra trên 656 người nghe (Hake và cộng sự 2023): 0 dB là điểm đó, và mỗi người lệch khỏi điểm đó vài dB về hai phía. Những gì đi cùng phần đó trong bản mix, như các micro khác của nó, các bản double và các bus nó đi qua, được nghe cùng với nó, không bao giờ tính là che nó; mỗi khoảnh khắc được tính theo độ to của phần đó lúc ấy, nên một tiếng trống được xét ở những cú đánh. Cho tới khi một phần được ước lượng, độ cao và độ to của nó là như trên track riêng. Ở chế độ Thính giác, phần đang chọn hoặc đang được trỏ còn hiện một thanh đứng mảnh phủ nửa giữa độ to của nó.</p>
  <p>Bấm vào một phần, trên sân khấu hoặc trong danh sách, để xem các con số và để đổi tên, đổi màu, đánh dấu là phần, bus hay return, hoặc ẩn nó. Bấm đúp vào một tên trong danh sách cũng đổi được tên. Danh sách giữ thứ tự track của host, nên một hàng không bao giờ nhảy chỗ; Gần nhất xếp theo mức trong bản mix, như trên sân khấu. Các thiết lập này được lưu cùng dự án, trong Node của từng phần; lệnh undo của host không hoàn tác chúng.</p>
  <p>Trong Cài đặt, Độ bám đặt tốc độ các phần theo nhạc. Vừa dùng nửa giây gần nhất cho trái, phải và độ rộng, và một giây gần nhất cho độ cao và mức; Nhanh giảm một nửa các thời gian này, Chậm tăng gấp đôi. Mức nghe đặt độ to bạn nghe, điều làm thay đổi những gì Thính giác nghe thấy. Ẩn dưới bỏ qua các phần nhỏ hơn nhiều so với phần to nhất, như tiếng ồn nền và tiếng lọt micro. Giao diện chọn màu: Tối, Sáng, Thuần Đen hoặc Thuần Trắng, hoặc Tối hay Sáng theo thiết lập của Windows. Ngôn ngữ chọn tiếng Anh hoặc tiếng Việt, hoặc theo ngôn ngữ hiển thị của Windows. Các thiết lập này, bảng bên phải, thứ tự danh sách và chú giải được giữ trên máy tính này, không lưu trong dự án.</p>
  <p>MixDome không bao giờ thay đổi âm thanh hay bản mix, và không gửi gì qua mạng.</p>
  <p class="fine">Copyright (C) 2026 VerkCoding. Cấp phép theo GNU Affero General Public License v3.0 only, không kèm bảo hành, với một quyền bổ sung cho bộ nạp WebView2 của Microsoft (xem README). Mã nguồn: github.com/VerkCoding/MixDome.</p>
  <p class="fine">Có kèm three.js r170 (giấy phép MIT, Copyright © 2010-2024 three.js authors), và trong plug-in có choc (giấy phép ISC, Tracktion Corporation) cùng bộ nạp WebView2 của Microsoft (giấy phép riêng của Microsoft).</p>`,
};

export const STRINGS = { en, vi };
