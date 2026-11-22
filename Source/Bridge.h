#pragma once
// Out-of-process plugin bridge (host side).
// 32-bit VST2 / VST3 plugins run in VoxDeckBridge32.exe; any 64-bit plugin can run "in a sandbox" in VoxDeckBridge64.exe.
// One helper process per plugin instance: if a plugin crashes, only its helper dies, the slot passes audio dry
// and shows "crashed - click to reload". VoxDeck itself never goes down.
//
// BridgedPluginInstance is an ordinary juce::AudioPluginInstance, so FxChain slots, session state, latency and
// plugin windows work exactly as with an in-process plugin.
#include <JuceHeader.h>
#include <atomic>
#include <functional>
#include <memory>

struct FxSlot;
class FxChain;

namespace Bridge
{
enum class Arch { x86, x64 };

int peMachine (const juce::File&);                 // 0x14c (x86), 0x8664 (x64), 0 = not a PE file
bool isX86Plugin (const juce::String& path);       // 32-bit VST2 .dll, or a .vst3 that only has a 32-bit binary
bool canBridge (const juce::String& path);         // isX86Plugin and VoxDeckBridge32.exe is installed
bool needsBridge (const juce::PluginDescription&); // 32-bit: PluginHost::create routes it here
bool hasHelper (Arch);
juce::File helperExe (Arch);
juce::String menuTag (const juce::String& path);   // "  (VST2)", "  (32-bit, bridged)" ... for the + ADD PLUGIN menu

// Lists the plugins in a file by asking a helper (a 64-bit VoxDeck can't load a 32-bit DLL to look inside).
juce::Array<juce::PluginDescription> describe (const juce::String& path, Arch, juce::String& err);
std::unique_ptr<juce::AudioPluginInstance> create (const juce::PluginDescription&, double sampleRate, int blockSize,
                                                   juce::String& err, Arch);

// whole-app counters (FX panel / stats)
std::atomic<juce::int64>& totalDropouts();
int statusGeneration();   // bumps whenever a helper crashes or is reloaded (the FX panel rebuilds its rows)

// FX panel hooks
juce::String slotTag (const FxSlot&);   // "  [32-bit]", "  [sandbox]", "  - CRASHED, click to reload"
bool isCrashed (const FxSlot&);
// Left click on a crashed slot reloads it; right click on a plugin slot offers "Run in sandbox" / "Reload".
// Returns true if it handled the click. `changed` is called after the slot changed (rebuild the rows).
bool handleSlotClick (FxChain&, const std::shared_ptr<FxSlot>&, const juce::MouseEvent&, std::function<void()> changed);
} // namespace Bridge

//==============================================================================
class BridgedPluginInstance : public juce::AudioPluginInstance
{
public:
    BridgedPluginInstance (const juce::PluginDescription&, Bridge::Arch);
    ~BridgedPluginInstance() override;

    // starts the helper and loads the plugin in it (message thread)
    bool start (double sampleRate, int blockSize, juce::String& err);

    // crash handling
    bool hasCrashed() const;
    bool reload (juce::String& err);       // new helper, last known state restored
    bool killHelperForTest();              // TerminateProcess - for the self-test
    juce::String getHelperStatus() const;  // "pid 123 running" / "pid 123 exited (code 9)"

    // stats
    juce::int64 getDropouts() const;
    juce::int64 getBlocks() const;
    double getAverageRoundTripMicros() const;   // host: write + signal + wait + read
    double getAverageProcessMicros() const;     // helper: plugin's own processBlock
    double getMaxOverheadMicros() const;
    void resetStats();
    int getHelperPid() const;
    Bridge::Arch getArch() const { return arch; }
    bool isEditorShowing() const;
    void showEditorWindow (juce::Component* nearComp);
    void hideEditorWindow();

    // AudioPluginInstance
    void fillInPluginDescription (juce::PluginDescription&) const override;
    const juce::String getName() const override;
    void prepareToPlay (double, int) override;
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    double getTailLengthSeconds() const override;
    bool acceptsMidi() const override;
    bool producesMidi() const override { return false; }
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram (int) override;
    const juce::String getProgramName (int) override;
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    struct Impl;
private:
    friend struct Impl;
    juce::PluginDescription desc;
    Bridge::Arch arch;
    std::unique_ptr<Impl> impl;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BridgedPluginInstance)
};
