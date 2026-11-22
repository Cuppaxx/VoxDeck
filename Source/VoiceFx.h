#pragma once
#include <JuceHeader.h>

// Built-in "voice preset" processor for the MIC strip: EQ (HP/LP + presence), compressor, drive,
// bit-crush, ring mod and a simple pitch shifter. Works without any third-party plugins.
class VoiceFx : public juce::AudioProcessor
{
public:
    enum Preset { Studio = 0, Radio, Phone, Robot, Demon, Chipmunk, NumPresets };
    static juce::StringArray presetNames() { return { "Studio", "Radio", "Phone", "Robot", "Demon", "Chipmunk" }; }

    VoiceFx();
    void applyPreset (int preset);
    int currentPreset() const { return preset; }

    const juce::String getName() const override { return "Voice preset"; }
    void prepareToPlay (double sr, int bs) override;
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override { return new juce::GenericAudioProcessorEditor (*this); }
    double getTailLengthSeconds() const override { return 0.1; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    juce::AudioParameterFloat *hp, *lp, *presence, *ratio, *drive, *crush, *ring, *pitch, *mix, *outGain;

private:
    void updateFilters();
    int preset = Studio;
    double sr = 48000.0;
    juce::IIRFilter hpf[2], lpf[2], pres[2];
    float lastHp = -1, lastLp = -1, lastPres = -100;
    juce::dsp::Compressor<float> comp;
    float crushHold[2] {}; int crushCount = 0;
    double ringPhase = 0.0;
    // pitch shifter: two crossfaded taps sweeping through a short delay line
    juce::AudioBuffer<float> delay; int writePos = 0; double tapPhase = 0.0;
    juce::AudioBuffer<float> dry;
};
