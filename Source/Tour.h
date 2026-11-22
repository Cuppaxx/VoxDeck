#pragma once
#include <JuceHeader.h>

class MainComponent;

// Guided tour: dims the window and spotlights one part of it at a time with a glowing ring that glides from target to
// target. A callout shows step x / 12 with BACK / NEXT / SKIP; Esc quits. Hidden panes are opened first and put back
// the way they were at the end. Step 7 waits for a pad click (NEXT still works).
class TourOverlay : public juce::Component, private juce::Timer, private juce::ComponentListener
{
public:
    explicit TourOverlay (MainComponent&);
    ~TourOverlay() override;

    static constexpr int numSteps = 12;
    void goTo (int step, bool animate = true);
    int currentStep() const { return step; }
    void finishAnimation();   // snapshots: jump the ring and callout to where they're heading
    void end (bool completed);

    void paint (juce::Graphics&) override;
    void resized() override;
    bool hitTest (int x, int y) override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    struct Step;
    class Callout;
    void timerCallback() override;
    void componentMovedOrResized (juce::Component&, bool, bool) override;
    struct PadListener;
    std::unique_ptr<PadListener> padListener;   // pad clicks on the channel rack (step 7)
    void padWasClicked();
    juce::Rectangle<int> targetNow() const;
    void placeCallout (bool animate);
    void restorePanes();

    MainComponent& mc;
    std::unique_ptr<Callout> callout;
    int step = 0;
    juce::Rectangle<float> ring, ringTarget;
    juce::Rectangle<float> calloutAt, calloutTarget;
    bool hasTarget = false, padClicked = false;
    double t0 = 0.0;
    juce::Component::SafePointer<juce::Component> listeningTo;
    // what was open before the tour, so it can be put back
    bool wasMixer = true, wasBrowser = true, wasFx = true, wasRack = false, wasDrawer = false, wasPlaylist = true;
    bool openedRack = false, openedDrawer = false, openedPlaylist = false;
    juce::uint32 advanceAt = 0;
};
