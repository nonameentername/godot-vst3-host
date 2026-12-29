#define INIT_CLASS_IID

#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/vsttypes.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#if defined(_WIN32)
#define VST3_SIMPLE_EXPORT extern "C" __declspec(dllexport)
#else
#define VST3_SIMPLE_EXPORT extern "C" __attribute__((visibility("default")))
#endif

namespace {

using namespace Steinberg;
using namespace Steinberg::Vst;

static const FUID kSimplePluginUID(0x53696D70, 0x6C655653, 0x54335379, 0x6E746801);
constexpr ParamID kGainParamId = 0;

class SimpleVst3Plugin : public IComponent, public IAudioProcessor, public IEditController {
private:
    std::atomic<uint32> ref_count{1};
    double sample_rate{48000.0};
    double phase{0.0};
    double gain{0.25};
    int32_t active_note{-1};
    double note_freq{440.0};

public:
    SimpleVst3Plugin() = default;
    virtual ~SimpleVst3Plugin() = default;

    // --- FUnknown ---
    tresult PLUGIN_API queryInterface(const TUID iid, void **obj) SMTG_OVERRIDE {
        if (FUnknownPrivate::iidEqual(iid, FUnknown::iid) || FUnknownPrivate::iidEqual(iid, IPluginBase::iid) ||
            FUnknownPrivate::iidEqual(iid, IComponent::iid)) {
            addRef();
            *obj = static_cast<IComponent *>(this);
            return kResultOk;
        }
        if (FUnknownPrivate::iidEqual(iid, IAudioProcessor::iid)) {
            addRef();
            *obj = static_cast<IAudioProcessor *>(this);
            return kResultOk;
        }
        if (FUnknownPrivate::iidEqual(iid, IEditController::iid)) {
            addRef();
            *obj = static_cast<IEditController *>(this);
            return kResultOk;
        }
        *obj = nullptr;
        return kNoInterface;
    }

    uint32 PLUGIN_API addRef() SMTG_OVERRIDE {
        return ++ref_count;
    }

    uint32 PLUGIN_API release() SMTG_OVERRIDE {
        uint32 r = --ref_count;
        if (r == 0) {
            delete this;
        }
        return r;
    }

    // --- IPluginBase ---
    tresult PLUGIN_API initialize(FUnknown *) SMTG_OVERRIDE {
        return kResultOk;
    }

    tresult PLUGIN_API terminate() SMTG_OVERRIDE {
        return kResultOk;
    }

    // --- IComponent ---
    tresult PLUGIN_API getControllerClassId(TUID classId) SMTG_OVERRIDE {
        std::memset(classId, 0, sizeof(TUID));
        return kResultFalse;
    }

    tresult PLUGIN_API setIoMode(IoMode) SMTG_OVERRIDE {
        return kResultOk;
    }

    int32 PLUGIN_API getBusCount(MediaType type, BusDirection dir) SMTG_OVERRIDE {
        if (type == kAudio && dir == kOutput) {
            return 1;
        }
        if (type == kEvent && dir == kInput) {
            return 1;
        }
        return 0;
    }

    tresult PLUGIN_API getBusInfo(MediaType type, BusDirection dir, int32 index, BusInfo &bus) SMTG_OVERRIDE {
        std::memset(&bus, 0, sizeof(bus));
        if (type == kAudio && dir == kOutput && index == 0) {
            bus.mediaType = kAudio;
            bus.direction = kOutput;
            bus.channelCount = 2;
            UString128("Main Output").copyTo(bus.name, 128);
            bus.busType = kMain;
            bus.flags = BusInfo::kDefaultActive;
            return kResultOk;
        }
        if (type == kEvent && dir == kInput && index == 0) {
            bus.mediaType = kEvent;
            bus.direction = kInput;
            bus.channelCount = 1;
            UString128("Event In").copyTo(bus.name, 128);
            bus.busType = kMain;
            bus.flags = BusInfo::kDefaultActive;
            return kResultOk;
        }
        return kInvalidArgument;
    }

    tresult PLUGIN_API getRoutingInfo(RoutingInfo &, RoutingInfo &) SMTG_OVERRIDE {
        return kNotImplemented;
    }

    tresult PLUGIN_API activateBus(MediaType, BusDirection, int32, TBool) SMTG_OVERRIDE {
        return kResultOk;
    }

