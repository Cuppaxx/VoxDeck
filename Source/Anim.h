#pragma once
#include <JuceHeader.h>

// One shared animator for cheap UI easing: hover / on glows, pulses, fades.
// It has no timer of its own: MainComponent's frame timer calls tick() (at 60 Hz while busy()), which
// keeps it deterministic and costs nothing when nothing is moving.
class Animator
{
public:
    static Animator& get();

    // Current eased value of a named property on a component, heading for `target`.
    // Call it from paint(): the first call jumps straight to the target, later changes glide.
    float value (juce::Component& c, const juce::Identifier& key, float target, float speed = 0.2f);

    // fade a component in (view switches, mixer unfold, windows); no-op when animations are off
    void fadeIn (juce::Component& c, int ms = 160);

    bool busy() const { return ! items.empty() || ! fades.empty(); }
    void tick();                 // advance everything one frame
    void finishAll();            // jump to the end (snapshots, shutdown)
    void shutdown() { finishAll(); }

    bool enabled = true;   // Settings > Reduce animations turns this off
    int ticks = 0;

private:
    struct Item { juce::Component::SafePointer<juce::Component> comp; juce::Identifier key; float target, speed; };
    std::vector<Item> items;
    struct Fade { juce::Component::SafePointer<juce::Component> comp; double start; double ms; };
    std::vector<Fade> fades;
};
