#pragma once
#include <JuceHeader.h>
#include <vector>
#include <algorithm>

// A melody parsed from a Standard MIDI File: a flat, time-sorted list of notes in seconds.
// Dropped onto the Play Area, it plays the loaded clip through the tune (each note repitched).

struct MelodyNote
{
    double startSec = 0.0;   // when the note starts
    double lenSec = 0.0;     // how long it is held
    int note = 60;           // MIDI note number (middle C = 60 -> 0 semitones in the Lab)
    float vel = 1.0f;        // 0..1
};

struct Melody
{
    std::vector<MelodyNote> notes;
    double lengthSec = 0.0;   // end of the last note
    juce::String name;

    // Reads a .mid / .midi file. Handles both PPQ (ticks-per-quarter, with tempo meta-events)
    // and SMPTE/timecode formats by converting every timestamp to seconds with JUCE.
    bool load (const juce::File& f)
    {
        notes.clear();
        lengthSec = 0.0;
        name = f.getFileNameWithoutExtension();

        juce::FileInputStream in (f);
        if (! in.openedOk()) return false;

        juce::MidiFile mf;
        if (! mf.readFrom (in, true))   // createMatchingNoteOffs = true: pairs up note-ons/offs for us
            return false;

        // ticks -> seconds using the file's own tempo map (120 BPM by default when there are none).
        // For SMPTE files this is a fixed frames-per-second conversion. Either way timestamps are now seconds.
        mf.convertTimestampTicksToSeconds();

        const int numTracks = mf.getNumTracks();
        for (int t = 0; t < numTracks; ++t)
        {
            const juce::MidiMessageSequence* seq = mf.getTrack (t);
            if (seq == nullptr) continue;

            const int n = seq->getNumEvents();
            for (int i = 0; i < n; ++i)
            {
                auto* ev = seq->getEventPointer (i);
                if (ev == nullptr) continue;

                const juce::MidiMessage& m = ev->message;
                if (! m.isNoteOn())   // isNoteOn() already treats a velocity-0 note-on as a note-off
                    continue;

                const double start = m.getTimeStamp();
                double end = start;
                if (ev->noteOffObject != nullptr) end = ev->noteOffObject->message.getTimeStamp();
                else                              end = start + 0.25;   // orphan note-on: a short default

                // clamp / skip absurd values (a corrupt file could carry huge or negative stamps)
                if (start < 0.0 || start > 36000.0) continue;
                double len = end - start;
                if (len <= 0.0) len = 0.05;
                len = juce::jlimit (0.01, 600.0, len);

                MelodyNote mn;
                mn.startSec = start;
                mn.lenSec   = len;
                mn.note     = juce::jlimit (0, 127, m.getNoteNumber());
                mn.vel      = juce::jlimit (0.0f, 1.0f, m.getFloatVelocity());
                notes.push_back (mn);
            }
        }

        std::sort (notes.begin(), notes.end(),
                   [] (const MelodyNote& a, const MelodyNote& b) { return a.startSec < b.startSec; });

        for (auto& mn : notes) lengthSec = juce::jmax (lengthSec, mn.startSec + mn.lenSec);
        return ! notes.empty();
    }
};
