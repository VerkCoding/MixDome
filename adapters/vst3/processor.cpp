// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "processor.h"

#include "ids.h"

#include "core/link/labels.h"
#include "core/link/os.h"
#include "core/measure/silence.h"

#include "base/source/fstreamer.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"

#include <chrono>
#include <cstring>

#if defined(_M_X64) || defined(__SSE2__)
#include <xmmintrin.h>
#define MIXDOME_HAS_MXCSR 1
#endif

using namespace Steinberg;

namespace MixDome {

Processor::Processor (SlotKind slotKind, const FUID& controllerClass, PartRole role) : kind (slotKind)
{
	setControllerClass (controllerClass);
	// a role from the start: what the user would set in the window (a loaded state replaces it)
	if (role != kRolePart)
	{
		settings.flags = kSetRole;
		settings.role = role;
	}
}

Processor::~Processor ()
{
	leaveLink (); // a host that never called terminate()
}

FUnknown* Processor::createNode (void*)
{
	return static_cast<Vst::IAudioProcessor*> (new Processor (kSlotNode, kNodeControllerUID));
}

FUnknown* Processor::createReturn (void*)
{
	return static_cast<Vst::IAudioProcessor*> (new Processor (kSlotNode, kReturnControllerUID, kRoleReturn));
}

FUnknown* Processor::createFirst (void*)
{
	return static_cast<Vst::IAudioProcessor*> (new Processor (kSlotFirst, kFirstControllerUID));
}

FUnknown* Processor::createLast (void*)
{
	return static_cast<Vst::IAudioProcessor*> (new Processor (kSlotLast, kLastControllerUID));
}

FUnknown* Processor::createStage (void*)
{
	return static_cast<Vst::IAudioProcessor*> (new Processor (kSlotStage, kStageControllerUID));
}

tresult PLUGIN_API Processor::initialize (FUnknown* context)
{
	const tresult result = AudioEffect::initialize (context);
	if (result != kResultOk)
		return result;
	addAudioInput (STR16 ("Input"), Vst::SpeakerArr::kStereo);
	addAudioOutput (STR16 ("Output"), Vst::SpeakerArr::kStereo);

	// The link. Without it (no memory to be had, another layout, no free slot, or a second
	// Stage in the session) the plug-in still passes the audio.
	try
	{
		Link::newId (id);
		token = Link::newToken ();
		link = Link::forThisDaw ();
		if (link)
		{
			const int got = kind == kSlotStage ? link->claimStage (token, id) : link->claimNode (token, id, kind);
			if (got >= 0)
			{
				bindSlot (got);
				// a role from the start, in the slot (a fresh slot holds no settings)
				if (settings.flags != 0)
					writeSettings (*link, static_cast<uint32> (got), settings);
			}
		}
	}
	catch (...)
	{
		stopAnalysis ();
		link.reset ();
		slotIndex = -1;
	}
	return kResultOk;
}

namespace {
// The Stages' analysis steps of this process, one at a time: when one Stage takes the Stage's
// slot over from another, the other's step under way ends before the new one's first.
std::mutex stageSteps;
} // namespace

// This instance's slot from now: claimed, or taken over.
void Processor::bindSlot (int index)
{
	slotIndex = index;
	mySlot = &link->slot (static_cast<uint32> (index));
	writer.bind (mySlot);
	stageSlot = &link->slot (0);
	if (kind == kSlotStage)
		startAnalysis ();
}

void Processor::startAnalysis ()
{
	stopAnalysis ();
	soundScene = std::make_unique<SoundScene> (*link);
	analyzer = std::make_unique<Analyzer> (*link);
	analyzer->use (soundScene.get ());
	analysisStop.store (false);
	soundScene->start (); // the work by the sound, on a thread of its own
	analysis = std::thread ([this] {
		// A step every 50 ms on the clock, not 50 ms of sleep after each step: a sleep ends on
		// the system timer's tick (15.6 ms on Windows unless some program asks for a finer one),
		// so sleeping 50 ms made 16 steps a second or 19.4 by what else ran. Each step
		// is due 50 ms after the last was due, so a late wake puts none of the steps after it
		// back; a step already due when the last ends runs at once, and when it is more than a
		// step behind the count starts again from it: never more than one step to catch up. The
		// sleep ends on its moment, not on the tick (core/link/os.h). It ends when the instance
		// leaves the link, or when another Stage of this process took the slot over.
		// Below normal priority: on a busy computer the host's threads and other programs come
		// first (the scene then comes later; the sound is never the analysis's to hold up).
		Os::lowerThisThread ();
		using Clock = std::chrono::steady_clock;
		constexpr auto kStep = std::chrono::milliseconds (50);
		Os::Sleeper sleeper;
		auto last = Clock::now ();
		auto due = last;
		while (!analysisStop.load (std::memory_order_acquire))
		{
			const auto now = Clock::now ();
			{
				const std::lock_guard<std::mutex> lock (stageSteps);
				if (!link->owns (0, token))
					break;
				try
				{
					analyzer->step (std::chrono::duration<double> (now - last).count ());
				}
				catch (...)
				{
				}
			}
			last = now;
			due += kStep;
			const auto after = Clock::now ();
			if (due + kStep < after)
				due = after;
			sleeper.until (due);
		}
		soundScene->stop ();
	});
}

void Processor::stopAnalysis () noexcept
{
	analysisStop.store (true, std::memory_order_release);
	if (analysis.joinable ())
		analysis.join ();
}

// Made active: a host may keep an instance it does not use. Fender Studio Pro keeps a
// song's plug-ins twice and makes the two sets active by turns, never ending the one it is not
// using until the song closes; the set it loads second loads its state while the first still
// holds the slots. So an instance made active takes its slot (the Stage's, or the Node slot
// carrying its identity) over from an instance of this process that is not active, with what
// the host said of the track and what the user set there; one whose slot was taken over so
// takes it back, or claims another. A copy of an active instance (a duplicated track) stays a
// copy, with an identity of its own.
void Processor::claimOnActivation ()
{
	if (!link)
		return;
	try
	{
		const std::lock_guard<std::mutex> lock (idGuard);
		if (slotIndex >= 0 && !link->owns (slotIndex, token))
		{
			// taken over while this instance was not active
			stopAnalysis ();
			writer.bind (nullptr);
			mySlot = nullptr;
			slotIndex = -1;
		}
		int taken = -1;
		bool claimed = false;
		if (kind == kSlotStage)
		{
			if (slotIndex < 0)
			{
				const int got = link->claimStage (token, id);
				if (got >= 0)
				{
					bindSlot (got);
					claimed = true;
				}
				else
					taken = link->takeOverStage (token, id);
			}
		}
		else
		{
			// its own slot back, or the slot carrying the identity its state was saved with (held by
			// another instance when it was loaded)
			if (slotIndex < 0 || wantSaved)
			{
				uint8 want[16];
				std::memcpy (want, wantSaved ? savedId : id, 16);
				taken = link->takeOverNode (token, want, kind);
				if (taken >= 0)
				{
					if (slotIndex >= 0)
						link->release (slotIndex, token);
					writer.bind (nullptr);
					mySlot = nullptr;
					slotIndex = -1;
					std::memcpy (id, want, 16);
				}
			}
			if (taken < 0 && slotIndex < 0)
			{
				const int got = link->claimNode (token, id, kind);
				if (got >= 0)
				{
					// a copy's identity is its own
					if (link->idHeldByAnother (got, id))
					{
						Link::newId (id);
						link->setId (got, id);
					}
					bindSlot (got);
					claimed = true;
				}
			}
		}
		wantSaved = false;
		wasActive = true;
		if (taken >= 0)
		{
			bindSlot (taken);
			// the slot is the same part's: what the window left there is the newest
			PartSettings there {};
			if (readSettings (*link, static_cast<uint32> (taken), there))
				settings = there;
			// what the host said of this instance's own track, if it said anything (a copy of an
			// instance made inactive sits on another track), else the slot's
			HostLabels said {};
			if (haveLabels)
				writeHostLabels (*link, static_cast<uint32> (taken), labels);
			else if (readHostLabels (*link, static_cast<uint32> (taken), said) && said.flags != 0)
			{
				labels = said;
				haveLabels = true;
			}
		}
		else if (claimed)
		{
			// a slot of its own again: what this instance holds goes there
			writeSettings (*link, static_cast<uint32> (slotIndex), settings);
			if (haveLabels)
				writeHostLabels (*link, static_cast<uint32> (slotIndex), labels);
		}
		if (slotIndex >= 0)
			link->setActive (slotIndex, token, true);
	}
	catch (...)
	{
	}
}

// The memory for this instance's sound, at the host's rate, and its key in the slot; none without
// a slot (nobody would find it). Without the memory the rest works as it does with it.
void Processor::keepSound () noexcept
{
	try
	{
		if (!mySlot)
			sound.close ();
		else
		{
			sound.make (processSetup.sampleRate);
			mySlot->sound.store (sound.key (), std::memory_order_release);
		}
	}
	catch (...)
	{
	}
}

void Processor::leaveLink () noexcept
{
	// the analysis ends before the slot it lives by is given back
	stopAnalysis ();
	analyzer.reset ();
	soundScene.reset ();
	if (link && slotIndex >= 0)
		link->release (slotIndex, token);
	writer.bind (nullptr);
	sound.close ();
	mySlot = nullptr;
	stageSlot = nullptr;
	slotIndex = -1;
	link.reset ();
}

tresult PLUGIN_API Processor::terminate ()
{
	leaveLink ();
	return AudioEffect::terminate ();
}

// One input and one output of the same layout, mono or stereo. Anything else is refused,
// and the host falls back to stereo.
tresult PLUGIN_API Processor::setBusArrangements (Vst::SpeakerArrangement* inputs, int32 numIns,
                                                  Vst::SpeakerArrangement* outputs, int32 numOuts)
{
	if (numIns == 1 && numOuts == 1 && inputs[0] == outputs[0] &&
	    (inputs[0] == Vst::SpeakerArr::kMono || inputs[0] == Vst::SpeakerArr::kStereo))
		return AudioEffect::setBusArrangements (inputs, numIns, outputs, numOuts);
	return kResultFalse;
}

tresult PLUGIN_API Processor::canProcessSampleSize (int32 symbolicSampleSize)
{
	return (symbolicSampleSize == Vst::kSample32 || symbolicSampleSize == Vst::kSample64) ? kResultTrue
	                                                                                      : kResultFalse;
}

// The host calls this before it starts processing, never while: memory may be taken here.
tresult PLUGIN_API Processor::setupProcessing (Vst::ProcessSetup& setup)
{
	const tresult result = AudioEffect::setupProcessing (setup);
	if (result != kResultOk)
		return result;
	measurer.prepare (setup.sampleRate); // an unusable rate leaves it unprepared: the audio still passes
	return kResultOk;
}

tresult PLUGIN_API Processor::setActive (TBool state)
{
	if (state)
	{
		measurer.reset ();
		stageWatch.forget ();
		claimOnActivation ();
		keepSound ();
	}
	else if (link)
	{
		const std::lock_guard<std::mutex> lock (idGuard);
		if (slotIndex >= 0)
			link->setActive (slotIndex, token, false);
	}
	return AudioEffect::setActive (state);
}

namespace {

// While measuring, numbers too small to matter are flushed to zero instead of slowing the
// processor down (denormals); the host's own setting is put back afterwards.
struct FlushDenormals
{
#if MIXDOME_HAS_MXCSR
	unsigned int saved;
	FlushDenormals () : saved (_mm_getcsr ()) { _mm_setcsr (saved | 0x8040u); } // FTZ and DAZ
	~FlushDenormals () { _mm_setcsr (saved); }
#endif
};

template <typename Sample>
void passThrough (Sample** in, Sample** out, int32 channels, int32 samples)
{
	for (int32 c = 0; c < channels; ++c)
		if (in[c] != out[c])
			std::memcpy (out[c], in[c], static_cast<size_t> (samples) * sizeof (Sample));
}

template <typename Sample>
void clear (Sample** out, int32 from, int32 channels, int32 samples)
{
	for (int32 c = from; c < channels; ++c)
		std::memset (out[c], 0, static_cast<size_t> (samples) * sizeof (Sample));
}

} // namespace

tresult PLUGIN_API Processor::process (Vst::ProcessData& data)
{
	if (data.inputParameterChanges)
	{
		const int32 count = data.inputParameterChanges->getParameterCount ();
		for (int32 i = 0; i < count; ++i)
		{
			Vst::IParamValueQueue* queue = data.inputParameterChanges->getParameterData (i);
			if (!queue || queue->getParameterId () != kBypassId)
				continue;
			int32 offset = 0;
			Vst::ParamValue value = 0;
			if (queue->getPointCount () > 0 &&
			    queue->getPoint (queue->getPointCount () - 1, offset, value) == kResultTrue)
				bypass.store (value > 0.5, std::memory_order_relaxed);
		}
	}

	if (data.numSamples <= 0 || data.numInputs < 1 || data.numOutputs < 1)
		return kResultOk;

	Vst::AudioBusBuffers& in = data.inputs[0];
	Vst::AudioBusBuffers& out = data.outputs[0];

	// Measure what comes in (it is what goes out), before the copy below, into our slot, while it
	// is ours (only an instance that is not active loses it, and a host processes none).
	if (writer.bound () && mySlot->owner.load (std::memory_order_relaxed) == token)
	{
		writer.beat ();

		// While the host renders to a file nobody looks at frames or sound (the analysis passes over both).
		const bool offline = data.processMode == Vst::kOffline;
		bool idle = offline;
		if (kind != kSlotStage)
		{
			// what the Stage set for this Node
			ConfigBlock config;
			if (writer.takeConfig (config))
				measurer.setFrameOffset (config.frameOffset);

			// is a Stage listening? No clock: this Node counts its own samples since the
			// Stage's heartbeat last moved.
			if (stageSlot->kind.load (std::memory_order_acquire) == kSlotStage && stageSlot->owner.load (std::memory_order_acquire) != 0)
			{
				stageWatch.look (stageSlot->heartbeat.load (std::memory_order_acquire), data.numSamples);
				idle = idle || stageWatch.quietFor (static_cast<double> (kStageQuietSeconds), processSetup.sampleRate);
			}
			else
			{
				stageWatch.forget ();
				idle = true;
			}
		}

		if (in.numChannels >= 1)
		{
			Measurer::Block block;
			if (data.processContext)
			{
				block.playing = (data.processContext->state & Vst::ProcessContext::kPlaying) != 0;
				block.position = data.processContext->projectTimeSamples;
			}
			block.idle = idle;
			block.flags = (bypass.load (std::memory_order_relaxed) ? static_cast<uint32> (kFlagBypassed) : 0u) |
			              (offline ? static_cast<uint32> (kFlagOffline) : 0u) |
			              (in.numChannels == 1 ? static_cast<uint32> (kFlagMono) : 0u);
			const uint32 soundFlags = (block.playing ? static_cast<uint32> (kSoundPlaying) : 0u) |
			                          ((block.flags & kFlagOffline) ? static_cast<uint32> (kSoundOffline) : 0u) |
			                          ((block.flags & kFlagBypassed) ? static_cast<uint32> (kSoundBypassed) : 0u) |
			                          ((block.flags & kFlagMono) ? static_cast<uint32> (kSoundMono) : 0u);
			const int32 second = in.numChannels > 1 ? 1 : 0;
			const FlushDenormals flush;
			// its records, and the sound itself while a Stage is there to read it
			const auto take = [&] (const auto* left, const auto* right) {
				// silence is told from sound by the first samples, and not measured or copied: only counted
				block.silent = isSilent (left, data.numSamples) && (right == left || isSilent (right, data.numSamples));
				if (measurer.prepared ())
					measurer.process (left, right, data.numSamples, block, writer);
				if (idle)
					sound.fresh ();
				else
					sound.add (left, right, data.numSamples, block.position, soundFlags | (block.silent ? static_cast<uint32> (kSoundSilent) : 0u));
			};
			if (data.symbolicSampleSize == Vst::kSample64)
			{
				if (in.channelBuffers64 && in.channelBuffers64[0] && in.channelBuffers64[second])
					take (in.channelBuffers64[0], in.channelBuffers64[second]);
			}
			else if (in.channelBuffers32 && in.channelBuffers32[0] && in.channelBuffers32[second])
				take (in.channelBuffers32[0], in.channelBuffers32[second]);
		}
	}

	const int32 shared = in.numChannels < out.numChannels ? in.numChannels : out.numChannels;
	if (data.symbolicSampleSize == Vst::kSample64)
	{
		passThrough (in.channelBuffers64, out.channelBuffers64, shared, data.numSamples);
		clear (out.channelBuffers64, shared, out.numChannels, data.numSamples);
	}
	else
	{
		passThrough (in.channelBuffers32, out.channelBuffers32, shared, data.numSamples);
		clear (out.channelBuffers32, shared, out.numChannels, data.numSamples);
	}
	out.silenceFlags = in.silenceFlags;
	for (int32 c = shared; c < out.numChannels; ++c)
		out.silenceFlags |= static_cast<uint64> (1) << c;
	return kResultOk;
}

// State, little endian on every platform:
//   version 1: version (uint32), bypass (int32 0 or 1)
//   version 2: the same, then the instance's identity (16 bytes)
//   version 3: the same, then what the user set for the part: flags, colour, role and
//              hidden (uint32 each), the name's length in bytes (uint32), the name (UTF-8)
tresult PLUGIN_API Processor::setState (IBStream* state)
{
	if (!state)
		return kResultFalse;
	IBStreamer streamer (state, kLittleEndian);
	uint32 version = 0;
	if (!streamer.readInt32u (version) || version < 1)
		return kResultFalse;
	int32 b = 0;
	if (!streamer.readInt32 (b))
		return kResultFalse;
	bypass.store (b != 0, std::memory_order_relaxed);

	if (version >= 2)
	{
		uint8 saved[16];
		if (streamer.readRaw (saved, 16) != 16)
			return kResultFalse;
		const std::lock_guard<std::mutex> lock (idGuard);
		// A saved identity that another living instance already carries is a copy (a
		// duplicated track): this instance, the newer one, keeps the identity it was born with.
		// Unless, loaded before it was ever active, it is the same part's other instance: when
		// it is made active the holder is not (Fender Studio Pro), and it takes that slot over.
		const bool mine = link && slotIndex >= 0 && link->owns (slotIndex, token);
		const bool held = mine && link->idHeldByAnother (slotIndex, saved);
		wantSaved = held && !wasActive;
		if (held)
			std::memcpy (savedId, saved, 16);
		else
		{
			std::memcpy (id, saved, 16);
			if (mine)
				link->setId (slotIndex, id);
		}
	}

	if (version >= 3)
	{
		PartSettings got {};
		uint32 length = 0;
		if (!streamer.readInt32u (got.flags) || !streamer.readInt32u (got.colour) || !streamer.readInt32u (got.role) ||
		    !streamer.readInt32u (got.hidden) || !streamer.readInt32u (length) || length > 4096)
			return kResultFalse;
		std::string name (length, '\0');
		if (length > 0 && streamer.readRaw (name.data (), length) != static_cast<TSize> (length))
			return kResultFalse;
		putName (got.name, name);
		const std::lock_guard<std::mutex> lock (idGuard);
		settings = got;
		// into the slot, where the Stage's window reads it and changes it
		if (link && slotIndex >= 0 && link->owns (slotIndex, token))
			writeSettings (*link, static_cast<uint32> (slotIndex), settings);
	}
	return kResultOk;
}

tresult PLUGIN_API Processor::getState (IBStream* state)
{
	if (!state)
		return kResultFalse;
	IBStreamer streamer (state, kLittleEndian);
	if (!streamer.writeInt32u (kStateVersion) || !streamer.writeInt32 (bypass.load (std::memory_order_relaxed) ? 1 : 0))
		return kResultFalse;
	const std::lock_guard<std::mutex> lock (idGuard);
	if (streamer.writeRaw (id, 16) != 16)
		return kResultFalse;
	// what the user set: as the slot holds it now (the window may have changed it since the
	// state was loaded; no audio needs to have run), else as it was loaded. The slot is this
	// instance's, or, taken over by the part's other instance, the one with its identity.
	PartSettings now {};
	const int at = !link ? -1 : (slotIndex >= 0 && link->owns (slotIndex, token)) ? slotIndex : link->slotWithId (id);
	if (at >= 0 && readSettings (*link, static_cast<uint32> (at), now))
		settings = now;
	const uint32 length = static_cast<uint32> (strnlen (settings.name, kNameBytes));
	if (!streamer.writeInt32u (settings.flags) || !streamer.writeInt32u (settings.colour) || !streamer.writeInt32u (settings.role) ||
	    !streamer.writeInt32u (settings.hidden) || !streamer.writeInt32u (length) ||
	    (length > 0 && streamer.writeRaw (settings.name, static_cast<int32> (length)) != static_cast<TSize> (length)))
		return kResultFalse;
	return kResultOk;
}

// What the host says of the track, from this instance's controller: on a
// UI thread, the slot's only writer of it.
tresult PLUGIN_API Processor::notify (Vst::IMessage* message)
{
	if (!message || !message->getMessageID () || std::strcmp (message->getMessageID (), kHostLabelsMessage) != 0)
		return AudioEffect::notify (message);
	Vst::IAttributeList* a = message->getAttributes ();
	if (!a)
		return kResultFalse;
	int64 flags = 0, colour = 0, index = 0;
	Vst::String128 name {};
	a->getInt ("flags", flags);
	a->getInt ("colour", colour);
	a->getInt ("index", index);
	a->getString ("name", name, sizeof (name));
	HostLabels said {};
	said.flags = static_cast<uint32> (flags);
	said.colour = static_cast<uint32> (colour);
	said.index = static_cast<int32> (index);
	putName (said.name, utf8Of (reinterpret_cast<const char16_t*> (name), 128));
	// kept, for a slot this instance claims or takes over later
	const std::lock_guard<std::mutex> lock (idGuard);
	labels = haveLabels ? labelsAfter (labels, said) : said;
	haveLabels = true;
	if (link && slotIndex >= 0 && link->owns (slotIndex, token))
		writeHostLabels (*link, static_cast<uint32> (slotIndex), labels);
	return kResultOk;
}

} // namespace MixDome
