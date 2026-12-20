// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "controller.h"

#include "ids.h"
#include "stage_view.h"

#include "base/source/fstreamer.h"
#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/gui/iplugview.h"

#include <cstring>

using namespace Steinberg;

namespace MixDome {

FUnknown* Controller::createInstance (void*)
{
	return static_cast<Vst::IEditController*> (new Controller (false));
}

FUnknown* Controller::createStage (void*)
{
	return static_cast<Vst::IEditController*> (new Controller (true));
}

tresult PLUGIN_API Controller::initialize (FUnknown* context)
{
	const tresult result = EditControllerEx1::initialize (context);
	if (result != kResultOk)
		return result;
	parameters.addParameter (STR16 ("Bypass"), nullptr, 1, 0,
	                         Vst::ParameterInfo::kCanAutomate | Vst::ParameterInfo::kIsBypass, kBypassId);
	return kResultOk;
}

// The track's name, colour and index: handed to the processor, which owns the slot.
// REAPER and Cubase call this when the plug-in is added, when
// the project opens and on every rename; a track without a colour has no colour key (REAPER)
// or the mixer's own grey (Cubase); Cubase gives the colour sign-extended to 64 bits.
tresult PLUGIN_API Controller::setChannelContextInfos (Vst::IAttributeList* list)
{
	if (!list)
		return kResultFalse;
	Vst::String128 name {};
	int64 colour = 0, index = 0;
	int64 flags = 0;
	if (list->getString (Vst::ChannelContext::kChannelNameKey, name, sizeof (name)) == kResultTrue)
		flags |= kHostName;
	if (list->getInt (Vst::ChannelContext::kChannelColorKey, colour) == kResultTrue)
		flags |= kHostColour;
	if (list->getInt (Vst::ChannelContext::kChannelIndexKey, index) == kResultTrue && index > 0)
		flags |= kHostIndex;

	IPtr<Vst::IMessage> message = owned (allocateMessage ());
	if (!message)
		return kResultOk;
	message->setMessageID (kHostLabelsMessage);
	Vst::IAttributeList* a = message->getAttributes ();
	a->setInt ("flags", flags);
	a->setInt ("colour", static_cast<int64> (static_cast<uint32> (colour)));
	a->setInt ("index", index);
	a->setString ("name", name);
	sendMessage (message);
	return kResultOk;
}

// The processor's state (see Processor::getState) mirrored into the parameters.
tresult PLUGIN_API Controller::setComponentState (IBStream* state)
{
	if (!state)
		return kResultFalse;
	IBStreamer streamer (state, kLittleEndian);
	uint32 version = 0;
	int32 bypass = 0;
	if (!streamer.readInt32u (version) || version < 1 || !streamer.readInt32 (bypass))
		return kResultFalse;
	setParamNormalized (kBypassId, bypass != 0 ? 1.0 : 0.0);
	return kResultOk;
}

// The Stage's window. Its controller reads the scene from the link itself (the
// processor's analysis wrote it there), so it needs no message from the processor and may run
// apart from it (kDistributable). The other plug-ins have no window. A setting made in
// the window is written into the link and the host is told the project changed
// (setDirty marks the project in REAPER and in Cubase).
IPlugView* PLUGIN_API Controller::createView (FIDString name)
{
	if (!stage || !name || std::strcmp (name, Vst::ViewType::kEditor) != 0)
		return nullptr;
	if (!link)
	{
		try
		{
			link = Link::forThisDaw ();
		}
		catch (...)
		{
		}
	}
	// without a link, the page waits for the Stage
	return new StageView (link, [this] { setDirty (true); });
}

} // namespace MixDome
