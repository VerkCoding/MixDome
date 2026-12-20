// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The link's memory, as every Node, the Stage and any tool see it (DESIGN.md section 5):
// a header page, the Stage's slot, the Nodes' slots, and the scene the Stage works out. Fixed sizes, never grown. Each slot has
// one writer for its records (the instance that owns it) and any number of readers; nothing
// in it is locked.
//
// A change of anything here is a new layout number, and so a new name for the memory: two
// builds with different layouts never share one.

#pragma once

#include "core/measure/records.h"

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace MixDome {

static_assert (std::atomic<uint64_t>::is_always_lock_free && std::atomic<uint32_t>::is_always_lock_free,
               "the link needs atomics that are plain memory");

inline constexpr uint64_t kLinkMagic = 0x4B4E494C444D584Dull; // "MXDMLINK"
inline constexpr uint64_t kLinkBeingMade = 1;
// 2: the scene block; 3: the viewer block; 4: the scene's time of writing and
// the window's time from it to the drawing; 5: what the host says of a part's
// track and what the user set for it, and the header's labels counter; 6: the
// Estimated layer in the scene, and the response setting in the header and the scene; 7: what the
// ear hears of each part in the scene (Hearing) and how the rest of the mix covers the part the
// window points at, and the listening level and that part in the header; 8: the share of the mix
// no Node explains and the size of its time shift in the scene, and per part its confidence and the
// part it shares its sound with; 9: the role "after the master's processing", and in the scene the
// tap in use, the detector, what the master's processing adds, and per part whether it is sure,
// why not, and its sure bands; 10: in each slot, the key of its instance's sound (core/link/sound.h); and
// the slots of Bus First and Bus Last; 11: in the scene what the sound itself says (core/stage/sound_scene):
// per part its bus and its doubt, and the buses; and a bus drawn as one shape among the settings
inline constexpr uint32_t kLinkLayout = 11;

inline constexpr uint32_t kNodeSlots = 512; // the Nodes', and the Bus Firsts' and Bus Lasts' among them
inline constexpr uint32_t kSlotCount = kNodeSlots + 1; // slot 0 is the Stage's
inline constexpr uint32_t kHopCells = 64;              // about 1.3 s of hops
inline constexpr uint32_t kFrameCells = 12;            // about 0.5 s of frames
inline constexpr uint32_t kLinkPage = 4096;

inline constexpr int64_t kStageQuietSeconds = 2; // no Stage heartbeat for that much audio: a Node goes idle
inline constexpr int64_t kNodeQuietSeconds = 5;  // no Node heartbeat for that much audio: "not running"

enum SlotKind : uint32_t
{
    kSlotNone = 0, // free, or claimed and not yet filled in: readers pass over it
    kSlotStage = 1,
    kSlotNode = 2,
    // At the start and at the end of a bus's own effects: what the bus hears and what it sends on.
    // Neither is a part of the mix.
    kSlotFirst = 3,
    kSlotLast = 4,
};

// Whether the scene has an entry for such a slot: the Stage's and the Nodes'.
inline constexpr bool kindOnStage (uint32_t kind) noexcept { return kind == kSlotStage || kind == kSlotNode; }

// The response setting: how long the windows of the Own layer are, and so the
// Estimated layer's, which takes the same. The user's way of looking, kept by the page per user;
// the Stage's window writes it into the header, the analysis reads it every step. A fresh link
// starts at normal (0); any other value is taken as normal.
enum Response : uint32_t
{
    kResponseNormal = 0, // X and width over 0.5 s, Y and Z over 1 s
    kResponseFast = 1,   // 0.25 s and 0.5 s
    kResponseSlow = 2,   // 1 s and 2 s
};

// The listening level for Hearing (core/hearing): pink noise at -20 dBFS RMS in one channel heard
// at this level from its speaker. The user's, kept by the page per user; the Stage's window writes
// it into the header as it does the response. Any other value is taken as normal.
enum Listening : uint32_t
{
    kListeningNormal = 0, // 83 dB SPL (the K-20 calibration)
    kListeningQuiet = 1,  // 73 dB SPL
    kListeningLoud = 2,   // 93 dB SPL
};
inline constexpr double listeningDb (uint32_t listening) noexcept
{
    return listening == kListeningQuiet ? 73.0 : listening == kListeningLoud ? 93.0 : 83.0;
}

struct LinkHeader
{
    std::atomic<uint64_t> magic; // 0 fresh, kLinkBeingMade, then kLinkMagic
    uint32_t layout;
    uint32_t headerBytes;
    uint32_t slotBytes;
    uint32_t slotCount;
    uint32_t hopCells;
    uint32_t frameCells;
    uint32_t hopRecordBytes;
    uint32_t frameRecordBytes;
    uint32_t dawPid;
    uint32_t reserved;
    std::atomic<uint64_t> labelsSeq; // goes up with every write of any slot's host labels or settings
    std::atomic<uint32_t> response;  // Response: the user's, from the Stage's window
    std::atomic<uint32_t> listening; // Listening: the user's, from the Stage's window
    std::atomic<uint32_t> focus;     // the slot whose masking the Stage's window shows, plus one (0: none)
};

// A part's name: UTF-8, ended by a zero byte, cut at a character's edge (labels.h).
inline constexpr uint32_t kNameBytes = 96;

// What the host says of a Node's track (VST3's channel context): written by the
// Node's processor, the only writer, behind the slot's hostSeq.
enum HostLabelFlags : uint32_t
{
    kHostName = 1u << 0,
    kHostColour = 1u << 1,
    kHostIndex = 1u << 2,
};

struct HostLabels
{
    uint32_t flags;   // HostLabelFlags: what the host gave
    uint32_t colour;  // 0xAARRGGBB as the host gave it
    int32_t index;    // the track's index in the host, from 1
    uint32_t reserved;
    char name[kNameBytes];
};

// What the user set for a part in the Stage's window, saved in the Node's state.
// Two writers, the Stage's window and the Node when its saved state is loaded, each on a UI
// thread, perhaps in two processes: the slot's settingsSeq is taken by compare-and-swap.
enum PartSetFlags : uint32_t
{
    kSetName = 1u << 0,
    kSetColour = 1u << 1,
    kSetRole = 1u << 2,
    kSetHidden = 1u << 3,
    kSetWhole = 1u << 4, // a bus (its Bus Last): drawn as one shape, its parts not; no value but this
};

enum PartRole : uint32_t
{
    kRolePart = 0,
    kRoleBus = 1,
    kRoleReturn = 2,
    kRoleAfter = 3, // a Node last on the master, after its processing: the tap (core/stage/tap.h)
};

struct PartSettings
{
    uint32_t flags;   // PartSetFlags: what the user set; the rest follows the host
    uint32_t colour;  // 0x00RRGGBB
    uint32_t role;    // PartRole
    uint32_t hidden;  // 0 or 1
    char name[kNameBytes];
};

// What the Stage's analysis sets for a Node, behind the slot's configSeq (one writer).
struct ConfigBlock
{
    int64_t frameOffset; // DESIGN 5.6: moves the Node's frame grid
    uint8_t reserved[376];
};

// A record with its sequence number. Record number n of a stream is written as: number
// 2n + 1, the record, number 2n + 2. A reader takes it only when it reads 2n + 2 before and
// after copying.
struct HopCell
{
    std::atomic<uint64_t> seq;
    HopRecord record;
};

struct FrameCell
{
    std::atomic<uint64_t> seq;
    FrameRecord record;
};

struct Slot
{
    std::atomic<uint64_t> owner;      // 0 free, else its instance's token
    std::atomic<uint64_t> generation; // goes up with every claim: a reader starts again
    std::atomic<uint64_t> heartbeat;  // goes up with every block its instance processes
    std::atomic<uint64_t> hopCount;   // hop records written since the claim
    std::atomic<uint64_t> frameCount; // frame records written since the claim
    std::atomic<uint64_t> idSeq;      // sequence number around id
    std::atomic<uint64_t> configSeq;  // sequence number around config
    std::atomic<uint64_t> processStart; // when the owner's process began
    std::atomic<uint32_t> pid;        // the owner's process
    std::atomic<uint32_t> kind;       // SlotKind: set last when claiming, cleared first when leaving
    uint8_t id[16];                   // the instance's identity, kept in its saved state
    std::atomic<uint64_t> hostSeq;    // sequence number around host
    HostLabels host;                  // what the host says of the track
    uint8_t reserved[48];
    ConfigBlock config;
    std::atomic<uint64_t> settingsSeq; // sequence number around settings, taken by compare-and-swap
    PartSettings settings;            // what the user set
    std::atomic<uint64_t> sound;      // the key of its instance's sound (core/link/sound.h), 0 while it keeps none
    HopCell hops[kHopCells];
    FrameCell frames[kFrameCells];
};

static_assert (offsetof (Slot, config) == 256, "the slot's first part is 256 bytes");
static_assert (offsetof (Slot, hops) == 768, "the slot's first part is 768 bytes, as in layouts 1 to 4");
static_assert (sizeof (HostLabels) == 112 && sizeof (PartSettings) == 112, "labels have no padding");
static_assert (sizeof (ConfigBlock) == 384 && sizeof (HopCell) == 72 && sizeof (FrameCell) == 8 + sizeof (FrameRecord), "cells have no padding");
static_assert (sizeof (LinkHeader) <= kLinkPage, "the header fits its page");

// Each slot begins on a page of its own, so writing one never touches another's pages.
inline constexpr uint32_t kSlotBytes = (static_cast<uint32_t> (sizeof (Slot)) + kLinkPage - 1) / kLinkPage * kLinkPage;

// The scene: what the Stage's analysis worked out, one entry per slot in use, written by the
// Stage's analysis thread behind one sequence number. Tests read it from outside
// (tools/link_dump --scene); the Stage's window gets the same inside the process.
enum SceneFlags : uint32_t
{
    kSceneStage = 1u << 0,    // the mix itself
    kSceneRunning = 1u << 1,  // its heartbeat moved lately
    kSceneSilent = 1u << 2,   // nothing sounded in its windows: it leaves the stage
    kSceneLagKnown = 1u << 3, // lag and lagPeak are a usable reading
    kSceneFree = 1u << 4,     // its timeline is its own count: left out of alignment
    kSceneEstimated = 1u << 5, // its layer is Estimated: ex, ey, ez, ew are where the mix puts it
    kSceneFoundBus = 1u << 6, // the analysis finds that other parts explain it: it looks like a bus
    kSceneInSolve = 1u << 7,  // the estimate takes it as a part of the mix (not a bus, found or marked)
    kSceneOffline = 1u << 8,  // its newest records were made while the host rendered (offline): the Stage
                              // passes them over, and the part is silent until it plays again
    kSceneTap = 1u << 9,      // the tap in use: the mix after the master's processing (role kRoleAfter)
    kSceneLooksAfter = 1u << 10, // the analysis finds it holds the whole mix, as a Node after the master's
                                 // processing would: left out of the estimate until the user says what it is
    kSceneSure = 1u << 11,    // its Estimated values are drawn as sure (why: 0)
    kSceneBySound = 1u << 12, // its Estimated values are worked out from the sound itself, not estimated
                              // (Scene::late seconds behind what is heard)
    kSceneWhole = 1u << 13,   // a whole bus as one part; its slot is its Bus Last's
    kSceneFolded = 1u << 14,  // in a bus that is drawn as one shape: itself not drawn
};

// Why a part in the estimate is not drawn as sure (ScenePart::why)
enum SceneWhy : uint32_t
{
    kWhyMeasuring = 1u << 0,  // being measured: the estimate has not settled on it (it began, the tap came,
                              // or a move of its own level is being followed)
    kWhyConfidence = 1u << 1, // other parts could take up some of its level (one shares much of its sound,
                              // or it lies far under them), or its answer leans on the shape of its whole path
    kWhyDetector = 1u << 2,   // what the mix makes of it is not followed closely enough: the answer misses it
                              // on frames it was not made from, or misses it by more and less from moment to
                              // moment (the detector's cause, Scene::detector, may say why)
    kWhyUnexplained = 1u << 4, // the Nodes do not explain enough of the mix where it sounds (its fit): sound
                              // from no Node in its bands, or an estimate not yet fitted to it
    // (1u << 3 is not in use)
    // and where the sound decides (kWayDecides), whyBus the bus it is about:
    kWhyNoPlace = 1u << 5,    // it, or whyBus on its way, is found in no bus and not in what the Stage hears
    kWhyNoLast = 1u << 6,     // whyBus has no Bus Last: what it does is not known
    kWhyBusStart = 1u << 7,   // whyBus hears more than its parts make up: one of them has no Node
    kWhyBusEnd = 1u << 8,     // what whyBus does to its parts is not followed closely enough
    kWhyBehind = 1u << 9,     // there was no time to work it out
    kWhyTwice = 1u << 10,     // it, or whyBus on its way, is heard in more than one bus: no one share is all of it
};

inline constexpr int kSceneOctaves = 10; // the Hearing strip's octave bands, 31.5 Hz to 16 kHz (core/hearing)
inline constexpr int kSceneCovers = 3;   // the parts named as covering the focus most
inline constexpr uint32_t kSceneNoSlot = 0xFFFFFFFFu;
inline constexpr float kSceneNoMargin = -1000.0f; // an octave band where the part has nothing to be heard

struct ScenePart
{
    uint32_t slot;
    uint32_t flags;         // SceneFlags
    int64_t hopEnd;         // timeline position after the newest hop of the short window
    int64_t frameEnd;       // timeline position after the newest frame of the long window
    int64_t offset;         // the frame offset the Stage has set for this Node
    double sumLL, sumRR, sumLR;         // the short window (0.5 s of hops at normal response)
    double pL, pR, mL, mR, kL, kR;      // the long window (1 s of frames at normal), summed over the bands
    uint32_t hops, frames;  // records in the two windows
    float x;                // Own: azimuth, degrees, + to the right
    float y;                // Own: centroid, Hz
    float z;                // Own: K-weighted level against the mix, dB
    float width;            // Own: (1 - correlation) x 100, percent
    float lag;              // the mix behind this Node at equal positions, samples
    float lagPeak;          // how clear that reading is (peak over the mean)
    // Estimated: the part as the mix has it, through the gains the analysis found
    float ex;               // azimuth, degrees (the short window)
    float ey;               // centroid, Hz (the long window)
    float ez;               // K-weighted level against the mix, dB (the long window)
    float ew;               // width, percent (the short window; a mono part's own)
    float fit;              // how much of the mix the parts explain where this one sounds, 0 to 1
    float confidence;       // how far ex to ew stand on the data rather than on the solve's pulls, 0 to 1
    double hpL, hpR, hpC;   // its heard plain powers over the long window, per side, and their cross
    double hkL, hkR;        // and K-weighted, per side
    // Hearing (core/hearing): the part on its own at its level in the mix (as the mix has it where
    // it is Estimated, else as sent), nothing masking it, over the long window, worked out four times a second
    float hy;               // where its loudness is centred on the ERB-number scale, Hz (0: none heard)
    float hyLow, hyHigh;    // where a quarter, and three quarters, of its loudness lie below, Hz
    float sone;             // its loudness, sones
    float octave[kSceneOctaves]; // its loudness per octave band, sones
    uint32_t sharesWith = kSceneNoSlot; // the part whose sound is nearly the same, when the split between the two is in doubt (kSceneNoSlot: none)
    uint32_t why;           // SceneWhy: why it is not drawn as sure (0 with kSceneSure)
    uint32_t sureBands;     // bit b: its band b (records.h) is sure (its level there within the share kept)
    // by the sound (core/stage/sound_scene)
    uint32_t bus = kSceneNoSlot;    // the bus it goes into: its Bus First's slot, 0 the master, kSceneNoSlot not found
    uint32_t whyBus = kSceneNoSlot; // the bus that why is about
    float doubt;            // how far off its level can be, dB (99: not known yet)
    uint32_t reserved;
};

// How the rest of the mix covers the part the window points at (the header's focus), worked out
// four times a second: the part as the mix has it, with what goes with it, against the rest
// (core/stage/analyzer.h).
enum SceneMaskingFlags : uint32_t
{
    kMaskingReady = 1u << 0,   // the values below are this part's
    kMaskingNoPlace = 1u << 1, // none can be worked out: the mix itself, or a part whose frames are not of the mix's shape
};

// What the sound itself has a say in (Scene::way).
enum SceneWay : uint32_t
{
    kWayEstimate = 0, // nothing: a Node after the master's processing is in use, or the Stage keeps no sound
    kWayAdds = 1,     // a part sure by the sound is shown so; the others as estimated
    kWayDecides = 2,  // there are Bus Firsts or Bus Lasts: what is not sure by the sound is not sure
};

enum SceneBusFlags : uint32_t
{
    kBusHeard = 1u << 0,   // it sounds now
    kBusNoLast = 1u << 1,  // its Bus First has no Bus Last on its channel
    kBusNoFirst = 1u << 2, // its Bus Last has no Bus First: taken for a part
    kBusMaster = 1u << 3,  // it ends at the Stage
    kBusOpen = 1u << 4,    // for some seconds it has heard more than its parts make up
    kBusWhole = 1u << 5,   // drawn as one shape (kSetWhole)
    kBusLost = 1u << 6,    // it sounds, and for some seconds its end is found in no bus and not in what the Stage hears
    kBusMoves = 1u << 7,   // for some seconds what its effects leave unexplained has looked like a delay or a filter that moves (tape wow and flutter, vibrato, a drift, an auto-filter)
};

struct SceneBus
{
    uint32_t first, last;   // the slots of its two ends (kSceneNoSlot: none; the master's last is the Stage's, and so is its first where it has none)
    uint32_t into;          // the bus it goes into, as ScenePart::bus
    uint32_t flags;         // SceneBusFlags
    float leftAtStart;      // the share of what it hears that its parts do not make up, 0 to 1
    float leftAtEnd;        // and of what it sends on that does not follow from what it hears
    uint32_t children;
    uint32_t reserved;
};
inline constexpr uint32_t kSceneBuses = 128; // more are not told

struct SceneMasking
{
    uint32_t slot;           // the part: the focus (kSceneNoSlot: none)
    uint32_t flags;          // SceneMaskingFlags
    float marginDb[kSceneOctaves]; // per octave band, how far it stands above (+) or under (-) the threshold the rest sets, dB (kSceneNoMargin: nothing of it)
    float heardOutDb;        // how far its level stands above (+) or under (-) where the average listener picks it out, dB (kSceneNoMargin: never)
    uint32_t coverWith;      // bit i: cover i has much of its sound in common with the part (another microphone of it, or its bleed)
    uint32_t coverSlot[kSceneCovers]; // the parts that cover it most where the rest takes most of its loudness (kSceneNoSlot: none)
    float coverShare[kSceneCovers];   // their shares of that cover, 0 to 1
};

struct Scene
{
    std::atomic<uint64_t> seq;   // odd while being written
    uint64_t number;             // scenes written so far
    double stepMicros;           // what the last analysis step took
    double stepMicrosMean;       // and the mean since the Stage began
    uint32_t parts;              // entries in use
    uint32_t writtenMicros;      // when it was written: sceneMicros () (core/link/scene_time.h)
    uint64_t solves;             // the estimate's solves so far
    uint32_t response;           // the Response its windows were taken with
    float unexplained;           // the share of the mix's power no Node explains, at the estimate's last solve, 0 to 1 (-1: none yet)
    float shift;                 // the mix's time shift after the Nodes over about its last second of frames (root mean square), samples
    uint32_t tapSlot;            // the tap in use (kSceneNoSlot: none; the values are then as the Stage's mix has them)
    uint32_t detector;           // DetectorCause (core/stage/detector.h): 0 quiet, 1 processing after the Nodes, 2 sound from no Node
    float evidence;              // the detector's evidence, 0 to 1
    float added;                 // the share of the tap's power the master's processing adds (its transfer leaves), 0 to 1
    float addedBand[kBands];     // the same per band (records.h)
    float movement[kBands];      // how fast the master's processing moves its gain, per band, dB from frame to frame
    uint32_t way;                // SceneWay
    float late;                  // seconds the values by the sound are behind what is heard
    uint32_t buses;              // entries of bus in use
    SceneMasking masking;        // the focus's
    SceneBus bus[kSceneBuses];
    ScenePart part[kSlotCount];
};

inline constexpr uint32_t kSceneBytes = (static_cast<uint32_t> (sizeof (Scene)) + kLinkPage - 1) / kLinkPage * kLinkPage;
inline constexpr size_t kSceneAt = static_cast<size_t> (kLinkPage) + static_cast<size_t> (kSlotCount) * kSlotBytes;

// The Stage's window: what its view did, written by
// the Stage's controller on its UI thread, read by tests (tools/link_dump --viewer). The analysis
// thread does not read it.
inline constexpr uint32_t kViewerLatencyBins = 64; // 1 ms each; the last holds everything longer
inline constexpr uint32_t kViewerReportBytes = 32768;

struct Viewer
{
    std::atomic<uint64_t> opened;    // windows made since the link was made
    std::atomic<uint64_t> closed;    // windows ended
    std::atomic<uint64_t> failed;    // windows whose browser could not be started
    std::atomic<uint64_t> ticks;     // timer ticks of open windows (none while closed)
    std::atomic<uint64_t> seen;      // new scenes the timer saw
    std::atomic<uint64_t> pushed;    // scenes handed to the page
    std::atomic<uint64_t> drawn;     // scenes the page said it drew
    std::atomic<uint64_t> unanswered; // scenes handed over and never acknowledged within 0.5 s
    std::atomic<uint64_t> lastDrawn; // the newest scene number drawn
    std::atomic<uint64_t> pushMicros; // the UI thread's time spent reading and handing scenes over, summed
    std::atomic<uint32_t> latency[kViewerLatencyBins];   // from the timer's first sight of a scene to its drawing
    std::atomic<uint32_t> fromWrite[kViewerLatencyBins]; // from the analysis's writing of a scene to its drawing
    std::atomic<uint64_t> reports;   // reports from the page
    std::atomic<uint64_t> partsChecked;   // parts in reports held against the scene that was handed over
    std::atomic<uint64_t> partsMismatched; // of them, values that came back different
    std::atomic<uint64_t> keysAsked;       // keys the host offered the view first (VST3 onKeyDown)
    std::atomic<uint64_t> keysTaken;       // of them, kept from the host: a name was being typed in the page
    std::atomic<uint64_t> labelsPushes;    // times the parts' labels went to the page
    std::atomic<uint64_t> labelsSeqPushed; // the header's labelsSeq they were read at
    std::atomic<uint64_t> reportSeq; // odd while the report is being written
    uint32_t reportBytes;
    uint32_t reserved;
    char report[kViewerReportBytes]; // the page's newest report (JSON), once a second
};

inline constexpr uint32_t kViewerBytes = (static_cast<uint32_t> (sizeof (Viewer)) + kLinkPage - 1) / kLinkPage * kLinkPage;
inline constexpr size_t kViewerAt = kSceneAt + kSceneBytes;
inline constexpr size_t kLinkBytes = kViewerAt + kViewerBytes;

} // namespace MixDome
