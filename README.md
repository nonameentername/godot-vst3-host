godot-vst3-host
===============

[![builds](https://github.com/nonameentername/godot-vst3-host/actions/workflows/builds.yml/badge.svg)](https://github.com/nonameentername/godot-vst3-host/actions/workflows/builds.yml)
[![docker_builds](https://github.com/nonameentername/godot-vst3-host/actions/workflows/build_images.yml/badge.svg)](https://github.com/nonameentername/godot-vst3-host/actions/workflows/build_images.yml)

VST3 audio plugin backend for [godot-audio-plugin-host](https://github.com/nonameentername/godot-audio-plugin-host).

This repository builds the dynamic `audio_plugin_host_vst3` backend library loaded at runtime by `godot-audio-plugin-host` (both inside Godot and from the standalone `audio-plugin-host` CLI).

Projects using godot-vst3-host
------------------------------

* [godot-vst3-host-example](https://github.com/nonameentername/godot-vst3-host-example) - Simple godot-vst3-host example.

How to Install
--------------

Install alongside `godot-audio-plugin-host` using `godot-package` or by extracting the release archives into your Godot project:

```gdscript
extends "res://addons/godot-package/package.gd"

func _requirements():
	dependency("nonameentername/godot-audio-plugin-host", {"tag": "v0.1.0-beta.1"})
	dependency("nonameentername/godot-vst3-host", {"tag": "v0.1.0-beta.12"})
```

How to Build
------------

### Local Development Build

1. Initialize git submodules and bootstrap `vcpkg`:

```bash
git submodule update --init --recursive
./modules/vcpkg/bootstrap-vcpkg.sh -disableMetrics
```

2. Build the backend shared library (`vcpkg` automatically installs `audio-plugin-host` and `vst3sdk`):

```bash
make dev-build
```

3. *(Optional)* Run the standalone CLI test or install `godot-audio-plugin-host` via `godot-package` to open/run the project in Godot 4.8:

```bash
# Test via standalone audio-plugin-host CLI:
make test-cli

# Download addons/audio-plugin-host/ via godot-package and run in Godot 4.8:
godot --headless -s package.gd install
make test-godot
```

### All Platforms (Docker)

```bash
# build all platforms
make all

# build for ubuntu
make ubuntu

# build for windows
make mingw

# build for macOS
make osxcross
```
