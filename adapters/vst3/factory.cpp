// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The module's factory: five plug-ins, MixDome Node, MixDome FX Return, MixDome Bus First,
// MixDome Bus Last and MixDome Stage, each a processor and a controller (which a host may run
// apart: kDistributable).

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

	DEF_CLASS2 (INLINE_UID_FROM_FUID (kReturnProcessorUID), PClassInfo::kManyInstances, kVstAudioEffectClass,
	            "MixDome FX Return", Vst::kDistributable, MixDomeVST3Category, FULL_VERSION_STR, kVstVersionString,
	            Processor::createReturn)
	DEF_CLASS2 (INLINE_UID_FROM_FUID (kReturnControllerUID), PClassInfo::kManyInstances,
	            kVstComponentControllerClass, "MixDome FX Return Controller", 0, "", FULL_VERSION_STR,
	            kVstVersionString, Controller::createInstance)

	DEF_CLASS2 (INLINE_UID_FROM_FUID (kFirstProcessorUID), PClassInfo::kManyInstances, kVstAudioEffectClass,
	            "MixDome Bus First", Vst::kDistributable, MixDomeVST3Category, FULL_VERSION_STR, kVstVersionString,
	            Processor::createFirst)
	DEF_CLASS2 (INLINE_UID_FROM_FUID (kFirstControllerUID), PClassInfo::kManyInstances,
	            kVstComponentControllerClass, "MixDome Bus First Controller", 0, "", FULL_VERSION_STR,
	            kVstVersionString, Controller::createInstance)

	DEF_CLASS2 (INLINE_UID_FROM_FUID (kLastProcessorUID), PClassInfo::kManyInstances, kVstAudioEffectClass,
	            "MixDome Bus Last", Vst::kDistributable, MixDomeVST3Category, FULL_VERSION_STR, kVstVersionString,
	            Processor::createLast)
	DEF_CLASS2 (INLINE_UID_FROM_FUID (kLastControllerUID), PClassInfo::kManyInstances,
	            kVstComponentControllerClass, "MixDome Bus Last Controller", 0, "", FULL_VERSION_STR,
	            kVstVersionString, Controller::createInstance)

	DEF_CLASS2 (INLINE_UID_FROM_FUID (kStageProcessorUID), PClassInfo::kManyInstances, kVstAudioEffectClass,
	            "MixDome Stage", Vst::kDistributable, MixDomeVST3Category, FULL_VERSION_STR, kVstVersionString,
	            Processor::createStage)
	DEF_CLASS2 (INLINE_UID_FROM_FUID (kStageControllerUID), PClassInfo::kManyInstances,
	            kVstComponentControllerClass, "MixDome Stage Controller", 0, "", FULL_VERSION_STR,
	            kVstVersionString, Controller::createStage)

END_FACTORY
