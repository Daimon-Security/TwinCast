CXX := clang++
CXXFLAGS := -std=c++23 -O2 -Wall -Wextra -Wpedantic -pthread -Iengine/include
LDFLAGS := -pthread -lsndfile -lmpg123 -lfftw3f -lsqlite3 -lmp3lame -lpulse-simple -lpulse -lopus -lssl -lcrypto

CORE_SRCS := \
	engine/src/audio/decoder.cpp \
	engine/src/audio/dsp.cpp \
	engine/src/audio/backend.cpp \
	engine/src/audio/mixer.cpp \
	engine/src/recording/recorder.cpp \
	engine/src/db/database.cpp \
	engine/src/automation/automation.cpp \
	engine/src/gateway/http_ws_server.cpp \
	engine/src/plugins/plugin_manager.cpp \
	engine/src/links/stream_receiver.cpp

PHASE1_SRCS := \
	engine/src/audio/decoder.cpp \
	engine/src/audio/dsp.cpp \
	engine/src/audio/backend.cpp \
	engine/src/audio/mixer.cpp

BUILD_DIR := build
TARGET := $(BUILD_DIR)/twincast-engine
TEST_P1 := $(BUILD_DIR)/test_phase1_audio
TEST_P2 := $(BUILD_DIR)/test_phase2_integration
TEST_P34 := $(BUILD_DIR)/test_phase3_4
TEST_P58 := $(BUILD_DIR)/test_phase5_8
TEST_P911 := $(BUILD_DIR)/test_phase9_11
TEST_SOAK := $(BUILD_DIR)/test_soak_endurance
TEST_AUDIT := $(BUILD_DIR)/test_audit_verification
TEST_PROTO := $(BUILD_DIR)/test_protocols_rtp_opus

.PHONY: all clean dirs test-phase1 test-phase2 test-phase3-4 test-phase5-8 test-phase9-11 test-soak test-audit test-protocols test

all: dirs $(TARGET)

dirs:
	@mkdir -p $(BUILD_DIR) data/media data/recordings data/logs shared_control/TwinCast/Control/Commands shared_control/TwinCast/Control/Responses shared_control/TwinCast/Control/Pending shared_control/TwinCast/Control/Failed

$(TARGET): engine/main.cpp $(CORE_SRCS) | dirs
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)

$(TEST_P1): tests/unit/test_phase1_audio.cpp $(PHASE1_SRCS) | dirs
	$(CXX) $(CXXFLAGS) $^ -o $@ -pthread -lsndfile -lmpg123 -lfftw3f -lpulse-simple -lpulse

$(TEST_P2): tests/integration/test_phase2_integration.cpp $(CORE_SRCS) | dirs
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)

$(TEST_P34): tests/integration/test_phase3_4.cpp $(CORE_SRCS) | dirs
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)

$(TEST_P58): tests/integration/test_phase5_8.cpp $(CORE_SRCS) | dirs
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)

$(TEST_P911): tests/integration/test_phase9_11.cpp $(CORE_SRCS) | dirs
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)

$(TEST_SOAK): tests/integration/test_soak_endurance.cpp $(CORE_SRCS) | dirs
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)

$(TEST_AUDIT): tests/integration/test_audit_verification.cpp $(CORE_SRCS) | dirs
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)

$(TEST_PROTO): tests/integration/test_protocols_rtp_opus.cpp $(CORE_SRCS) | dirs
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)

test-phase1: $(TEST_P1)
	./$(TEST_P1)

test-phase2: $(TEST_P2)
	./$(TEST_P2)

test-phase3-4: $(TEST_P34)
	./$(TEST_P34)

test-phase5-8: $(TEST_P58)
	./$(TEST_P58)

test-phase9-11: $(TEST_P911)
	./$(TEST_P911)

test-soak: $(TEST_SOAK)
	./$(TEST_SOAK) --duration-sec 2

test-audit: $(TEST_AUDIT)
	./$(TEST_AUDIT)

test-protocols: $(TEST_PROTO)
	./$(TEST_PROTO)

test: test-phase1 test-phase2 test-phase3-4 test-phase5-8 test-phase9-11 test-soak test-audit test-protocols

clean:
	rm -rf $(BUILD_DIR)
