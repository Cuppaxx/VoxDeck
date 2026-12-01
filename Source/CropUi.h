#pragma once
#include <JuceHeader.h>

class Engine;

// Crop a recording (or any sound file in the browser): right-click > Crop...
// A window with the waveform and two handles; PLAY (or Space) plays just the selection on the preview bus (only you hear it).
// SAVE AS NEW writes "<name> (crop)" next to the original; REPLACE ORIGINAL swaps it in and moves the original to the
// Recycle Bin (never a hard delete). The cut points get 5 ms fades so they don't click.
namespace CropUi
{
    void open (juce::Component& from, Engine&, const juce::File&);

    // The parts the window uses (and --selftest crop checks):
    // the recording format to write `src` back in: its own (.flac / .ogg / .wav at its bit depth), else `fallback`
    int formatFor (const juce::File& src, juce::AudioFormatManager&, int fallback);
    // "<name> (crop).<ext>" in the same folder, not taken yet
    juce::File cropName (const juce::File& src, int format);
    // writes [startSec, endSec) of src to dst in `format` (Playlist::RecFormat); returns an error, or empty when it worked
    juce::String writeCrop (juce::AudioFormatManager&, const juce::File& src, double startSec, double endSec, const juce::File& dst, int format);
    // gives the finished crop the original's name; false (nothing touched) if that name belongs to another file,
    // as when song.mp3 is cropped to FLAC and a song.flac is already there
    bool moveIntoPlace (const juce::File& crop, const juce::File& target);
    // the drive has a Recycle Bin to put the original in (not a network, USB or CD drive: there it would be deleted for good)
    bool canReplace (const juce::File& src);
    // the window drawn offscreen with a selection, for snapshots
    juce::Image render (Engine&, const juce::File&, double startSec, double endSec, juce::LookAndFeel&);
}
