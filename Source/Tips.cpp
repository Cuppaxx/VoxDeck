#include "Tips.h"

Tips& Tips::get()
{
    static Tips t;
    return t;
}

juce::String Tips::name (Category c)
{
    switch (c)
    {
        case TourFirstRun:    return "Tour & first-run";
        case MicCoaching:     return "Mic coaching";
        case MicSafety:       return "Mic safety";
        case PluginNotices:   return "Plugin notices";
        case RoutingWarnings: return "Routing warnings";
        case Toasts:          return "Toasts";
        case HoverTooltips:   return "Hover tooltips";
        default:              return {};
    }
}

juce::String Tips::key (Category c)
{
    switch (c)
    {
        case TourFirstRun:    return "tour";
        case MicCoaching:     return "micCoach";
        case MicSafety:       return "micSafety";
        case PluginNotices:   return "plugins";
        case RoutingWarnings: return "routing";
        case Toasts:          return "toasts";
        case HoverTooltips:   return "tooltips";
        default:              return {};
    }
}

juce::String Tips::description (Category c)
{
    switch (c)
    {
        case TourFirstRun:    return "The setup wizard's hints, the guided tour, first-run pointers";
        case MicCoaching:     return "Level / gain coaching, auto-level notices, tips for your microphone";
        case MicSafety:       return "\"You're talking while muted\", clipping";
        case PluginNotices:   return "\"Needs FL Studio\", plugin finder hints, plugins that didn't load";
        case RoutingWarnings: return "Feedback loops, an interface that disappeared, echo routes";
        case Toasts:          return "The short notes at the bottom (saved, exported, mixer folded...)";
        case HoverTooltips:   return "The help that appears when you hover over a control";
        default:              return {};
    }
}

bool Tips::allowed (Category c, const juce::String& id) const
{
    if (c < 0 || c >= NumCategories) return true;
    if (id.isNotEmpty() && isDismissed (id)) return false;
    if (! on[c]) return false;
    return all || isSafety (c);   // the master switch never silences safety warnings on its own
}

void Tips::dismiss (const juce::String& id)
{
    if (id.isEmpty()) return;
    dismissed.insert (id);
    changed();
}

void Tips::resetDismissed()
{
    dismissed.clear();
    changed();
}

void Tips::setCategory (Category c, bool v)
{
    if (c < 0 || c >= NumCategories || on[c] == v) return;
    on[c] = v;
    changed();
}

void Tips::setAll (bool v)
{
    if (all == v) return;
    all = v;
    changed();
}

std::unique_ptr<juce::XmlElement> Tips::toXml() const
{
    auto x = std::make_unique<juce::XmlElement> ("Tips");
    x->setAttribute ("all", all);
    for (int c = 0; c < NumCategories; ++c) x->setAttribute (key ((Category) c), on[c]);
    x->setAttribute ("tooltipDelay", tooltipDelayMs);
    juce::StringArray ids;
    for (auto& d : dismissed) ids.add (d);
    x->setAttribute ("dismissed", ids.joinIntoString (","));
    return x;
}

void Tips::fromXml (const juce::XmlElement* x)
{
    // missing (older sessions) = everything on, nothing dismissed
    all = x == nullptr || x->getBoolAttribute ("all", true);
    for (int c = 0; c < NumCategories; ++c) on[c] = x == nullptr || x->getBoolAttribute (key ((Category) c), true);
    tooltipDelayMs = x == nullptr ? 600 : juce::jlimit (0, 5000, x->getIntAttribute ("tooltipDelay", 600));
    dismissed.clear();
    if (x != nullptr)
        for (auto& id : juce::StringArray::fromTokens (x->getStringAttribute ("dismissed"), ",", ""))
            if (id.trim().isNotEmpty()) dismissed.insert (id.trim());
}
