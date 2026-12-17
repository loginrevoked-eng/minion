CXX_WIN := x86_64-w64-mingw32-g++-posix
CXX_LIN := g++

CXXFLAGS ?= -std=c++23 -O2 -s -Wall -Wextra
INCLUDES := -I. -Ipp -Ijobs -Iproto -Iregistry -Iserver

# Adjust SQLite3 flag/path for MinGW if needed (e.g., -lsqlite3 or static lib path)
LDFLAGS_WIN := -static -lpthread -lws2_32 -lsqlite3
LDFLAGS_LIN := -pthread -lsqlite3

OUT_DIR ?= build
OBJ_DIR := $(OUT_DIR)/obj

CLIENT_TARGET := $(OUT_DIR)/client.exe
SERVER_TARGET := $(OUT_DIR)/server

CLIENT_SRCS := \
	client/main.cpp \
	client/tcpcl.cpp \
	jobs/executor.cpp \
	jobs/fetcher.cpp \
	jobs/store.cpp \
	pp/gcont.cpp \
	pp/pp.cpp \
	proto/proto.cpp

SERVER_SRCS := \
	server/main.cpp \
	server/tcpsv.cpp \
	server/creds.cpp \
	server/http.cpp \
	jobs/assign.cpp \
	jobs/dbman.cpp \
	jobs/lord.cpp \
	pp/gcont.cpp \
	pp/pp.cpp \
	proto/proto.cpp \
	registry/reg.cpp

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
