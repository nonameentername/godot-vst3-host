#include "vst3_host.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/ivstunits.h"
#include "pluginterfaces/vst/vsttypes.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/plugprovider.h"
#include "public.sdk/source/vst/utility/memoryibstream.h"

#if defined(__APPLE__)
void *moduleHandle = nullptr;
#endif

namespace vst3_backend {

namespace {

namespace fs = std::filesystem;
using namespace Steinberg;
using namespace Steinberg::Vst;

char *dup_cstr(const std::string &s) {
    char *copy = static_cast<char *>(std::malloc(s.size() + 1));
    if (copy) {
        std::memcpy(copy, s.c_str(), s.size() + 1);
    }
    return copy;
}

std::string to_lower_ascii(std::string s) {
    for (char &c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

bool ends_with_vst3(const std::string &path) {
    if (path.size() <= 5) {
        return false;
    }
    const std::string filename = fs::path(path).filename().string();
    if (filename.size() <= 5) {
        return false;
    }
    return to_lower_ascii(filename.substr(filename.size() - 5)) == ".vst3";
}

std::string canonical_or_raw(const std::string &path) {
    std::error_code ec;
    fs::path p = fs::weakly_canonical(fs::path(path), ec);
    return ec ? path : p.string();
}

void split_path_list(const std::string &list, std::vector<std::string> &out) {
#if defined(_WIN32)
    constexpr char SEP = ';';
#else
    constexpr char SEP = ':';
#endif
    size_t start = 0;
    while (start <= list.size()) {
        size_t pos = list.find(SEP, start);
        std::string item = (pos == std::string::npos) ? list.substr(start) : list.substr(start, pos - start);
        if (!item.empty()) {
            out.push_back(item);
        }
        if (pos == std::string::npos) {
            break;
        }
        start = pos + 1;
    }
}

std::vector<std::string> collect_search_dirs(const std::string &custom_search_path) {
    std::vector<std::string> dirs;
    if (!custom_search_path.empty()) {
        split_path_list(custom_search_path, dirs);
        return dirs;
    }
    if (const char *env_path = std::getenv("VST3_PATH"); env_path && env_path[0] != '\0') {
        split_path_list(env_path, dirs);
        return dirs;
    }
#if defined(_WIN32)
    if (const char *common = std::getenv("COMMONPROGRAMFILES")) {
        dirs.push_back(std::string(common) + "\\VST3");
    } else {
        dirs.push_back("C:/Program Files/Common Files/VST3");
    }
    if (const char *local_app = std::getenv("LOCALAPPDATA")) {
        dirs.push_back(std::string(local_app) + "\\Programs\\Common\\VST3");
    }
#elif defined(__APPLE__)
    dirs.push_back("/Library/Audio/Plug-Ins/VST3");
    if (const char *home = std::getenv("HOME")) {
        dirs.push_back(std::string(home) + "/Library/Audio/Plug-Ins/VST3");
    }
#else
    if (const char *home = std::getenv("HOME")) {
        dirs.push_back(std::string(home) + "/.vst3");
    }
    dirs.push_back("/usr/lib/vst3");
    dirs.push_back("/usr/local/lib/vst3");
#endif
    return dirs;
}

std::vector<std::string> discover_vst3_bundles(const std::string &custom_search_path) {
    std::vector<std::string> bundles;
    std::unordered_set<std::string> seen;
    const auto dirs = collect_search_dirs(custom_search_path);

    std::error_code ec;
    for (const auto &root_str : dirs) {
        fs::path root(root_str);
        if (!fs::exists(root, ec)) {
            continue;
        }
        if (ends_with_vst3(root.filename().string())) {
            std::string key = canonical_or_raw(root.string());
            if (seen.insert(key).second) {
                bundles.push_back(key);
            }
            continue;
        }
        if (!fs::is_directory(root, ec)) {
            continue;
        }
        for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec)) {
            const fs::path p = it->path();
            if (ends_with_vst3(p.filename().string())) {
                std::string key = canonical_or_raw(p.string());
                if (seen.insert(key).second) {
                    bundles.push_back(key);
                }
                if (it->is_directory(ec)) {
                    it.disable_recursion_pending();
                }
            }
        }
    }
    return bundles;
}

std::string ustring_to_ascii(const String128 &value) {
    char buffer[256] = {0};
    UString128(value).toAscii(buffer, sizeof(buffer));
    return std::string(buffer);
}

std::string make_param_symbol(const std::string &preferred, const std::string &fallback, uint32_t id,
                              std::unordered_set<std::string> &used) {
    const std::string &src = !preferred.empty() ? preferred : fallback;
    std::string sym;
    sym.reserve(src.size());
    bool prev_underscore = false;
    for (unsigned char c : src) {
        if (std::isalnum(c)) {
            sym.push_back(static_cast<char>(std::tolower(c)));
            prev_underscore = false;
        } else if (!sym.empty() && !prev_underscore) {
            sym.push_back('_');
            prev_underscore = true;
        }
    }
    while (!sym.empty() && sym.back() == '_') {
        sym.pop_back();
    }
    if (sym.empty()) {
        sym = "param_" + std::to_string(id);
    }
    if (used.find(sym) != used.end()) {
        sym += "_" + std::to_string(id);
    }
    used.insert(sym);
    return sym;
}

struct SimpleEventList : Steinberg::Vst::IEventList {
    std::vector<Steinberg::Vst::Event> evs;

