#pragma once
#include <JuceHeader.h>

// Minidumps to %APPDATA%\VoxDeck\crashes\ on a crash (see CrashHandler.cpp for what it can and can't catch).
namespace CrashHandler
{
    void install (const juce::String& buildInfo, const juce::File& dumpFolder = {});   // default: folder()
    juce::File folder();
}
