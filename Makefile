CXX_WIN := x86_64-w64-mingw32-g++-posix
CXX_LIN := g++

CXXFLAGS ?= -std=c++23 -O2 -s -Wall -Wextra
INCLUDES := -Ipp

LDFLAGS_WIN := -static -lpthread -lws2_32
LDFLAGS_LIN := -pthread

OUT_DIR ?= build
OBJ_DIR := $(OUT_DIR)/obj

CLIENT_TARGET := $(OUT_DIR)/client.exe
SERVER_TARGET := $(OUT_DIR)/server

CLIENT_SRCS := client/main.cpp client/tcpcl.cpp pp/pp.cpp pp/gcont.cpp
SERVER_SRCS := server/main.cpp server/tcpsv.cpp

CLIENT_OBJS := $(patsubst %.cpp,$(OBJ_DIR)/client/%.o,$(CLIENT_SRCS))
SERVER_OBJS := $(patsubst %.cpp,$(OBJ_DIR)/server/%.o,$(SERVER_SRCS))

.PHONY: all client server clean

all: client server

client: $(CLIENT_TARGET)

server: $(SERVER_TARGET)

$(CLIENT_TARGET): $(CLIENT_OBJS)
	@mkdir -p $(dir $@)
	$(CXX_WIN) $(CXXFLAGS) $^ -o $@ $(LDFLAGS_WIN)

$(SERVER_TARGET): $(SERVER_OBJS)
	@mkdir -p $(dir $@)
	$(CXX_LIN) $(CXXFLAGS) $^ -o $@ $(LDFLAGS_LIN)

$(OBJ_DIR)/client/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX_WIN) $(CXXFLAGS) $(INCLUDES) -c $< -o $@

$(OBJ_DIR)/server/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX_LIN) $(CXXFLAGS) $(INCLUDES) -c $< -o $@

clean:
	rm -rf $(OUT_DIR)
