// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding

#include "stage_view.h"

#include <algorithm>
#include <cstring>

using namespace Steinberg;

namespace MixDome {

namespace {

// The window's size in logical pixels, scaled by the display scale the host gives
constexpr int kWidth = 960, kHeight = 620, kMinWidth = 480, kMinHeight = 320;

ViewRect scaled (int w, int h, float scale)
{
	return ViewRect (0, 0, static_cast<int32> (static_cast<float> (w) * scale + 0.5f), static_cast<int32> (static_cast<float> (h) * scale + 0.5f));
}

} // namespace

StageView::StageView (std::shared_ptr<Link> link, std::function<void ()> settingsChanged)
: link_ (std::move (link)), settingsChanged_ (std::move (settingsChanged))
{
	const ViewRect r = scaled (kWidth, kHeight, scale_);
	setRect (r);
}

StageView::~StageView ()
{
	window_.reset ();
}

tresult PLUGIN_API StageView::isPlatformTypeSupported (FIDString type)
{
	return type && std::strcmp (type, kPlatformTypeHWND) == 0 ? kResultTrue : kResultFalse;
}

// On the host's UI thread, as every call of the view
void StageView::attachedToParent ()
{
	window_ = std::make_unique<StageWindow> (systemWindow, rect.getWidth (), rect.getHeight (), link_, settingsChanged_);
}

void StageView::removedFromParent ()
{
	window_.reset ();
}

tresult PLUGIN_API StageView::onSize (ViewRect* newSize)
{
	const tresult result = CPluginView::onSize (newSize);
	if (window_ && newSize)
		window_->setBounds (newSize->getWidth (), newSize->getHeight ());
	return result;
}

tresult PLUGIN_API StageView::checkSizeConstraint (ViewRect* r)
{
	if (!r)
		return kInvalidArgument;
	const ViewRect least = scaled (kMinWidth, kMinHeight, scale_);
	r->right = r->left + std::max (r->getWidth (), least.getWidth ());
	r->bottom = r->top + std::max (r->getHeight (), least.getHeight ());
	return kResultTrue;
}

// A key the host offers the view before taking it as its own shortcut (Cubase, without
// this, played on a space typed into a part's name): kept from the host while the page has a
// text field in use, so that typing a name never starts the transport or edits the project.
tresult PLUGIN_API StageView::onKeyDown (char16, int16, int16)
{
	const bool take = window_ && window_->typing ();
	if (link_)
	{
		link_->viewer ().keysAsked.fetch_add (1, std::memory_order_relaxed);
		if (take)
			link_->viewer ().keysTaken.fetch_add (1, std::memory_order_relaxed);
	}
	return take ? kResultTrue : kResultFalse;
}

tresult PLUGIN_API StageView::onKeyUp (char16, int16, int16)
{
	return window_ && window_->typing () ? kResultTrue : kResultFalse;
}

// The page itself is drawn at the display's resolution by the browser; the view's size in
// pixels follows the scale, so that it keeps its size on the screen.
tresult PLUGIN_API StageView::setContentScaleFactor (ScaleFactor factor)
{
	if (!(factor > 0.0f) || factor == scale_)
		return kResultTrue;
	const float ratio = factor / scale_;
	scale_ = factor;
	ViewRect r (0, 0, static_cast<int32> (static_cast<float> (rect.getWidth ()) * ratio + 0.5f),
	            static_cast<int32> (static_cast<float> (rect.getHeight ()) * ratio + 0.5f));
	if (plugFrame && isAttached ())
		plugFrame->resizeView (this, &r);
	else
		setRect (r);
	return kResultTrue;
}

} // namespace MixDome
