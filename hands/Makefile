# Hand tracking, built natively for aarch64 into build/:
#   make          user-level camera hook, camera receiver, and fh-hands tracker
#   make check    builds and runs the C++ unit tests (tests/sides_test.cpp, tests/skeleton_test.cpp,
#                 tests/pinch_test.cpp, tests/flagbuf_test.cpp)
# The first build fetches the ncnn release used by UmeFrame and builds it
# into a versioned folder under build/ncnn-serial. The download is the release's
# full-source zip, checked by NCNN_SHA256 (the digest GitHub lists for that asset). NCNN=DIR
# uses an ncnn install already built instead.
NCNN_TAG  = 20261020
NCNN_SHA256 = 699d9acc67489eee0993a551ca1ebc247bbf0f4e33babe1dec810e6a9a52b988
NCNN_BUILD = build/ncnn-serial/$(NCNN_TAG)
NCNN     ?= $(NCNN_BUILD)/install

# JsonCpp 1.9.6, pinned to the source archive and digest used by protobuf.
# Ubuntu's libjsoncpp-dev has headers but no static libjsoncpp.a on ARM64.
JSONCPP_COMMIT = 89e2973c754a9c02a49974d839779b151e95afd6
JSONCPP_SHA256 = 02f0804596c1e18c064d890ac9497fa17d585e822fcacf07ff8a8aa0b344a7bd
JSONCPP ?= build/jsoncpp/install
CFLAGS   ?= -O2 -g -Wall -Wextra -Wno-unused-parameter
CXXFLAGS ?= -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-psabi
CXXFLAGS += -std=c++17 -fopenmp -I$(NCNN)/include/ncnn -I$(JSONCPP)/include
LDLIBS    = $(NCNN)/lib/libncnn.a $(JSONCPP)/lib/libjsoncpp.a -fopenmp -lpthread
# Runs directly on SteamOS, without the build host's C++/jsoncpp libraries.
LDFLAGS  ?= -static

