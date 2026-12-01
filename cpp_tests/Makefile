CXX = g++
CXXFLAGS = -std=c++17 -O2 -Wall -pthread
CPPFLAGS = -I../psthread -I../include -I../uth

LDLIBS = ../psthread/libpsthread.a ../uth/libuth.a -pthread

all: ps_thread ps_simple

ps_thread: ps_thread.cpp ../psthread/libpsthread.a ../uth/libuth.a
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -o $@ $< $(LDLIBS)

ps_simple: ps_simple.cpp ../psthread/libpsthread.a ../uth/libuth.a
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -o $@ $< $(LDLIBS)

clean:
	rm -f ps_thread ps_simple

.PHONY: all clean
