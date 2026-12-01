// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The module's factory: two plug-ins, MixDome Node and MixDome Stage, each a processor and
// a controller (which a host may run apart: kDistributable).

#include "controller.h"
#include "ids.h"
#include "processor.h"
#include "version.h"

#include "public.sdk/source/main/pluginfactory.h"

using namespace Steinberg;
using namespace Steinberg::Vst;
using namespace MixDome;

BEGIN_FACTORY_DEF ("VerkCoding", "https://github.com/VerkCoding/MixDome", "")

	DEF_CLASS2 (INLINE_UID_FROM_FUID (kNodeProcessorUID), PClassInfo::kManyInstances, kVstAudioEffectClass,
	            "MixDome Node", Vst::kDistributable, MixDomeVST3Category, FULL_VERSION_STR, kVstVersionString,
	            Processor::createNode)
	DEF_CLASS2 (INLINE_UID_FROM_FUID (kNodeControllerUID), PClassInfo::kManyInstances,
	            kVstComponentControllerClass, "MixDome Node Controller", 0, "", FULL_VERSION_STR,
	            kVstVersionString, Controller::createInstance)

	DEF_CLASS2 (INLINE_UID_FROM_FUID (kStageProcessorUID), PClassInfo::kManyInstances, kVstAudioEffectClass,
	            "MixDome Stage", Vst::kDistributable, MixDomeVST3Category, FULL_VERSION_STR, kVstVersionString,
	            Processor::createStage)
	DEF_CLASS2 (INLINE_UID_FROM_FUID (kStageControllerUID), PClassInfo::kManyInstances,
	            kVstComponentControllerClass, "MixDome Stage Controller", 0, "", FULL_VERSION_STR,
	            kVstVersionString, Controller::createStage)

END_FACTORY
