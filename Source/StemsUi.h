#pragma once
#include <JuceHeader.h>
#include <array>
#include <vector>
#include "Playlist.h"

class Engine;
class PlaylistComp;

// The stem separator's panel (Stems.h does the work): the model download consent, progress with time left and CANCEL,
// then which stems to keep / import. One separation at a time.
namespace StemsUi
{
    // Playlist clip right-click "Separate stems...": the chosen stems go on new tracks right under the clip, lined up with
    // it (same start, length, offset, pitch, fades, gain), the original clip is muted. One undo step.
    void separateClip (PlaylistComp&, Engine&, int clipId);
    // File browser right-click "Separate stems...": the stems are saved to Recordings\Stems\<song>, the browser refreshes, a toast.
    void separateFile (juce::Component& from, Engine&, const juce::File&);

    // What "Put n stems on the playlist" does (one undo step): new tracks right under the clip, one per stem (files indexed
    // by Stems::Stem), each clip a copy of the original's settings on its stem file; the original is muted. `asked` is the
    // clip as it was when separation started (used if it has gone since). Returns how many clips were added.
    int putStemsOnPlaylist (PlaylistComp&, Engine&, int clipId, const Playlist::Clip& asked,
                            const std::array<juce::File, 5>& files, const std::vector<int>& stems);

    // snapshots: the panel in each of its states (0 consent, 1 downloading, 2 ready (Gentle / Fast), 3 separating,
    // 4 done for a clip, 5 done for a file, 6 unavailable), drawn offscreen with made-up progress
    constexpr int kPanelStates = 7;
    juce::Image renderPanel (int state, juce::LookAndFeel&);
}
