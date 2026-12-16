override CXX := x86_64-w64-mingw32-g++-posix
CXXFLAGS ?= -std=c++17 -O2 -s -static -Wall -Wextra
INCLUDES := -Iping
LDFLAGS  := -lpthread

OUT_DIR  ?= .
TARGET   ?= $(OUT_DIR)/pingpong.exe

SRCS     := main.cpp ping/pp.cpp ping/gcont.cpp
OBJS     := $(SRCS:.cpp=.o)

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(OBJS)
	@mkdir -p $(OUT_DIR)
	$(CXX) $(CXXFLAGS) $(OBJS) -o $@ $(LDFLAGS)

%.o: %.cpp
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)