    Steinberg::int32 PLUGIN_API getEventCount() SMTG_OVERRIDE {
        return static_cast<Steinberg::int32>(evs.size());
    }
    Steinberg::tresult PLUGIN_API getEvent(Steinberg::int32 index, Steinberg::Vst::Event &e) SMTG_OVERRIDE {
        if (index < 0 || static_cast<size_t>(index) >= evs.size()) {
            return Steinberg::kResultFalse;
        }
        e = evs[static_cast<size_t>(index)];
        return Steinberg::kResultOk;
    }
    Steinberg::tresult PLUGIN_API addEvent(Steinberg::Vst::Event &e) SMTG_OVERRIDE {
        evs.push_back(e);
        return Steinberg::kResultOk;
    }
    Steinberg::tresult PLUGIN_API queryInterface(const Steinberg::TUID, void **) SMTG_OVERRIDE {
        return Steinberg::kNoInterface;
    }
    Steinberg::uint32 PLUGIN_API addRef() SMTG_OVERRIDE {
        return 1;
    }
    Steinberg::uint32 PLUGIN_API release() SMTG_OVERRIDE {
        return 1;
    }
};

struct SimpleParamValueQueue : Steinberg::Vst::IParamValueQueue {
    Steinberg::Vst::ParamID id{};
    struct Pt {
        Steinberg::int32 off;
        Steinberg::Vst::ParamValue v;
    };
    std::vector<Pt> pts;

    Steinberg::Vst::ParamID PLUGIN_API getParameterId() SMTG_OVERRIDE {
        return id;
    }
    Steinberg::int32 PLUGIN_API getPointCount() SMTG_OVERRIDE {
        return static_cast<Steinberg::int32>(pts.size());
    }
    Steinberg::tresult PLUGIN_API getPoint(Steinberg::int32 i, Steinberg::int32 &off,
                                           Steinberg::Vst::ParamValue &v) SMTG_OVERRIDE {
        if (i < 0 || static_cast<size_t>(i) >= pts.size()) {
            return Steinberg::kResultFalse;
        }
        off = pts[static_cast<size_t>(i)].off;
        v = pts[static_cast<size_t>(i)].v;
        return Steinberg::kResultOk;
    }
    Steinberg::tresult PLUGIN_API addPoint(Steinberg::int32 off, Steinberg::Vst::ParamValue v,
                                           Steinberg::int32 &index) SMTG_OVERRIDE {
        index = static_cast<Steinberg::int32>(pts.size());
        pts.push_back({off, v});
        return Steinberg::kResultOk;
    }
    Steinberg::tresult PLUGIN_API queryInterface(const Steinberg::TUID, void **) SMTG_OVERRIDE {
        return Steinberg::kNoInterface;
    }
    Steinberg::uint32 PLUGIN_API addRef() SMTG_OVERRIDE {
        return 1;
    }
    Steinberg::uint32 PLUGIN_API release() SMTG_OVERRIDE {
        return 1;
    }
};

struct SimpleParameterChanges : Steinberg::Vst::IParameterChanges {
    std::vector<std::unique_ptr<SimpleParamValueQueue>> qs;

