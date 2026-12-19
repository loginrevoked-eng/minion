CXX      := g++
CXXFLAGS := -std=c++23 -g -O0 -MMD -MP
LDFLAGS  :=
LDLIBS   := -lcpr -lcurl -lsqlite3 -lcrypto -lws2_32 -lole32 -loleaut32 -lshell32 -luuid -ltaskschd -lsecur32

TARGET   := client.exe
BUILD    := build

CPP_SRCS := main.cpp
CC_SRCS  := chan.cc \
            tcpcl.cc \
            tcpcl_io.cc \
            store.cc \
            setup.cc \
            autowin.cc \
            autowin_tasks.cc \
            reg.cc \
            runtime.cc \
            clidgen.cc \
            sqldb.cc \
            logger.cc \
            logcbs.cc \
            startup.cc \
            query.cc \
            mods.cc modapi.cc httpcl.cc poll.cc

OBJS     := $(CPP_SRCS:%.cpp=$(BUILD)/%.o) $(CC_SRCS:%.cc=$(BUILD)/%.o)
DEPS     := $(OBJS:.o=.d)

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CXX) $(LDFLAGS) $(OBJS) -o $@ $(LDLIBS)

$(BUILD)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/%.o: %.cc
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

-include $(DEPS)

clean:
	rm -rf $(BUILD) $(TARGET)
