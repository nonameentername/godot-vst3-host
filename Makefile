GODOT ?= godot

all: ubuntu mingw osxcross

godot-install:
	$(GODOT) --headless -s package.gd install

dev-build:
	cmake -S . -B build/dev -DCMAKE_BUILD_TYPE=Debug
	cmake --build build/dev -j
	mkdir -p addons/audio-plugin-host/bin/linux/backends
	cp -f build/dev/backends/libaudio_plugin_host_vst3.so addons/audio-plugin-host/bin/linux/backends/

test-cli: dev-build
	./build/dev/vcpkg_installed/x64-linux/tools/audio-plugin-host/audio-plugin-host \
		--backends-dir ./build/dev/backends \
		--search-path vst3=./build/dev/tests \
		--list | grep 'vst3://simple_plugin.vst3'
	./build/dev/vcpkg_installed/x64-linux/tools/audio-plugin-host/audio-plugin-host \
		--backends-dir ./build/dev/backends \
		--search-path vst3=./build/dev/tests \
		--info --param gain=0.5 --out build/dev/test_vst3.wav \
		'vst3://simple_plugin.vst3'

test-godot: dev-build
	VST3_PATH="$$(realpath build/dev/tests)" \
		$(GODOT) --headless --audio-driver Dummy -s vst3host_run_scene.gd --quit-after 300

format:
	clang-format -i src/*.cpp src/*.h tests/simple_plugin/*.cpp
	@if command -v gdformat >/dev/null 2>&1; then \
		gdformat main.gd package.gd vst3host_run_scene.gd; \
	fi

SHELL_COMMAND = bash

docker-ubuntu:
	docker build -t godot-vst3host-ubuntu ./platform/ubuntu

shell-ubuntu: docker-ubuntu
	docker run -it --rm -v ${CURDIR}:${CURDIR} -w ${CURDIR} godot-vst3host-ubuntu ${SHELL_COMMAND}

ubuntu: ubuntu-debug ubuntu-release

ubuntu-debug:
	$(MAKE) shell-ubuntu SHELL_COMMAND='./platform/ubuntu/build_debug.sh'

ubuntu-release:
	$(MAKE) shell-ubuntu SHELL_COMMAND='./platform/ubuntu/build_release.sh'

docker-mingw:
	docker build -t godot-vst3host-mingw ./platform/mingw

shell-mingw: docker-mingw
	docker run -it --rm -v ${CURDIR}:${CURDIR} -w ${CURDIR} godot-vst3host-mingw ${SHELL_COMMAND}

mingw: mingw-debug mingw-release

mingw-debug:
	$(MAKE) shell-mingw SHELL_COMMAND='./platform/mingw/build_debug.sh'

mingw-release:
	$(MAKE) shell-mingw SHELL_COMMAND='./platform/mingw/build_release.sh'

docker-osxcross:
	docker build -t godot-vst3host-osxcross ./platform/osxcross

shell-osxcross: docker-osxcross
	docker run -it --rm -v ${CURDIR}:${CURDIR} -w ${CURDIR} godot-vst3host-osxcross ${SHELL_COMMAND}

osxcross: osxcross-debug osxcross-release

osxcross-debug:
	$(MAKE) shell-osxcross SHELL_COMMAND='./platform/osxcross/build_debug.sh'

osxcross-release:
	$(MAKE) shell-osxcross SHELL_COMMAND='./platform/osxcross/build_release.sh'

clean:
	rm -rf build addons/audio-plugin-host vcpkg_installed

.PHONY: all godot-install dev-build test-cli test-godot format docker-ubuntu shell-ubuntu ubuntu ubuntu-debug ubuntu-release docker-mingw shell-mingw mingw mingw-debug mingw-release docker-osxcross shell-osxcross osxcross osxcross-debug osxcross-release clean
