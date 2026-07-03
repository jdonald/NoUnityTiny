CXX := g++
CXXFLAGS := -O2 -std=c++17 -Wall -Wno-unused-variable -Isrc
LDLIBS := -lepoxy -lGL -lEGL -lglfw
SRC := $(wildcard src/*.cpp) $(wildcard games/*.cpp)
OBJ := $(patsubst %.cpp,build/%.o,$(SRC))
BIN := build/nutplayer

all: $(BIN)

build/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BIN): $(OBJ)
	$(CXX) $(OBJ) -o $@ $(LDLIBS)

clean:
	rm -rf build

.PHONY: all clean
