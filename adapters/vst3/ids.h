// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The class IDs of MixDome's two plug-ins. Hosts store them in every project that uses
// MixDome: they must never change once a version is released.

#pragma once

#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/vst/vsttypes.h"

namespace MixDome {

static const Steinberg::FUID kNodeProcessorUID (0x4C702BA7, 0x3AB747D0, 0x968BC691, 0xDD43458A);
static const Steinberg::FUID kNodeControllerUID (0x87586BC3, 0xFCD04799, 0xA31FA668, 0x8ECA596B);
static const Steinberg::FUID kStageProcessorUID (0x6468213F, 0x0A814F1D, 0xAEFE57F7, 0x39FCA4B5);
static const Steinberg::FUID kStageControllerUID (0xD92F202B, 0x4EC44E24, 0xBC7F6124, 0x95F16541);

// Both plug-ins analyse and pass the audio through untouched.
#define MixDomeVST3Category "Fx|Analyzer"

// Parameter IDs (shared by both plug-ins)
enum ParamIds : Steinberg::Vst::ParamID
{
	kBypassId = 0,
};

// Version of the processor's saved state; bump when its layout changes, read every older one.
// 1: the bypass; 2: and the instance's identity; 3: and what the user set.
constexpr Steinberg::uint32 kStateVersion = 3;

// The message from a controller to its processor with what the host says of the track
constexpr const char* kHostLabelsMessage = "MixDome.hostLabels";

} // namespace MixDome