    tresult PLUGIN_API setActive(TBool state) SMTG_OVERRIDE {
        if (state) {
            phase = 0.0;
            active_note = -1;
        }
        return kResultOk;
    }

    tresult PLUGIN_API setState(IBStream *stream) SMTG_OVERRIDE {
        if (!stream) {
            return kInvalidArgument;
        }
        uint32_t magic = 0;
        double saved_gain = 0.0;
        int32 read_bytes = 0;
        if (stream->read(&magic, sizeof(magic), &read_bytes) != kResultOk || read_bytes != sizeof(magic) ||
            magic != 0x53563353u) {
            return kResultFalse;
        }
        if (stream->read(&saved_gain, sizeof(saved_gain), &read_bytes) != kResultOk ||
            read_bytes != sizeof(saved_gain)) {
            return kResultFalse;
        }
        gain = std::clamp<double>(saved_gain, 0.0, 1.0);
        return kResultOk;
    }

    tresult PLUGIN_API getState(IBStream *stream) SMTG_OVERRIDE {
        if (!stream) {
            return kInvalidArgument;
        }
        const uint32_t magic = 0x53563353u; // "SV3S"
        double saved_gain = gain;
        int32 written = 0;
        if (stream->write(const_cast<uint32_t *>(&magic), sizeof(magic), &written) != kResultOk ||
            written != sizeof(magic)) {
            return kResultFalse;
        }
        if (stream->write(&saved_gain, sizeof(saved_gain), &written) != kResultOk || written != sizeof(saved_gain)) {
            return kResultFalse;
        }
        return kResultOk;
    }

    // --- IAudioProcessor ---
    tresult PLUGIN_API setBusArrangements(SpeakerArrangement *, int32, SpeakerArrangement *outputs,
                                          int32 numOuts) SMTG_OVERRIDE {
        if (numOuts == 1 && outputs && outputs[0] == SpeakerArr::kStereo) {
            return kResultOk;
        }
        return kResultFalse;
    }

    tresult PLUGIN_API getBusArrangement(BusDirection dir, int32 index, SpeakerArrangement &arr) SMTG_OVERRIDE {
        if (dir == kOutput && index == 0) {
            arr = SpeakerArr::kStereo;
            return kResultOk;
        }
        return kInvalidArgument;
    }

    tresult PLUGIN_API canProcessSampleSize(int32 symbolicSampleSize) SMTG_OVERRIDE {
        return (symbolicSampleSize == kSample32) ? kResultTrue : kResultFalse;
    }

    uint32 PLUGIN_API getLatencySamples() SMTG_OVERRIDE {
        return 0;
    }

    tresult PLUGIN_API setupProcessing(ProcessSetup &newSetup) SMTG_OVERRIDE {
        sample_rate = newSetup.sampleRate > 0.0 ? newSetup.sampleRate : 48000.0;
        return kResultOk;
    }

    tresult PLUGIN_API setProcessing(TBool) SMTG_OVERRIDE {
        return kResultOk;
    }

