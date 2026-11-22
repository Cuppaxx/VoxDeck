#pragma once
#include <JuceHeader.h>
#include "Engine.h"

// The APP strip's device-line menu (Device loopback / Apps... / Everything else) and the Apps picker.
namespace AppPicker
{
    // changed: refresh the strips; rename: start editing the strip's name
    void showSourceMenu (Engine&, int app, juce::Component& anchor, std::function<void()> changed, std::function<void()> rename);

    // The picker: running audio sessions with icon, exe name, full path and a checkbox each.
    class Picker : public juce::Component
    {
    public:
        Picker (Engine&, int app, std::function<void()> changed);
        ~Picker() override;
        void paint (juce::Graphics&) override;
        void resized() override;
        void reload();
        static constexpr int rowH = 44, width = 520;
    private:
        struct Row;
        class List;
        Engine& engine; int app;
        std::function<void()> changed;
        std::unique_ptr<List> list;
        juce::Viewport view;
        juce::TextButton refresh { "REFRESH" }, done { "DONE" };
        void toggle (const AppCap::Target&, bool on);
    };

    void openPicker (Engine&, int app, juce::Component& anchor, std::function<void()> changed);
    juce::Image renderPicker (Engine&, int app, juce::LookAndFeel* = nullptr);   // snapshots / tests
}
