#ifndef VST3_HOST_H
#define VST3_HOST_H

#include "audio_plugin_host_backend.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/vsttypes.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/plugprovider.h"

namespace vst3_backend {

struct Vst3Parameter {
    uint32_t id{};
    std::string symbol;
    std::string title;
    std::string short_title;
    std::string units;
    int32_t step_count{};
    float default_normalized_value{};
    int32_t unit_id{};
    bool can_automate{};
    bool is_read_only{};
    bool is_wrap_around{};
    bool is_list{};
    bool is_hidden{};
    bool is_program_change{};
    bool is_bypass{};
    std::vector<std::pair<std::string, float>> choices;
};

struct Vst3PluginInfo {
    std::string uri;
    std::string name;
};

struct ChannelMap {
    int32_t bus{};
    int32_t channel{};
};

struct Vst3ParameterBuffer {
    Steinberg::Vst::ParamID id{};
    double value{0.0};
    bool dirty{false};
};

struct State {
    double sample_rate{48000.0};
    int32_t block_size{512};

    VST3::Hosting::ClassInfo chosen_class{};
    bool has_class{false};

    VST3::Hosting::Module::Ptr module;
    Steinberg::FUnknownPtr<Steinberg::Vst::IComponent> component;
    Steinberg::FUnknownPtr<Steinberg::Vst::IAudioProcessor> processor;
    Steinberg::FUnknownPtr<Steinberg::Vst::IEditController> controller;

    Steinberg::Vst::PlugProvider *plug_provider{nullptr};
    Steinberg::Vst::HostApplication host_app;

    bool active{false};
    bool processing{false};

    Steinberg::Vst::ProcessData pd{};

    State() {
        std::memset(&pd, 0, sizeof(pd));
    }
};

bool parse_vst3_uri(const std::string &uri, std::string &out_bundle_path, std::string &out_class_id);
bool resolve_vst3_uri(const std::string &search_path, const std::string &uri, std::string &out_bundle_path,
                      std::string &out_class_id);
std::vector<Vst3PluginInfo> scan_plugins(const std::string &search_path, bool include_names);
std::string resolve_plugin_name(const std::string &search_path, const std::string &uri);

class Vst3Host {
private:
    class HostComponentHandler;
    class HostPlugFrame;

    std::vector<std::vector<float>> audio_in_buffers;
    std::vector<std::vector<float>> audio_out_buffers;
    std::vector<float *> audio_in_ptrs;
    std::vector<float *> audio_out_ptrs;

    std::vector<ChannelMap> audio_in_map;
    std::vector<ChannelMap> audio_out_map;
    std::vector<ChannelMap> midi_in_map;
    std::vector<ChannelMap> midi_out_map;

    std::mutex midi_in_mutex;
    std::vector<std::deque<AudioPluginHostMidiEvent>> midi_in_queues;
    std::mutex midi_out_mutex;
    std::vector<std::deque<AudioPluginHostMidiEvent>> midi_out_queues;

    std::mutex param_mutex;
    std::vector<Vst3ParameterBuffer> parameter_input_buffer;
    std::vector<Vst3ParameterBuffer> parameter_output_buffer;
    std::vector<Vst3Parameter> parameter_inputs;
    std::vector<Vst3Parameter> parameter_outputs;

    State state;
    std::string search_path;
    std::string plugin_path;
    std::string plugin_class_id;

    std::unique_ptr<HostComponentHandler> component_handler;
    std::unique_ptr<HostPlugFrame> plug_frame;
    Steinberg::IPtr<Steinberg::IPlugView> plug_view;
    bool cached_has_ui = false;
    bool ui_open = false;
    AudioPluginHostUiHostCallbacks ui_callbacks{};
    std::atomic<bool> params_rescan_requested{false};

    void clear_plugin();
    void refresh_parameter_values();
    void on_controller_perform_edit(Steinberg::Vst::ParamID id, Steinberg::Vst::ParamValue value);
    void on_controller_restart_component(Steinberg::int32 flags);
    static bool fill_parameter_info(const Vst3Parameter &param, int32_t index, bool is_output,
                                    AudioPluginHostParamInfo *out_info);

public:
    Vst3Host(double sample_rate, int32_t block_size, std::string search_path = {});
    ~Vst3Host();

    Vst3Host(const Vst3Host &) = delete;
    Vst3Host &operator=(const Vst3Host &) = delete;

    bool load_plugin(const std::string &uri);
    bool prepare(int32_t p_frames);
    bool activate();
    void deactivate();
    int32_t perform(int32_t p_frames);

    int32_t get_input_channel_count() const;
    int32_t get_output_channel_count() const;
    float *get_input_channel_buffer(int32_t p_channel);
    float *get_output_channel_buffer(int32_t p_channel);

    int32_t get_input_midi_count() const;
    int32_t get_output_midi_count() const;
    void write_midi_in(int32_t p_bus, const AudioPluginHostMidiEvent &p_event);
    bool read_midi_out(int32_t p_bus, AudioPluginHostMidiEvent &p_event);

    int32_t get_input_parameter_count() const;
    int32_t get_output_parameter_count() const;
    bool get_input_parameter_info(int32_t p_index, AudioPluginHostParamInfo *out_info) const;
    bool get_output_parameter_info(int32_t p_index, AudioPluginHostParamInfo *out_info) const;
    static void free_parameter_info(AudioPluginHostParamInfo *info);

    float get_input_parameter_value(int32_t p_index);
    void set_input_parameter_value(int32_t p_index, float p_value);
    float get_output_parameter_value(int32_t p_index);
    void set_output_parameter_value(int32_t p_index, float p_value);

    void dump_info() const;

    bool get_state(std::vector<uint8_t> &out_data);
    bool set_state(const uint8_t *data, size_t size);

    int has_ui() const;
    bool open_ui(const char *window_api, void *parent_window, const AudioPluginHostUiHostCallbacks *callbacks,
                 int32_t *out_width, int32_t *out_height, int *out_resizable);
    void resize_ui(int32_t width, int32_t height);
    void poll_ui();
    void close_ui();
};

} // namespace vst3_backend

#endif // VST3_HOST_H