    tresult PLUGIN_API process(ProcessData &data) SMTG_OVERRIDE {
        if (data.inputParameterChanges) {
            const int32 count = data.inputParameterChanges->getParameterCount();
            for (int32 i = 0; i < count; ++i) {
                IParamValueQueue *q = data.inputParameterChanges->getParameterData(i);
                if (!q || q->getParameterId() != kGainParamId) {
                    continue;
                }
                const int32 pts = q->getPointCount();
                if (pts > 0) {
                    int32 offset = 0;
                    ParamValue val = 0.0;
                    if (q->getPoint(pts - 1, offset, val) == kResultOk) {
                        gain = std::clamp<double>(val, 0.0, 1.0);
                    }
                }
            }
        }

        const int32 num_events = data.inputEvents ? data.inputEvents->getEventCount() : 0;
        int32 ev_idx = 0;

        float *out_l =
            (data.numOutputs > 0 && data.outputs && data.outputs[0].numChannels > 0 && data.outputs[0].channelBuffers32)
                ? data.outputs[0].channelBuffers32[0]
                : nullptr;
        float *out_r =
            (data.numOutputs > 0 && data.outputs && data.outputs[0].numChannels > 1 && data.outputs[0].channelBuffers32)
                ? data.outputs[0].channelBuffers32[1]
                : nullptr;

        for (int32 frame = 0; frame < data.numSamples; ++frame) {
            while (ev_idx < num_events) {
                Event e{};
                if (data.inputEvents->getEvent(ev_idx, e) != kResultOk || e.sampleOffset > frame) {
                    break;
                }
                if (e.type == Event::kNoteOnEvent && e.noteOn.velocity > 0.0f) {
                    active_note = e.noteOn.pitch;
                    note_freq = 440.0 * std::pow(2.0, (static_cast<double>(e.noteOn.pitch) - 69.0) / 12.0);
                } else if (e.type == Event::kNoteOffEvent ||
                           (e.type == Event::kNoteOnEvent && e.noteOn.velocity <= 0.0f)) {
                    const int32 pitch = (e.type == Event::kNoteOffEvent) ? e.noteOff.pitch : e.noteOn.pitch;
                    if (pitch == active_note) {
                        active_note = -1;
                    }
                }
                ++ev_idx;
            }

            float sample = 0.0f;
            if (active_note >= 0 && sample_rate > 0.0) {
                sample = static_cast<float>(std::sin(2.0 * M_PI * phase) * gain);
                phase += note_freq / sample_rate;
                if (phase >= 1.0) {
                    phase -= 1.0;
                }
            }
            if (out_l) {
                out_l[frame] = sample;
            }
            if (out_r) {
                out_r[frame] = sample;
            }
        }

        return kResultOk;
    }

    uint32 PLUGIN_API getTailSamples() SMTG_OVERRIDE {
        return 0;
    }

    // --- IEditController ---
    tresult PLUGIN_API setComponentState(IBStream *stream) SMTG_OVERRIDE {
        return setState(stream);
    }

    tresult PLUGIN_API setComponentHandler(IComponentHandler *) SMTG_OVERRIDE {
        return kResultOk;
    }

    IPlugView *PLUGIN_API createView(FIDString) SMTG_OVERRIDE {
        return nullptr;
    }

    int32 PLUGIN_API getParameterCount() SMTG_OVERRIDE {
        return 1;
    }

    tresult PLUGIN_API getParameterInfo(int32 paramIndex, ParameterInfo &info) SMTG_OVERRIDE {
        if (paramIndex != 0) {
            return kInvalidArgument;
        }
        std::memset(&info, 0, sizeof(info));
        info.id = kGainParamId;
        UString128("Gain").copyTo(info.title, 128);
        UString128("gain").copyTo(info.shortTitle, 128);
        UString128("").copyTo(info.units, 128);
        info.stepCount = 0;
        info.defaultNormalizedValue = 0.25;
        info.unitId = 0;
        info.flags = ParameterInfo::kCanAutomate;
        return kResultOk;
    }

    tresult PLUGIN_API getParamStringByValue(ParamID id, ParamValue valueNormalized, String128 string) SMTG_OVERRIDE {
        if (id != kGainParamId) {
            return kInvalidArgument;
        }
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.2f", valueNormalized);
        UString128(buf).copyTo(string, 128);
        return kResultOk;
    }

    tresult PLUGIN_API getParamValueByString(ParamID, TChar *, ParamValue &) SMTG_OVERRIDE {
        return kNotImplemented;
    }

    ParamValue PLUGIN_API normalizedParamToPlain(ParamID, ParamValue valueNormalized) SMTG_OVERRIDE {
        return valueNormalized;
    }

    ParamValue PLUGIN_API plainParamToNormalized(ParamID, ParamValue plainValue) SMTG_OVERRIDE {
        return plainValue;
    }

    ParamValue PLUGIN_API getParamNormalized(ParamID id) SMTG_OVERRIDE {
        return (id == kGainParamId) ? gain : 0.0;
    }

    tresult PLUGIN_API setParamNormalized(ParamID id, ParamValue value) SMTG_OVERRIDE {
        if (id != kGainParamId) {
            return kInvalidArgument;
        }
        gain = std::clamp<double>(value, 0.0, 1.0);
        return kResultOk;
    }
};

class SimplePluginFactory : public IPluginFactory2 {
public:
    tresult PLUGIN_API queryInterface(const TUID iid, void **obj) SMTG_OVERRIDE {
        if (FUnknownPrivate::iidEqual(iid, IPluginFactory::iid) ||
            FUnknownPrivate::iidEqual(iid, IPluginFactory2::iid) || FUnknownPrivate::iidEqual(iid, FUnknown::iid)) {
            addRef();
            *obj = this;
            return kResultOk;
        }
        *obj = nullptr;
        return kNoInterface;
    }

