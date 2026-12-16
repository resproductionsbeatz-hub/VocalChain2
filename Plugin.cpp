#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>

using APVTS = juce::AudioProcessorValueTreeState;

static APVTS::ParameterLayout makeLayout()
{
    APVTS::ParameterLayout layout;
    auto add = [&] (const char* id, const char* name, float min, float max, float def)
    {
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { id, 1 }, name, juce::NormalisableRange<float> (min, max, 0.1f), def));
    };
    add ("lowcut",   "Low Cut (Hz)",            20.0f,  300.0f,   80.0f);
    add ("essFreq",  "De-ess Frequency (Hz)", 3000.0f, 10000.0f, 6000.0f);
    add ("essThr",   "De-ess Threshold (dB)",  -60.0f,    0.0f,  -30.0f);
    add ("compThr",  "Comp Threshold (dB)",    -60.0f,    0.0f,  -18.0f);
    add ("ratio",    "Comp Ratio",               1.0f,   10.0f,    3.0f);
    add ("presence", "Presence 3 kHz (dB)",    -12.0f,   12.0f,    0.0f);
    add ("air",      "Air 10 kHz (dB)",        -12.0f,   12.0f,    0.0f);
    add ("output",   "Output (dB)",            -24.0f,   24.0f,    0.0f);
    return layout;
}

class VocalChain : public juce::AudioProcessor
{
public:
    VocalChain()
        : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo())
                                           .withOutput ("Output", juce::AudioChannelSet::stereo())) {}

    bool isBusesLayoutSupported (const BusesLayout& l) const override
    {
        const auto out = l.getMainOutputChannelSet();
        return l.getMainInputChannelSet() == out
            && (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo());
    }

    void prepareToPlay (double sampleRate, int blockSize) override
    {
        const juce::dsp::ProcessSpec spec { sampleRate, (juce::uint32) blockSize,
                                            (juce::uint32) getTotalNumOutputChannels() };
        updateParameters (sampleRate);
        lowCut.prepare (spec);
        presence.prepare (spec);
        air.prepare (spec);
        split.prepare (spec);
        deEsser.prepare (spec);
        comp.prepare (spec);
        output.prepare (spec);
        output.setRampDurationSeconds (0.02);

        deEsser.setAttack (1.0f);
        deEsser.setRelease (60.0f);
        deEsser.setRatio (4.0f);
        comp.setAttack (10.0f);
        comp.setRelease (100.0f);
    }

    void releaseResources() override {}

    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        juce::ScopedNoDenormals noDenormals;
        updateParameters (getSampleRate());

        juce::dsp::AudioBlock<float> block (buffer);
        juce::dsp::ProcessContextReplacing<float> context (block);
        lowCut.process (context);

        // Split-band de-esser: only the band above the split frequency is compressed.
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        {
            auto* data = buffer.getWritePointer (ch);
            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                float low, high;
                split.processSample (ch, data[i], low, high);
                data[i] = low + deEsser.processSample (ch, high);
            }
        }

        comp.process (context);
        presence.process (context);
        air.process (context);
        output.process (context);
    }

    juce::AudioProcessorEditor* createEditor() override { return new juce::GenericAudioProcessorEditor (*this); }
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Vocal Chain"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& dest) override
    {
        if (auto xml = params.copyState().createXml())
            copyXmlToBinary (*xml, dest);
    }

    void setStateInformation (const void* data, int size) override
    {
        if (auto xml = getXmlFromBinary (data, size))
            params.replaceState (juce::ValueTree::fromXml (*xml));
    }

private:
    float get (const char* id) const { return params.getRawParameterValue (id)->load(); }

    void updateParameters (double sr)
    {
        using C = juce::dsp::IIR::ArrayCoefficients<float>; // no heap allocation on the audio thread
        auto gain = [this] (const char* id) { return juce::Decibels::decibelsToGain (get (id)); };

        *lowCut.state   = C::makeHighPass (sr, get ("lowcut"));
        *presence.state = C::makePeakFilter (sr, 3000.0f, 0.8f, gain ("presence"));
        *air.state      = C::makeHighShelf (sr, 10000.0f, 0.707f, gain ("air"));
        split.setCutoffFrequency (get ("essFreq"));
        deEsser.setThreshold (get ("essThr"));
        comp.setThreshold (get ("compThr"));
        comp.setRatio (get ("ratio"));
        output.setGainDecibels (get ("output"));
    }

    using Filter = juce::dsp::ProcessorDuplicator<juce::dsp::IIR::Filter<float>, juce::dsp::IIR::Coefficients<float>>;

    APVTS params { *this, nullptr, "params", makeLayout() };
    Filter lowCut, presence, air;
    juce::dsp::LinkwitzRileyFilter<float> split;
    juce::dsp::Compressor<float> deEsser, comp;
    juce::dsp::Gain<float> output;
};

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new VocalChain(); }
