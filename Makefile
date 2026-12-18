CXXFLAGS += -std=c++17 -O2 -Wall -Wextra -fPIC
dot-aim: main.cpp history.h fx.h
	$(CXX) $(CXXFLAGS) $< -o $@ $(shell pkg-config --cflags --libs Qt5Widgets Qt5Sql x11)

.PHONY: test
test: dot-aim
	QT_QPA_PLATFORM=offscreen ./dot-aim --test
