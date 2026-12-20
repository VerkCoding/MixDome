// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The control part of every plug-in: the bypass parameter (flagged so that hosts tie their own
// bypass button to it); the track's name and colour from the host, handed to the processor;
// the Stage's window. The others have no window.

#pragma once

#include "core/link/link.h"

#include "pluginterfaces/vst/ivstchannelcontextinfo.h"
#include "public.sdk/source/vst/vsteditcontroller.h"

#include <memory>

namespace MixDome {

class Controller : public Steinberg::Vst::EditControllerEx1, public Steinberg::Vst::ChannelContext::IInfoListener
{
public:
	explicit Controller (bool isStage) : stage (isStage) {}
	static Steinberg::FUnknown* createInstance (void* /*context*/);
	static Steinberg::FUnknown* createStage (void* /*context*/);

	Steinberg::tresult PLUGIN_API initialize (Steinberg::FUnknown* context) SMTG_OVERRIDE;
	Steinberg::tresult PLUGIN_API setComponentState (Steinberg::IBStream* state) SMTG_OVERRIDE;
	Steinberg::IPlugView* PLUGIN_API createView (Steinberg::FIDString name) SMTG_OVERRIDE;

	// The track's name, colour and index, from the host (VST3's channel context)
	Steinberg::tresult PLUGIN_API setChannelContextInfos (Steinberg::Vst::IAttributeList* list) SMTG_OVERRIDE;

	OBJ_METHODS (Controller, EditControllerEx1)
	DEFINE_INTERFACES
		DEF_INTERFACE (Steinberg::Vst::ChannelContext::IInfoListener)
	END_DEFINE_INTERFACES (EditControllerEx1)
	REFCOUNT_METHODS (EditControllerEx1)

private:
	bool stage;
	std::shared_ptr<Link> link; // the Stage's, for its window: attached when a window is first made
};

} // namespace MixDome