    uint32 PLUGIN_API addRef() SMTG_OVERRIDE {
        return 1;
    }

    uint32 PLUGIN_API release() SMTG_OVERRIDE {
        return 1;
    }

    tresult PLUGIN_API getFactoryInfo(PFactoryInfo *info) SMTG_OVERRIDE {
        if (!info) {
            return kInvalidArgument;
        }
        std::memset(info, 0, sizeof(*info));
        std::strncpy(info->vendor, "nonameentername", PFactoryInfo::kNameSize - 1);
        std::strncpy(info->url, "https://github.com/nonameentername/godot-vst3-host", PFactoryInfo::kURLSize - 1);
        std::strncpy(info->email, "", PFactoryInfo::kEmailSize - 1);
        info->flags = PFactoryInfo::kUnicode;
        return kResultOk;
    }

    int32 PLUGIN_API countClasses() SMTG_OVERRIDE {
        return 1;
    }

    tresult PLUGIN_API getClassInfo(int32 index, PClassInfo *info) SMTG_OVERRIDE {
        if (index != 0 || !info) {
            return kInvalidArgument;
        }
        std::memset(info, 0, sizeof(*info));
        kSimplePluginUID.toTUID(info->cid);
        info->cardinality = PClassInfo::kManyInstances;
        std::strncpy(info->category, kVstAudioEffectClass, PClassInfo::kCategorySize - 1);
        std::strncpy(info->name, "Simple VST3 Synth", PClassInfo::kNameSize - 1);
        return kResultOk;
    }

    tresult PLUGIN_API getClassInfo2(int32 index, PClassInfo2 *info) SMTG_OVERRIDE {
        if (index != 0 || !info) {
            return kInvalidArgument;
        }
        std::memset(info, 0, sizeof(*info));
        kSimplePluginUID.toTUID(info->cid);
        info->cardinality = PClassInfo::kManyInstances;
        std::strncpy(info->category, kVstAudioEffectClass, PClassInfo::kCategorySize - 1);
        std::strncpy(info->name, "Simple VST3 Synth", PClassInfo::kNameSize - 1);
        info->classFlags = kDistributable;
        std::strncpy(info->subCategories, "Instrument|Synth", PClassInfo2::kSubCategoriesSize - 1);
        std::strncpy(info->vendor, "nonameentername", PClassInfo2::kVendorSize - 1);
        std::strncpy(info->version, "0.1.0", PClassInfo2::kVersionSize - 1);
        std::strncpy(info->sdkVersion, kVstVersionString, PClassInfo2::kVersionSize - 1);
        return kResultOk;
    }

    tresult PLUGIN_API createInstance(FIDString cid, FIDString iid, void **obj) SMTG_OVERRIDE {
        if (!cid || !iid || !obj) {
            return kInvalidArgument;
        }
        if (FUnknownPrivate::iidEqual(cid, kSimplePluginUID.toTUID())) {
            auto *inst = new SimpleVst3Plugin();
            tresult res = inst->queryInterface(iid, obj);
            inst->release();
            return res;
        }
        *obj = nullptr;
        return kNoInterface;
    }
};

SimplePluginFactory g_factory;

} // namespace

VST3_SIMPLE_EXPORT Steinberg::IPluginFactory *PLUGIN_API GetPluginFactory() {
    g_factory.addRef();
    return &g_factory;
}

#if defined(_WIN32)
VST3_SIMPLE_EXPORT bool InitDll() {
    return true;
}
VST3_SIMPLE_EXPORT bool ExitDll() {
    return true;
}
#elif defined(__APPLE__)
VST3_SIMPLE_EXPORT bool bundleEntry(void *) {
    return true;
}
VST3_SIMPLE_EXPORT bool bundleExit() {
    return true;
}
#else
VST3_SIMPLE_EXPORT bool ModuleEntry(void *) {
    return true;
}
VST3_SIMPLE_EXPORT bool ModuleExit() {
    return true;
}
#endif