    Steinberg::int32 PLUGIN_API getParameterCount() SMTG_OVERRIDE {
        return static_cast<Steinberg::int32>(qs.size());
    }
    Steinberg::Vst::IParamValueQueue *PLUGIN_API getParameterData(Steinberg::int32 i) SMTG_OVERRIDE {
        if (i < 0 || static_cast<size_t>(i) >= qs.size()) {
            return nullptr;
        }
        return qs[static_cast<size_t>(i)].get();
    }
    Steinberg::Vst::IParamValueQueue *PLUGIN_API addParameterData(const Steinberg::Vst::ParamID &id,
                                                                  Steinberg::int32 &index) SMTG_OVERRIDE {
        for (size_t i = 0; i < qs.size(); ++i) {
            if (qs[i]->id == id) {
                index = static_cast<Steinberg::int32>(i);
                return qs[i].get();
            }
        }
        qs.push_back(std::make_unique<SimpleParamValueQueue>());
        qs.back()->id = id;
        index = static_cast<Steinberg::int32>(qs.size() - 1);
        return qs.back().get();
    }
    Steinberg::tresult PLUGIN_API queryInterface(const Steinberg::TUID, void **) SMTG_OVERRIDE {
        return Steinberg::kNoInterface;
    }
    Steinberg::uint32 PLUGIN_API addRef() SMTG_OVERRIDE {
        return 1;
    }
    Steinberg::uint32 PLUGIN_API release() SMTG_OVERRIDE {
        return 1;
    }
};

} // namespace

bool parse_vst3_uri(const std::string &uri, std::string &out_bundle_path, std::string &out_class_id) {
    out_bundle_path.clear();
    out_class_id.clear();

    if (uri.empty()) {
        return false;
    }

    const std::string lower = to_lower_ascii(uri);
    if (lower.rfind("vst3://", 0) == 0) {
        const std::string rest = uri.substr(7);
        if (rest.empty()) {
            return false;
        }
        const size_t hash_pos = rest.rfind('#');
        std::string bundle = (hash_pos == std::string::npos) ? rest : rest.substr(0, hash_pos);
        std::string class_id = (hash_pos == std::string::npos) ? std::string() : rest.substr(hash_pos + 1);
        if (!ends_with_vst3(bundle)) {
            return false;
        }
        out_bundle_path = std::move(bundle);
        out_class_id = std::move(class_id);
        return true;
    }

    // Reject other scheme-based URIs (LV2 / CLAP / AU / dummy://)
    if (uri.find("://") != std::string::npos) {
        return false;
    }
    const size_t hash_pos = uri.rfind('#');
    std::string bundle = (hash_pos == std::string::npos) ? uri : uri.substr(0, hash_pos);
    std::string class_id = (hash_pos == std::string::npos) ? std::string() : uri.substr(hash_pos + 1);

    if (!ends_with_vst3(bundle)) {
        return false;
    }
    out_bundle_path = std::move(bundle);
    out_class_id = std::move(class_id);
    return true;
}

bool resolve_vst3_uri(const std::string &search_path, const std::string &uri, std::string &out_bundle_path,
                      std::string &out_class_id) {
    if (!parse_vst3_uri(uri, out_bundle_path, out_class_id)) {
        return false;
    }

    if (to_lower_ascii(uri).rfind("vst3://", 0) != 0) {
        return true;
    }

    const std::string target_name = to_lower_ascii(fs::path(out_bundle_path).filename().string());
    const auto bundles = discover_vst3_bundles(search_path);
    for (const auto &bundle_path : bundles) {
        if (to_lower_ascii(fs::path(bundle_path).filename().string()) == target_name) {
            out_bundle_path = bundle_path;
            return true;
        }
    }

    out_bundle_path.clear();
    return false;
}

std::vector<Vst3PluginInfo> scan_plugins(const std::string &search_path, bool include_names) {
    (void)include_names;
    std::vector<Vst3PluginInfo> result;
    std::unordered_set<std::string> seen_uris;
    const auto bundles = discover_vst3_bundles(search_path);

    for (const auto &bundle_path : bundles) {
        std::string error;
        VST3::Hosting::Module::Ptr plugin_module = VST3::Hosting::Module::create(bundle_path, error);
        if (!plugin_module) {
            std::fprintf(stderr, "VST3: failed to load module: %s (%s)\n", bundle_path.c_str(), error.c_str());
            continue;
        }
        auto factory = plugin_module->getFactory();
        std::vector<VST3::Hosting::ClassInfo> audio_classes;
        for (const auto &ci : factory.classInfos()) {
            if (ci.category() == kVstAudioEffectClass) {
                audio_classes.push_back(ci);
            }
        }
        const std::string bundle_name = fs::path(bundle_path).filename().string();
        for (const auto &ci : audio_classes) {
            const std::string uri = (audio_classes.size() == 1) ? ("vst3://" + bundle_name)
                                                                : ("vst3://" + bundle_name + "#" + ci.ID().toString());
            if (!seen_uris.insert(uri).second) {
                continue;
            }
            Vst3PluginInfo info{};
            info.uri = uri;
            info.name = ci.name();
            result.push_back(std::move(info));
        }
    }
    return result;
}

std::string resolve_plugin_name(const std::string &search_path, const std::string &uri) {
    std::string bundle_path;
    std::string class_id;
    if (!resolve_vst3_uri(search_path, uri, bundle_path, class_id)) {
        return {};
    }
    std::string error;
    VST3::Hosting::Module::Ptr plugin_module = VST3::Hosting::Module::create(bundle_path, error);
    if (!plugin_module) {
        return {};
    }
    auto factory = plugin_module->getFactory();
    for (const auto &ci : factory.classInfos()) {
        if (ci.category() != kVstAudioEffectClass) {
            continue;
        }
        if (class_id.empty() || ci.ID().toString() == class_id) {
            return ci.name();
        }
    }
    return {};
}

// ===== Vst3Host =====

Vst3Host::Vst3Host(double sample_rate, int32_t block_size, std::string p_search_path)
    : search_path(std::move(p_search_path)) {
    state.sample_rate = sample_rate > 0.0 ? sample_rate : 48000.0;
    state.block_size = block_size > 0 ? block_size : 512;
}

Vst3Host::~Vst3Host() {
    clear_plugin();
}

void Vst3Host::clear_plugin() {
    if (state.processor && state.processing) {
        state.processor->setProcessing(false);
        state.processing = false;
    }
    if (state.component && state.active) {
        state.component->setActive(false);
        state.active = false;
    }
    if (state.component && state.controller) {
        FUnknownPtr<IConnectionPoint> cp1(state.component);
        FUnknownPtr<IConnectionPoint> cp2(state.controller);
        if (cp1 && cp2) {
            cp1->disconnect(cp2);
            cp2->disconnect(cp1);
        }
    }
    if (state.controller) {
        state.controller = nullptr;
    }
    state.processor = nullptr;
    if (state.component) {
        state.component = nullptr;
    }
    if (state.plug_provider) {
        state.plug_provider->release();
        state.plug_provider = nullptr;
    }
    if (state.module) {
        state.module.reset();
    }

    audio_in_map.clear();
    audio_out_map.clear();
    midi_in_map.clear();
    midi_out_map.clear();
    audio_in_buffers.clear();
    audio_out_buffers.clear();
    audio_in_ptrs.clear();
    audio_out_ptrs.clear();
    {
        std::lock_guard<std::mutex> lock(midi_in_mutex);
        midi_in_queues.clear();
    }
    {
        std::lock_guard<std::mutex> lock(midi_out_mutex);
        midi_out_queues.clear();
    }
    {
        std::lock_guard<std::mutex> lock(param_mutex);
        parameter_input_buffer.clear();
        parameter_output_buffer.clear();
        parameter_inputs.clear();
        parameter_outputs.clear();
    }
    state.has_class = false;
}

bool Vst3Host::load_plugin(const std::string &uri) {
    clear_plugin();

    if (!resolve_vst3_uri(search_path, uri, plugin_path, plugin_class_id)) {
        return false;
    }

    std::string error;
    state.module = VST3::Hosting::Module::create(plugin_path, error);
    if (!state.module) {
        std::fprintf(stderr, "VST3: failed to load module: %s (%s)\n", plugin_path.c_str(), error.c_str());
        return false;
    }

    auto factory = state.module->getFactory();
    factory.setHostContext(&state.host_app);

    state.has_class = false;
    for (const auto &ci : factory.classInfos()) {
        if (ci.category() != kVstAudioEffectClass) {
            continue;
        }
        if (plugin_class_id.empty() || ci.ID().toString() == plugin_class_id) {
            state.chosen_class = ci;
            state.has_class = true;
            break;
        }
    }
    if (!state.has_class) {
        std::fprintf(stderr, "VST3: no matching audio effect class in %s\n", plugin_path.c_str());
        clear_plugin();
        return false;
    }

    state.plug_provider = new PlugProvider(factory, state.chosen_class, true);
    if (!state.plug_provider->initialize()) {
        std::fprintf(stderr, "VST3: could not initialize plugin exported by %s\n", plugin_path.c_str());
        clear_plugin();
        return false;
    }

    state.component = state.plug_provider->getComponentPtr();
    state.controller = state.plug_provider->getControllerPtr();
    state.processor = FUnknownPtr<IAudioProcessor>(state.component);
    if (!state.component || !state.processor) {
        std::fprintf(stderr, "VST3: component has no IAudioProcessor\n");
        clear_plugin();
        return false;
    }

    ResizableMemoryIBStream memory_state;
    if (state.component->getState(&memory_state) == kResultOk) {
        memory_state.seek(0, IBStream::kIBSeekSet, nullptr);
        if (state.controller) {
            state.controller->setComponentState(&memory_state);
        }
    }

    if (state.component && state.controller) {
        FUnknownPtr<IConnectionPoint> cp1(state.component);
        FUnknownPtr<IConnectionPoint> cp2(state.controller);
        if (cp1 && cp2) {
            cp1->connect(cp2);
            cp2->connect(cp1);
        }
    }

    auto activate_all = [&](MediaTypes mt, BusDirections dir) {
        const int32 n = state.component->getBusCount(mt, dir);
        for (int32 i = 0; i < n; ++i) {
            BusInfo bi{};
            if (state.component->getBusInfo(mt, dir, i, bi) == kResultOk) {
                if ((bi.flags & BusInfo::kDefaultActive) != 0) {
                    state.component->activateBus(mt, dir, i, true);
                }
            }
        }
    };
    activate_all(MediaTypes::kAudio, BusDirections::kInput);
    activate_all(MediaTypes::kAudio, BusDirections::kOutput);
    activate_all(MediaTypes::kEvent, BusDirections::kInput);
    activate_all(MediaTypes::kEvent, BusDirections::kOutput);

    std::vector<SpeakerArrangement> in_arrs;
    std::vector<SpeakerArrangement> out_arrs;
    auto query_arrs = [&](MediaTypes mt, BusDirections dir, std::vector<SpeakerArrangement> &arrs) {
        const int32 n = state.component->getBusCount(mt, dir);
        arrs.resize(static_cast<size_t>(std::max<int32>(n, 0)));
        for (int32 i = 0; i < n; ++i) {
            SpeakerArrangement a{};
            if (state.processor->getBusArrangement(dir, i, a) != kResultOk) {
                BusInfo bi{};
                state.component->getBusInfo(mt, dir, i, bi);
                a = (bi.channelCount == 1) ? SpeakerArr::kMono : SpeakerArr::kStereo;
            }
            arrs[static_cast<size_t>(i)] = a;
        }
    };
    query_arrs(MediaTypes::kAudio, BusDirections::kInput, in_arrs);
    query_arrs(MediaTypes::kAudio, BusDirections::kOutput, out_arrs);

    state.processor->setBusArrangements(in_arrs.empty() ? nullptr : in_arrs.data(), static_cast<int32>(in_arrs.size()),
                                        out_arrs.empty() ? nullptr : out_arrs.data(),
                                        static_cast<int32>(out_arrs.size()));

    ProcessSetup setup{};
    setup.processMode = kRealtime;
    setup.symbolicSampleSize = kSample32;
    setup.maxSamplesPerBlock = state.block_size;
    setup.sampleRate = state.sample_rate;
    if (state.processor->setupProcessing(setup) != kResultOk) {
        std::fprintf(stderr, "VST3: setupProcessing failed\n");
        clear_plugin();
        return false;
    }

    // Build parameter metadata cache
    std::unordered_set<std::string> used_in_syms;
    std::unordered_set<std::string> used_out_syms;
    if (state.controller) {
        const int32 count = state.controller->getParameterCount();
        for (int32 i = 0; i < count; ++i) {
            ParameterInfo pi{};
            if (state.controller->getParameterInfo(i, pi) != kResultOk) {
                continue;
            }
            if ((pi.flags & ParameterInfo::kIsHidden) != 0) {
                continue;
            }

            const bool is_read_only = (pi.flags & ParameterInfo::kIsReadOnly) != 0;

            Vst3ParameterBuffer buf{};
            buf.id = pi.id;
            buf.value = state.controller->getParamNormalized(pi.id);
            buf.dirty = false;

            Vst3Parameter param{};
            param.id = pi.id;
            param.title = ustring_to_ascii(pi.title);
            param.short_title = ustring_to_ascii(pi.shortTitle);
            param.units = ustring_to_ascii(pi.units);
            param.symbol =
                make_param_symbol(param.short_title, param.title, pi.id, is_read_only ? used_out_syms : used_in_syms);
            param.step_count = pi.stepCount;
            param.default_normalized_value = static_cast<float>(pi.defaultNormalizedValue);
            param.unit_id = pi.unitId;
            param.can_automate = (pi.flags & ParameterInfo::kCanAutomate) != 0;
            param.is_read_only = is_read_only;
            param.is_wrap_around = (pi.flags & ParameterInfo::kIsWrapAround) != 0;
            param.is_list = (pi.flags & ParameterInfo::kIsList) != 0;
            param.is_hidden = (pi.flags & ParameterInfo::kIsHidden) != 0;
            param.is_program_change = (pi.flags & ParameterInfo::kIsProgramChange) != 0;
            param.is_bypass = (pi.flags & ParameterInfo::kIsBypass) != 0;

            if ((param.is_list || param.step_count > 1) && param.step_count > 0 && param.step_count <= 64) {
                for (int32 step = 0; step <= param.step_count; ++step) {
                    const double norm = static_cast<double>(step) / static_cast<double>(param.step_count);
                    String128 label{};
                    if (state.controller->getParamStringByValue(pi.id, norm, label) == kResultOk) {
                        std::string text = ustring_to_ascii(label);
                        if (!text.empty()) {
                            param.choices.emplace_back(std::move(text), static_cast<float>(norm));
                        }
                    }
                }
            }

            if (is_read_only) {
                parameter_output_buffer.push_back(buf);
                parameter_outputs.push_back(std::move(param));
            } else {
                parameter_input_buffer.push_back(buf);
                parameter_inputs.push_back(std::move(param));
            }
        }
    }

    return true;
}

bool Vst3Host::prepare(int32_t p_frames) {
    if (!state.component || !state.processor) {
        return false;
    }
    if (p_frames <= 0) {
        p_frames = state.block_size > 0 ? state.block_size : 512;
    }
    if (p_frames != state.block_size) {
        const bool was_active = state.active;
        if (was_active) {
            deactivate();
        }
        state.block_size = p_frames;
        ProcessSetup setup{};
        setup.processMode = kRealtime;
        setup.symbolicSampleSize = kSample32;
        setup.maxSamplesPerBlock = state.block_size;
        setup.sampleRate = state.sample_rate;
        if (state.processor->setupProcessing(setup) != kResultOk) {
            return false;
        }
        if (was_active) {
            activate();
        }
    }

    midi_in_map.clear();
    midi_out_map.clear();
    audio_in_map.clear();
    audio_out_map.clear();

    const int32 event_in_buses = state.component->getBusCount(MediaTypes::kEvent, BusDirections::kInput);
    for (int32 bus = 0; bus < event_in_buses; ++bus) {
        BusInfo info{};
        if (state.component->getBusInfo(MediaTypes::kEvent, BusDirections::kInput, bus, info) == kResultOk) {
            const int32 count = std::max<int32>(info.channelCount, 1);
            for (int32 ch = 0; ch < count; ++ch) {
                midi_in_map.push_back({bus, ch});
            }
        }
    }

    const int32 event_out_buses = state.component->getBusCount(MediaTypes::kEvent, BusDirections::kOutput);
    for (int32 bus = 0; bus < event_out_buses; ++bus) {
        BusInfo info{};
        if (state.component->getBusInfo(MediaTypes::kEvent, BusDirections::kOutput, bus, info) == kResultOk) {
            const int32 count = std::max<int32>(info.channelCount, 1);
            for (int32 ch = 0; ch < count; ++ch) {
                midi_out_map.push_back({bus, ch});
            }
        }
    }

    {
        std::lock_guard<std::mutex> lock(midi_in_mutex);
        midi_in_queues.assign(midi_in_map.size(), {});
    }
    {
        std::lock_guard<std::mutex> lock(midi_out_mutex);
        midi_out_queues.assign(midi_out_map.size(), {});
    }

    const int32 num_audio_bus_in = state.component->getBusCount(MediaTypes::kAudio, BusDirections::kInput);
    for (int32 bus = 0; bus < num_audio_bus_in; ++bus) {
        BusInfo info{};
        if (state.component->getBusInfo(MediaTypes::kAudio, BusDirections::kInput, bus, info) == kResultOk) {
            for (int32 ch = 0; ch < info.channelCount; ++ch) {
                audio_in_map.push_back({bus, ch});
            }
        }
    }

    const int32 num_audio_bus_out = state.component->getBusCount(MediaTypes::kAudio, BusDirections::kOutput);
    for (int32 bus = 0; bus < num_audio_bus_out; ++bus) {
        BusInfo info{};
        if (state.component->getBusInfo(MediaTypes::kAudio, BusDirections::kOutput, bus, info) == kResultOk) {
            for (int32 ch = 0; ch < info.channelCount; ++ch) {
                audio_out_map.push_back({bus, ch});
            }
        }
    }

    audio_in_buffers.assign(audio_in_map.size(), std::vector<float>(static_cast<size_t>(state.block_size), 0.0f));
    audio_out_buffers.assign(audio_out_map.size(), std::vector<float>(static_cast<size_t>(state.block_size), 0.0f));
    audio_in_ptrs.resize(audio_in_buffers.size(), nullptr);
    audio_out_ptrs.resize(audio_out_buffers.size(), nullptr);
    for (size_t i = 0; i < audio_in_buffers.size(); ++i) {
        audio_in_ptrs[i] = audio_in_buffers[i].data();
    }
    for (size_t i = 0; i < audio_out_buffers.size(); ++i) {
        audio_out_ptrs[i] = audio_out_buffers[i].data();
    }

    return true;
}

bool Vst3Host::activate() {
    if (!state.component || !state.processor) {
        return false;
    }
    if (!state.active) {
        if (state.component->setActive(true) != kResultOk) {
            return false;
        }
        state.active = true;
    }
    if (!state.processing) {
        state.processor->setProcessing(true);
        state.processing = true;
    }
    return true;
}

void Vst3Host::deactivate() {
    if (!state.component || !state.processor) {
        return;
    }
    if (state.processing) {
        state.processor->setProcessing(false);
        state.processing = false;
    }
    if (state.active) {
        state.component->setActive(false);
        state.active = false;
    }
}

int32_t Vst3Host::perform(int32_t p_frames) {
    if (!state.component || !state.processor || !state.processing || p_frames <= 0) {
        return 0;
    }
    const int32_t frames = std::min(p_frames, state.block_size);

    const int32 in_bus_count = state.component->getBusCount(MediaTypes::kAudio, BusDirections::kInput);
    const int32 out_bus_count = state.component->getBusCount(MediaTypes::kAudio, BusDirections::kOutput);

    std::vector<AudioBusBuffers> in_buses(static_cast<size_t>(std::max<int32>(in_bus_count, 0)));
    std::vector<AudioBusBuffers> out_buses(static_cast<size_t>(std::max<int32>(out_bus_count, 0)));
    std::vector<std::vector<float *>> in_chan_ptrs(in_buses.size());
    std::vector<std::vector<float *>> out_chan_ptrs(out_buses.size());

    size_t lin_in_idx = 0;
    for (int32 b = 0; b < in_bus_count; ++b) {
        BusInfo bi{};
        state.component->getBusInfo(MediaTypes::kAudio, BusDirections::kInput, b, bi);
        const int32 c = std::max<int32>(bi.channelCount, 0);
        in_chan_ptrs[static_cast<size_t>(b)].resize(static_cast<size_t>(c), nullptr);
        for (int32 ch = 0; ch < c; ++ch) {
            if (lin_in_idx < audio_in_ptrs.size()) {
                in_chan_ptrs[static_cast<size_t>(b)][static_cast<size_t>(ch)] = audio_in_ptrs[lin_in_idx++];
            }
        }
        in_buses[static_cast<size_t>(b)].numChannels = c;
        in_buses[static_cast<size_t>(b)].silenceFlags = 0;
        in_buses[static_cast<size_t>(b)].channelBuffers32 =
            (c > 0) ? in_chan_ptrs[static_cast<size_t>(b)].data() : nullptr;
    }

    size_t lin_out_idx = 0;
    for (int32 b = 0; b < out_bus_count; ++b) {
        BusInfo bi{};
        state.component->getBusInfo(MediaTypes::kAudio, BusDirections::kOutput, b, bi);
        const int32 c = std::max<int32>(bi.channelCount, 0);
        out_chan_ptrs[static_cast<size_t>(b)].resize(static_cast<size_t>(c), nullptr);
        for (int32 ch = 0; ch < c; ++ch) {
            if (lin_out_idx < audio_out_ptrs.size()) {
                out_chan_ptrs[static_cast<size_t>(b)][static_cast<size_t>(ch)] = audio_out_ptrs[lin_out_idx++];
            }
        }
        out_buses[static_cast<size_t>(b)].numChannels = c;
        out_buses[static_cast<size_t>(b)].silenceFlags = 0;
        out_buses[static_cast<size_t>(b)].channelBuffers32 =
            (c > 0) ? out_chan_ptrs[static_cast<size_t>(b)].data() : nullptr;
    }

    SimpleEventList in_events;
    const int32 evt_in_bus_count = state.component->getBusCount(MediaTypes::kEvent, BusDirections::kInput);
    {
        std::vector<std::deque<AudioPluginHostMidiEvent>> local_queues;
        {
            std::lock_guard<std::mutex> lock(midi_in_mutex);
            local_queues.resize(midi_in_queues.size());
            for (size_t i = 0; i < midi_in_queues.size(); ++i) {
                local_queues[i].swap(midi_in_queues[i]);
            }
        }
        for (size_t lin_midi = 0; lin_midi < local_queues.size(); ++lin_midi) {
            for (const auto &me : local_queues[lin_midi]) {
                const uint8_t status = me.data[0] & 0xF0u;
                const uint8_t chan = me.data[0] & 0x0Fu;
                Event e{};
                e.busIndex = (lin_midi < midi_in_map.size()) ? midi_in_map[lin_midi].bus : 0;
                e.sampleOffset = std::clamp<int32_t>(me.frame, 0, frames - 1);

                if (status == 0x90u && me.data[2] != 0u) {
                    e.type = Event::kNoteOnEvent;
                    e.noteOn.channel = static_cast<int16>(chan);
                    e.noteOn.pitch = static_cast<int16>(me.data[1]);
                    e.noteOn.velocity = static_cast<float>(me.data[2]) / 127.0f;
                    e.noteOn.noteId = -1;
                } else if (status == 0x80u || (status == 0x90u && me.data[2] == 0u)) {
                    e.type = Event::kNoteOffEvent;
                    e.noteOff.channel = static_cast<int16>(chan);
                    e.noteOff.pitch = static_cast<int16>(me.data[1]);
                    e.noteOff.velocity = static_cast<float>(me.data[2]) / 127.0f;
                    e.noteOff.noteId = -1;
                } else {
                    continue;
                }
                in_events.addEvent(e);
            }
        }
    }

    SimpleEventList out_events;
    SimpleParameterChanges param_changes;
    SimpleParameterChanges out_param_changes;
    bool has_changes = false;
    {
        std::lock_guard<std::mutex> lock(param_mutex);
        for (auto &p : parameter_input_buffer) {
            if (!p.dirty) {
                continue;
            }
            p.dirty = false;
            has_changes = true;
            if (state.controller) {
                state.controller->setParamNormalized(p.id, p.value);
            }
            int32 qi = 0;
            int32 dummy = 0;
            if (auto *q = param_changes.addParameterData(p.id, qi)) {
                q->addPoint(0, static_cast<ParamValue>(p.value), dummy);
            }
        }
    }

    state.pd = {};
    state.pd.processMode = kRealtime;
    state.pd.symbolicSampleSize = kSample32;
    state.pd.numSamples = frames;
    state.pd.numInputs = static_cast<int32>(in_buses.size());
    state.pd.numOutputs = static_cast<int32>(out_buses.size());
    state.pd.inputs = in_buses.empty() ? nullptr : in_buses.data();
    state.pd.outputs = out_buses.empty() ? nullptr : out_buses.data();
    state.pd.inputParameterChanges = has_changes ? &param_changes : nullptr;
    state.pd.outputParameterChanges = &out_param_changes;
    state.pd.inputEvents = (evt_in_bus_count > 0) ? &in_events : nullptr;
    state.pd.outputEvents = &out_events;

    if (state.processor->process(state.pd) != kResultOk) {
        std::fprintf(stderr, "VST3: process() failed\n");
        return 0;
    }

    // Update output parameter values if the plugin reported changes
    const int32 out_pc = out_param_changes.getParameterCount();
    if (out_pc > 0) {
        std::lock_guard<std::mutex> lock(param_mutex);
        for (int32 i = 0; i < out_pc; ++i) {
            auto *q = out_param_changes.getParameterData(i);
            if (!q || q->getPointCount() <= 0) {
                continue;
            }
            int32 off = 0;
            ParamValue val = 0.0;
            if (q->getPoint(q->getPointCount() - 1, off, val) == kResultOk) {
                const ParamID pid = q->getParameterId();
                for (auto &ob : parameter_output_buffer) {
                    if (ob.id == pid) {
                        ob.value = val;
                    }
                }
            }
        }
    }

    // Emit MIDI out events
    const int32 num_out_events = out_events.getEventCount();
    if (num_out_events > 0) {
        std::lock_guard<std::mutex> lock(midi_out_mutex);
        if (!midi_out_queues.empty()) {
            for (int32 i = 0; i < num_out_events; ++i) {
                Event e{};
                if (out_events.getEvent(i, e) != kResultOk) {
                    continue;
                }
                AudioPluginHostMidiEvent me{};
                me.frame = std::clamp<int32_t>(e.sampleOffset, 0, frames - 1);
                me.size = 3;
                if (e.type == Event::kNoteOnEvent) {
                    me.data[0] = static_cast<uint8_t>(0x90u | (e.noteOn.channel & 0x0Fu));
                    me.data[1] = static_cast<uint8_t>(e.noteOn.pitch & 0x7Fu);
                    me.data[2] = static_cast<uint8_t>(
                        std::clamp<int>(static_cast<int>(std::lround(e.noteOn.velocity * 127.0f)), 0, 127));
                } else if (e.type == Event::kNoteOffEvent) {
                    me.data[0] = static_cast<uint8_t>(0x80u | (e.noteOff.channel & 0x0Fu));
                    me.data[1] = static_cast<uint8_t>(e.noteOff.pitch & 0x7Fu);
                    me.data[2] = static_cast<uint8_t>(
                        std::clamp<int>(static_cast<int>(std::lround(e.noteOff.velocity * 127.0f)), 0, 127));
                } else {
                    continue;
                }
                midi_out_queues[0].push_back(me);
            }
        }
    }

    return frames;
}

int32_t Vst3Host::get_input_channel_count() const {
    return static_cast<int32_t>(audio_in_ptrs.size());
}

int32_t Vst3Host::get_output_channel_count() const {
    return static_cast<int32_t>(audio_out_ptrs.size());
}

float *Vst3Host::get_input_channel_buffer(int32_t p_channel) {
    if (p_channel < 0 || static_cast<size_t>(p_channel) >= audio_in_ptrs.size()) {
        return nullptr;
    }
    return audio_in_ptrs[static_cast<size_t>(p_channel)];
}

float *Vst3Host::get_output_channel_buffer(int32_t p_channel) {
    if (p_channel < 0 || static_cast<size_t>(p_channel) >= audio_out_ptrs.size()) {
        return nullptr;
    }
    return audio_out_ptrs[static_cast<size_t>(p_channel)];
}

int32_t Vst3Host::get_input_midi_count() const {
    return static_cast<int32_t>(midi_in_map.size());
}

int32_t Vst3Host::get_output_midi_count() const {
    return static_cast<int32_t>(midi_out_map.size());
}

void Vst3Host::write_midi_in(int32_t p_bus, const AudioPluginHostMidiEvent &p_event) {
    std::lock_guard<std::mutex> lock(midi_in_mutex);
    if (p_bus < 0 || static_cast<size_t>(p_bus) >= midi_in_queues.size()) {
        return;
    }
    midi_in_queues[static_cast<size_t>(p_bus)].push_back(p_event);
}

bool Vst3Host::read_midi_out(int32_t p_bus, AudioPluginHostMidiEvent &p_event) {
    std::lock_guard<std::mutex> lock(midi_out_mutex);
    if (p_bus < 0 || static_cast<size_t>(p_bus) >= midi_out_queues.size()) {
        return false;
    }
    auto &q = midi_out_queues[static_cast<size_t>(p_bus)];
    if (q.empty()) {
        return false;
    }
    p_event = q.front();
    q.pop_front();
    return true;
}

int32_t Vst3Host::get_input_parameter_count() const {
    return static_cast<int32_t>(parameter_inputs.size());
}

int32_t Vst3Host::get_output_parameter_count() const {
    return static_cast<int32_t>(parameter_outputs.size());
}

bool Vst3Host::fill_parameter_info(const Vst3Parameter &param, int32_t index, bool is_output,
                                   AudioPluginHostParamInfo *out_info) {
    if (!out_info) {
        return false;
    }
    std::memset(out_info, 0, sizeof(*out_info));
    out_info->index = index;
    out_info->id = param.id;
    out_info->symbol = dup_cstr(param.symbol);
    out_info->name = dup_cstr(param.title);
    out_info->module = dup_cstr("");
    out_info->unit = dup_cstr(param.units);
    out_info->min_value = 0.0f;
    out_info->max_value = 1.0f;
    out_info->default_value = param.default_normalized_value;
    out_info->step_count = param.step_count;

    uint32_t flags = AUDIO_PLUGIN_HOST_PARAM_FLAG_NORMALIZED;
    if (param.can_automate) {
        flags |= AUDIO_PLUGIN_HOST_PARAM_FLAG_AUTOMATABLE;
    }
    if (is_output || param.is_read_only) {
        flags |= AUDIO_PLUGIN_HOST_PARAM_FLAG_READ_ONLY;
    }
    if (param.is_wrap_around) {
        flags |= AUDIO_PLUGIN_HOST_PARAM_FLAG_WRAP_AROUND;
    }
    if (param.is_bypass) {
        flags |= AUDIO_PLUGIN_HOST_PARAM_FLAG_BYPASS;
    }
    if (param.is_hidden) {
        flags |= AUDIO_PLUGIN_HOST_PARAM_FLAG_HIDDEN;
    }
    if (param.step_count == 1) {
        flags |= AUDIO_PLUGIN_HOST_PARAM_FLAG_TOGGLE | AUDIO_PLUGIN_HOST_PARAM_FLAG_STEPPED;
    } else if (param.step_count > 1) {
        flags |= AUDIO_PLUGIN_HOST_PARAM_FLAG_STEPPED;
    }
    if (param.is_list || !param.choices.empty()) {
        flags |= AUDIO_PLUGIN_HOST_PARAM_FLAG_ENUMERATION;
    }
    out_info->flags = flags;

    if (!param.choices.empty()) {
        out_info->choice_count = param.choices.size();
        out_info->choices = static_cast<AudioPluginHostParamChoice *>(
            std::calloc(param.choices.size(), sizeof(AudioPluginHostParamChoice)));
        if (out_info->choices) {
            for (size_t i = 0; i < param.choices.size(); ++i) {
                out_info->choices[i].label = dup_cstr(param.choices[i].first);
                out_info->choices[i].value = param.choices[i].second;
            }
        } else {
            out_info->choice_count = 0;
        }
    }
    return true;
}

bool Vst3Host::get_input_parameter_info(int32_t p_index, AudioPluginHostParamInfo *out_info) const {
    if (p_index < 0 || static_cast<size_t>(p_index) >= parameter_inputs.size()) {
        return false;
    }
    return fill_parameter_info(parameter_inputs[static_cast<size_t>(p_index)], p_index, false, out_info);
}

bool Vst3Host::get_output_parameter_info(int32_t p_index, AudioPluginHostParamInfo *out_info) const {
    if (p_index < 0 || static_cast<size_t>(p_index) >= parameter_outputs.size()) {
        return false;
    }
    return fill_parameter_info(parameter_outputs[static_cast<size_t>(p_index)], p_index, true, out_info);
}

void Vst3Host::free_parameter_info(AudioPluginHostParamInfo *info) {
    if (!info) {
        return;
    }
    std::free(const_cast<char *>(info->symbol));
    std::free(const_cast<char *>(info->name));
    std::free(const_cast<char *>(info->module));
    std::free(const_cast<char *>(info->unit));
    if (info->choices) {
        for (size_t i = 0; i < info->choice_count; ++i) {
            std::free(const_cast<char *>(info->choices[i].label));
        }
        std::free(info->choices);
    }
    std::memset(info, 0, sizeof(*info));
}

float Vst3Host::get_input_parameter_value(int32_t p_index) {
    std::lock_guard<std::mutex> lock(param_mutex);
    if (p_index < 0 || static_cast<size_t>(p_index) >= parameter_input_buffer.size()) {
        return 0.0f;
    }
    return static_cast<float>(parameter_input_buffer[static_cast<size_t>(p_index)].value);
}

void Vst3Host::set_input_parameter_value(int32_t p_index, float p_value) {
    std::lock_guard<std::mutex> lock(param_mutex);
    if (p_index < 0 || static_cast<size_t>(p_index) >= parameter_input_buffer.size()) {
        return;
    }
    auto &buf = parameter_input_buffer[static_cast<size_t>(p_index)];
    buf.value = std::clamp<double>(static_cast<double>(p_value), 0.0, 1.0);
    buf.dirty = true;
}

float Vst3Host::get_output_parameter_value(int32_t p_index) {
    std::lock_guard<std::mutex> lock(param_mutex);
    if (p_index < 0 || static_cast<size_t>(p_index) >= parameter_output_buffer.size()) {
        return 0.0f;
    }
    return static_cast<float>(parameter_output_buffer[static_cast<size_t>(p_index)].value);
}

void Vst3Host::set_output_parameter_value(int32_t p_index, float p_value) {
    std::lock_guard<std::mutex> lock(param_mutex);
    if (p_index < 0 || static_cast<size_t>(p_index) >= parameter_output_buffer.size()) {
        return;
    }
    parameter_output_buffer[static_cast<size_t>(p_index)].value =
        std::clamp<double>(static_cast<double>(p_value), 0.0, 1.0);
}

void Vst3Host::dump_info() const {
    if (!state.has_class) {
        return;
    }
    std::cout << "VST3 Plugin: " << state.chosen_class.name() << "\n";
    std::cout << "  Class ID: " << state.chosen_class.ID().toString() << "\n";
    std::cout << "  Vendor: " << state.chosen_class.vendor() << "\n";
    std::cout << "  Version: " << state.chosen_class.version() << "\n";
    std::cout << "  Audio Channels: in=" << audio_in_ptrs.size() << ", out=" << audio_out_ptrs.size() << "\n";
    std::cout << "  MIDI Buses: in=" << midi_in_map.size() << ", out=" << midi_out_map.size() << "\n";
    std::cout << "  Parameters: " << parameter_inputs.size() << " input, " << parameter_outputs.size() << " output\n";
}

} // namespace vst3_backend