TRACK = track/calib.cpp track/nets.cpp track/tracker.cpp track/io.cpp track/record.cpp track/pinch.cpp track/sides.cpp track/skeleton.cpp track/flagbuf.cpp
TRACK_OBJ = $(TRACK:track/%.cpp=build/obj/%.o)
HDR   = $(wildcard track/*.h) camd/fhring.h include/fh_hands.h include/fh_gestures.h ../config/ft_conf.h ../config/hand_calibration.h ../config/tracking_rate.h
TRACK_LIBS = $(NCNN)/lib/libncnn.a $(JSONCPP)/lib/libjsoncpp.a

all: camera build/fh-hands

ume: $(NCNN)/lib/libncnn.a
	NCNN_ROOT="$(abspath $(NCNN))" bash ume/build.sh

camera:
	CXX="$(CXX)" bash camd/build.sh $(if $(filter check,$(MAKECMDGOALS)),--check)

build/obj/%.o: track/%.cpp $(HDR) $(TRACK_LIBS)
	@mkdir -p build/obj
	$(CXX) $(CXXFLAGS) -c -o $@ $<

build/fh-hands: track/main.cpp track/mercury.cpp mercury/engine.h track/ume.cpp ume/engine.h include/fh_head_pose.hpp $(TRACK_OBJ) $(HDR) $(TRACK_LIBS)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $(filter-out -static,$(LDFLAGS)) -o $@ track/main.cpp track/mercury.cpp track/ume.cpp $(TRACK_OBJ) $(LDLIBS) -ldl

build/sides-test: tests/sides_test.cpp $(TRACK_OBJ) $(HDR) $(TRACK_LIBS)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -o $@ tests/sides_test.cpp $(TRACK_OBJ) $(LDLIBS)

build/skeleton-test: tests/skeleton_test.cpp track/skeleton.cpp track/skeleton.h track/geom.h track/guided_calibration.h ../config/hand_calibration.h
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -o $@ tests/skeleton_test.cpp track/skeleton.cpp

build/pinch-test: tests/pinch_test.cpp $(TRACK_OBJ) $(HDR) $(TRACK_LIBS)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -o $@ tests/pinch_test.cpp $(TRACK_OBJ) $(LDLIBS)

build/flagbuf-test: tests/flagbuf_test.cpp $(TRACK_OBJ) $(HDR) $(TRACK_LIBS)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -o $@ tests/flagbuf_test.cpp $(TRACK_OBJ) $(LDLIBS)

build/shm-test: tests/shm_test.cpp include/fh_shm.hpp include/fh_head_pose.hpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -o $@ tests/shm_test.cpp

build/frame-pair-test: tests/frame_pair_test.cpp track/frame_pair.h
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -o $@ tests/frame_pair_test.cpp

build/mercury-stability-test: tests/mercury_stability_test.cpp track/mercury_pose.h track/mercury_stability.h track/geom.h ../config/tracking_rate.h ../config/ft_conf.h
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -o $@ tests/mercury_stability_test.cpp

build/xrcams-test: tests/xrcams_test.c camd/xrcams.c camd/xrcams.h
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ tests/xrcams_test.c

build/ume-fingers-test: tests/ume_fingers_test.cpp track/ume_fingers.h track/mercury_pose.h track/mercury_stability.h track/geom.h
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -o $@ $<

check: camera build/sides-test build/skeleton-test build/pinch-test build/flagbuf-test build/shm-test build/xrcams-test build/frame-pair-test build/mercury-stability-test build/ume-fingers-test
	build/sides-test
	build/skeleton-test
	build/pinch-test
	build/flagbuf-test
	build/shm-test
	build/xrcams-test
	build/frame-pair-test
	build/mercury-stability-test
	build/ume-fingers-test

# Each extractor already runs on one worker. Build serial kernels so every
# layer avoids OpenMP dispatch. Keep OpenMP linking for NCNN= overrides.
$(NCNN_BUILD)/install/lib/libncnn.a:
	mkdir -p $(NCNN_BUILD)
	curl -fsSL -o $(NCNN_BUILD)/src.zip https://github.com/Tencent/ncnn/releases/download/$(NCNN_TAG)/ncnn-$(NCNN_TAG)-full-source.zip
	echo "$(NCNN_SHA256)  $(NCNN_BUILD)/src.zip" | sha256sum -c --quiet
	unzip -oq $(NCNN_BUILD)/src.zip -d $(NCNN_BUILD)/src && rm $(NCNN_BUILD)/src.zip
	cmake -S $(NCNN_BUILD)/src -B $(NCNN_BUILD)/build -G Ninja -Wno-dev -DCMAKE_BUILD_TYPE=Release \
	  -DCMAKE_INSTALL_PREFIX="$(CURDIR)/$(NCNN_BUILD)/install" -DCMAKE_INSTALL_LIBDIR=lib -DNCNN_VULKAN=OFF \
	  -DNCNN_OPENMP=OFF -DNCNN_INT8=ON -DNCNN_SIMPLEOCV=ON -DNCNN_BUILD_TOOLS=OFF -DNCNN_BUILD_EXAMPLES=OFF \
	  -DNCNN_BUILD_BENCHMARK=OFF -DNCNN_BUILD_TESTS=OFF -DNCNN_PYTHON=OFF > $(NCNN_BUILD)/cmake.log
	cmake --build $(NCNN_BUILD)/build --target install > $(NCNN_BUILD)/build.log
	cp $(NCNN_BUILD)/src/LICENSE.txt $(NCNN_BUILD)/install/LICENSE.txt

# Use one known static JsonCpp build, independent of distro dev packages.
build/jsoncpp/install/lib/libjsoncpp.a:
	rm -rf build/jsoncpp && mkdir -p build/jsoncpp/src
	curl -fL --retry 3 -o build/jsoncpp/src.zip https://github.com/open-source-parsers/jsoncpp/archive/$(JSONCPP_COMMIT).zip
	echo "$(JSONCPP_SHA256)  build/jsoncpp/src.zip" | sha256sum -c --quiet
	unzip -q build/jsoncpp/src.zip -d build/jsoncpp/src && rm build/jsoncpp/src.zip
	cmake -S build/jsoncpp/src/jsoncpp-$(JSONCPP_COMMIT) -B build/jsoncpp/build -G Ninja -Wno-dev \
	  -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$(CURDIR)/build/jsoncpp/install" \
	  -DCMAKE_INSTALL_LIBDIR=lib -DBUILD_SHARED_LIBS=OFF -DBUILD_OBJECT_LIBS=OFF \
	  -DJSONCPP_WITH_TESTS=OFF -DJSONCPP_WITH_POST_BUILD_UNITTEST=OFF
	cmake --build build/jsoncpp/build --target install

clean:
	rm -f build/fh-camd build/fh-hands build/sides-test build/skeleton-test build/pinch-test build/flagbuf-test build/shm-test build/xrcams-test build/frame-pair-test build/mercury-stability-test
	rm -f build/fh-camera-receiver build/libframehands-camera.so build/FrameHands-camera-UmeFrame-LICENSE
	rm -f build/ume-fingers-test
	rm -f $(TRACK_OBJ)

.PHONY: all camera check clean ume
