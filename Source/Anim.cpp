#include "Anim.h"

Animator& Animator::get()
{
    static Animator a;
    return a;
}

float Animator::value (juce::Component& c, const juce::Identifier& key, float target, float speed)
{
    auto& props = c.getProperties();
    if (! enabled || ! props.contains (key)) { props.set (key, target); return target; }
    const float cur = (float) props[key];
    if (std::abs (cur - target) < 0.004f) { if (cur != target) props.set (key, target); return target; }

    for (auto& it : items)
        if (it.comp.getComponent() == &c && it.key == key) { it.target = target; it.speed = speed; return cur; }
    items.push_back ({ &c, key, target, speed });
    return cur;
}

void Animator::tick()
{
    ++ticks;
    for (auto it = items.begin(); it != items.end();)
    {
        auto* c = it->comp.getComponent();
        if (c == nullptr) { it = items.erase (it); continue; }
        auto& props = c->getProperties();
        float cur = (float) props[it->key];
        cur += (it->target - cur) * it->speed;
        const bool done = std::abs (cur - it->target) < 0.004f;
        props.set (it->key, done ? it->target : cur);
        c->repaint();
        it = done ? items.erase (it) : it + 1;
    }
    const double now = juce::Time::getMillisecondCounterHiRes();
    for (auto it = fades.begin(); it != fades.end();)
    {
        auto* c = it->comp.getComponent();
        if (c == nullptr) { it = fades.erase (it); continue; }
        const double t = (now - it->start) / it->ms;
        if (t >= 1.0 || ! enabled) { c->setAlpha (1.0f); it = fades.erase (it); continue; }
        c->setAlpha (1.0f - (float) std::pow (1.0 - t, 3.0));   // ease out
        ++it;
    }
}

void Animator::finishAll()
{
    for (auto& it : items) if (auto* c = it.comp.getComponent()) { c->getProperties().set (it.key, it.target); c->repaint(); }
    for (auto& f : fades) if (auto* c = f.comp.getComponent()) c->setAlpha (1.0f);
    items.clear();
    fades.clear();
}

void Animator::fadeIn (juce::Component& c, int ms)
{
    if (! enabled) { c.setAlpha (1.0f); return; }
    // fade from transparent even if it's already showing; callers handle visibility
    c.setAlpha (0.0f);
    for (auto& f : fades) if (f.comp.getComponent() == &c) { f.start = juce::Time::getMillisecondCounterHiRes(); f.ms = ms; return; }
    fades.push_back ({ &c, juce::Time::getMillisecondCounterHiRes(), (double) juce::jmax (1, ms) });
}
