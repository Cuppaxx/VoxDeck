#pragma once
#include <JuceHeader.h>

// A from-scratch stand-in for FL Studio's native "Effector" (which only runs inside FL).
// Same 12 modes and X/Y idea; the sound is close in spirit, not bit-identical.
class EffectorLite : public juce::AudioProcessor
{
public:
    static juce::StringArray modeNames();

    EffectorLite();

    const juce::String getName() const override { return "Effector (VoxDeck)"; }
    void prepareToPlay (double sr, int bs) override;
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override { return new juce::GenericAudioProcessorEditor (*this); }
    double getTailLengthSeconds() const override { return 2.0; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // Apply the 12 raw floats FL stores for an Effector instance (best-effort mapping).
    void applyFlParams (const std::vector<float>& f);

    juce::AudioParameterChoice* mode;
    juce::AudioParameterFloat *x, *y, *xMod, *yMod, *lfoHz, *mix, *inGain, *outGain;

private:
    double sampleRate = 48000.0;
    double lfoPhase = 0.0;
    float lofiHold[2] {}; int lofiCounter = 0;
    float toneState[2] {};
    juce::AudioBuffer<float> delayBuf; int delayWrite = 0;
    float fbState[2] {};
    float apState[2][6] {}; float phaserFb[2] {};
    juce::dsp::StateVariableTPTFilter<float> svf;
    juce::Reverb reverb;
    juce::AudioBuffer<float> grainBuf; int grainWrite = 0; int grainPos = 0; int grainStart = 0; int grainLen = 4800;
    float transEnv = 1.0f;
    double ringPhase = 0.0;
    struct BP { float b0=0,b1=0,b2=0,a1=0,a2=0,z1[2]{},z2[2]{}; void set (double sr, double f, double q); float run (float in, int ch); } formant[3];
    juce::AudioBuffer<float> dry;
};
