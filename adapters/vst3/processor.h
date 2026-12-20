// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The audio part of every plug-in. All pass the audio through untouched (32 or 64 bit, mono
// or stereo), report no latency and no tail, keep a versioned state (the bypass switch, the
// instance's identity and what the user set for the part), measure what passes (core/measure)
// and write the records into their slot of the DAW session's link (core/link), with what the
// host says of the track; and while a Stage listens they keep the last seconds of the sound itself
// in shared memory of their own (core/link/sound.h):
//   the Node takes one of the Nodes' slots, and measures sums only while no Stage listens;
//   the FX Return is a Node for an effect return: the same in every way, but marked a return from
//   the start (as if the user had chosen it in the window, which can still change it; a saved
//   project keeps what was chosen);
//   Bus First and Bus Last, at the start and the end of a bus's own effects, do as a Node does, in
//   slots that say which they are: the scene has no entry for them;
//   the Stage takes the Stage's slot; its heartbeat there is what the Nodes watch. It also
//   runs the analysis (core/stage) on a thread of its own, every 50 ms, from the moment it
//   has its slot until it gives it back.
// The slot is claimed when the instance is created; when it is made active it may take its slot
// over from an instance of this process that is not, or claim one again.
// An instance that gets no slot still passes the audio.

#pragma once

#include "core/link/link.h"
#include "core/link/slot_io.h"
#include "core/link/sound.h"
#include "core/measure/measurer.h"
#include "core/stage/analyzer.h"
#include "core/stage/sound_scene.h"

#include "public.sdk/source/vst/vstaudioeffect.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <thread>

namespace MixDome {

class Processor : public Steinberg::Vst::AudioEffect
{
public:
	Processor (SlotKind kind, const Steinberg::FUID& controllerClass, PartRole role = kRolePart);
	~Processor () SMTG_OVERRIDE;

	static Steinberg::FUnknown* createNode (void* /*context*/);
	static Steinberg::FUnknown* createReturn (void* /*context*/);
	static Steinberg::FUnknown* createFirst (void* /*context*/);
	static Steinberg::FUnknown* createLast (void* /*context*/);
	static Steinberg::FUnknown* createStage (void* /*context*/);

	Steinberg::tresult PLUGIN_API initialize (Steinberg::FUnknown* context) SMTG_OVERRIDE;
	Steinberg::tresult PLUGIN_API terminate () SMTG_OVERRIDE;
	Steinberg::tresult PLUGIN_API setBusArrangements (Steinberg::Vst::SpeakerArrangement* inputs,
	                                                  Steinberg::int32 numIns,
	                                                  Steinberg::Vst::SpeakerArrangement* outputs,
	                                                  Steinberg::int32 numOuts) SMTG_OVERRIDE;
	Steinberg::tresult PLUGIN_API canProcessSampleSize (Steinberg::int32 symbolicSampleSize) SMTG_OVERRIDE;
	Steinberg::tresult PLUGIN_API setupProcessing (Steinberg::Vst::ProcessSetup& setup) SMTG_OVERRIDE;
	Steinberg::tresult PLUGIN_API setActive (Steinberg::TBool state) SMTG_OVERRIDE;
	Steinberg::tresult PLUGIN_API process (Steinberg::Vst::ProcessData& data) SMTG_OVERRIDE;
	Steinberg::tresult PLUGIN_API setState (Steinberg::IBStream* state) SMTG_OVERRIDE;
	Steinberg::tresult PLUGIN_API getState (Steinberg::IBStream* state) SMTG_OVERRIDE;
	Steinberg::tresult PLUGIN_API notify (Steinberg::Vst::IMessage* message) SMTG_OVERRIDE;

private:
	void leaveLink () noexcept;
	void bindSlot (int index);
	void startAnalysis ();
	void stopAnalysis () noexcept;
	void claimOnActivation ();
	void keepSound () noexcept;

	const SlotKind kind;

	// Written by process() (the audio thread) and by setState() (any thread the host chooses).
	std::atomic<bool> bypass {false};

	// Prepared in setupProcessing() (the host is not processing then), used in process().
	Measurer measurer;

	// The link: attached and the slot claimed in initialize(), claimed again or taken over in
	// setActive(), given back in terminate(). process() only writes the slot while it
	// owns it and reads the Stage's heartbeat.
	std::shared_ptr<Link> link;
	int slotIndex = -1;
	Slot* mySlot = nullptr;
	Steinberg::uint64 token = 0;
	SlotWriter writer;
	const Slot* stageSlot = nullptr;
	Watch stageWatch;
	// The sound that passed, for the Stage's background work: its memory is made in setActive()
	// while this instance has a slot, which then holds its key. process() only writes it.
	SoundWriter sound;

	// The Stage's analysis: an ordinary thread that shares nothing with process() but the link.
	std::unique_ptr<SoundScene> soundScene; // what the sound itself says, for the analyzer
	std::unique_ptr<Analyzer> analyzer;
	std::thread analysis;
	std::atomic<bool> analysisStop {false};

	// The instance's identity, and what the user set as it was last loaded or saved:
	// never touched by process().
	// Under the same guard: the identity of a loaded state another instance held, to
	// take over when made active; whether the instance was ever active; what the host last said
	// of the track, for a slot claimed or taken over later.
	std::mutex idGuard;
	Steinberg::uint8 id[16] = {};
	PartSettings settings {};
	Steinberg::uint8 savedId[16] = {};
	bool wantSaved = false;
	bool wasActive = false;
	HostLabels labels {};
	bool haveLabels = false;
};

} // namespace MixDome
