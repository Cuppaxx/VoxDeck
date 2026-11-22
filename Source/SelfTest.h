#pragma once
#include <JuceHeader.h>

// VoxDeck.exe --selftest "<project.flp>" "<log.txt>"
int runSelfTest (const juce::String& flpPath, const juce::File& logFile);
int runLoadTest (const juce::String& pluginPath, const juce::File& logFile);
int runDeviceTest (const juce::String& deviceName, const juce::File& logFile);
int runLatencyTest (const juce::String& arg, const juce::File& logFile, const juce::String& type, int buffer);
// VoxDeck.exe --stresstest "<virtual output>" "<log>" [--seconds N]: tone through the A1 bridge, captured back by loopback, under full CPU load
struct StressOptions { int seconds = 20; bool safe = false; int asioSim = 0; bool ui = true; bool rt = true; bool oldBridges = false; };
// --asio N: simulate the user's ASIO main callback at N samples with their full FL mic chain + pads, B1/B2 bridged
int runStressTest (const juce::String& device, const juce::File& logFile, const StressOptions&);

// VX suite + plugin manager (VxSelfTest.cpp): --selftest vx <log> | vxsnap <dir> | plugins <log>
int runVxSelfTest (const juce::File& logFile);
int runVxSnapshots (const juce::File& dir);
int runPluginScanTest (const juce::File& logFile);
int runMicPresetsTest (const juce::File& folder);   // --selftest micpresets <folder> (MicStartersTest.cpp)
