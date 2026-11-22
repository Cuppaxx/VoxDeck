#pragma once
#include <JuceHeader.h>
#include <set>

// One switchboard for every tip, hint, coaching line, notice and toast in VoxDeck, whichever part of the app shows it.
//
//   if (Tips::get().allowed (Tips::MicCoaching, "yeti-side-address"))
//       mainComponent.tip ("yeti-side-address", Tips::MicCoaching, "Speak into the side of the Yeti, not the top");
//
// - A tip id that was dismissed ("Don't show again") never shows again until Settings > Tips & hints > Reset.
// - The master switch turns off everything except the safety categories (Mic safety, Routing warnings): those
//   have their own switches, stay on by default, and the settings page labels them clearly when they're off.
// - Turning a tip off never turns the feature off: auto-level still levels, only its notice is hidden.
// Stored in the session as <Tips all="1" tour="1" micCoach="1" ... tooltipDelay="600" dismissed="a,b"/>.
class Tips
{
public:
    enum Category { TourFirstRun = 0, MicCoaching, MicSafety, PluginNotices, RoutingWarnings, Toasts, HoverTooltips, NumCategories };

    static Tips& get();

    static juce::String name (Category);          // "Tour & first-run" ...
    static juce::String key (Category);           // session attribute: "tour", "micCoach" ...
    static juce::String description (Category);
    static bool isSafety (Category c) { return c == MicSafety || c == RoutingWarnings; }

    // should a tip of this category (and this id, if it has one) show right now?
    bool allowed (Category, const juce::String& id = {}) const;

    bool all = true;                        // master "Show tips" (safety categories don't follow it)
    bool on[NumCategories] { true, true, true, true, true, true, true };
    int tooltipDelayMs = 600;               // hover tooltips: delay before they appear (the category switch turns them off)

    void dismiss (const juce::String& id);  // "Don't show again"
    bool isDismissed (const juce::String& id) const { return dismissed.count (id) > 0; }
    int numDismissed() const { return (int) dismissed.size(); }
    void resetDismissed();
    void setCategory (Category, bool);
    void setAll (bool);

    std::unique_ptr<juce::XmlElement> toXml() const;
    void fromXml (const juce::XmlElement*);   // nullptr: defaults (everything on)

    std::function<void()> onChange;          // the session saves, the tooltip window re-reads its delay
private:
    Tips() = default;
    void changed() { if (onChange) onChange(); }
    std::set<juce::String> dismissed;
};
