#pragma once
#include <JuceHeader.h>

class Engine;
class PlaylistComp;

// The "Mashup these 2..." window (Mashup.h does the work). One at a time; it closes itself when the playlist goes.
namespace MashupUi
{
    void open (PlaylistComp&, Engine&, int clipA, int clipB);
    // snapshots: the dialog drawn offscreen, analysis finished (or a pretend render in progress when progress >= 0)
    juce::Image render (PlaylistComp&, Engine&, int clipA, int clipB, double progress = -1.0);
}
