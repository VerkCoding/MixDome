// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The Stage's editor: a VST3 view holding the Stage's window (ui/host). Windows only
// (an HWND parent). It follows the host's size and the display scale the host gives it.

#pragma once

#include "core/link/link.h"
#include "ui/host/stage_window.h"

#include "pluginterfaces/gui/iplugviewcontentscalesupport.h"
#include "public.sdk/source/common/pluginview.h"

#include <functional>
#include <memory>

namespace MixDome {

class StageView : public Steinberg::CPluginView, public Steinberg::IPlugViewContentScaleSupport
{
public:
	// settingsChanged: called after the window wrote a setting into the link
	StageView (std::shared_ptr<Link> link, std::function<void ()> settingsChanged);
	~StageView () SMTG_OVERRIDE;

	Steinberg::tresult PLUGIN_API isPlatformTypeSupported (Steinberg::FIDString type) SMTG_OVERRIDE;
	void attachedToParent () SMTG_OVERRIDE;
	void removedFromParent () SMTG_OVERRIDE;
	Steinberg::tresult PLUGIN_API onSize (Steinberg::ViewRect* newSize) SMTG_OVERRIDE;
	Steinberg::tresult PLUGIN_API canResize () SMTG_OVERRIDE { return Steinberg::kResultTrue; }
	Steinberg::tresult PLUGIN_API checkSizeConstraint (Steinberg::ViewRect* rect) SMTG_OVERRIDE;
	Steinberg::tresult PLUGIN_API setContentScaleFactor (ScaleFactor factor) SMTG_OVERRIDE;
	Steinberg::tresult PLUGIN_API onKeyDown (Steinberg::char16 key, Steinberg::int16 keyCode, Steinberg::int16 modifiers) SMTG_OVERRIDE;
	Steinberg::tresult PLUGIN_API onKeyUp (Steinberg::char16 key, Steinberg::int16 keyCode, Steinberg::int16 modifiers) SMTG_OVERRIDE;

	OBJ_METHODS (StageView, CPluginView)
	DEFINE_INTERFACES
		DEF_INTERFACE (IPlugViewContentScaleSupport)
	END_DEFINE_INTERFACES (CPluginView)
	REFCOUNT_METHODS (CPluginView)

private:
	std::shared_ptr<Link> link_;
	std::function<void ()> settingsChanged_;
	std::unique_ptr<StageWindow> window_;
	float scale_ = 1.0f;
};

} // namespace MixDome
