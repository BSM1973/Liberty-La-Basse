#include <juce_audio_utils/juce_audio_utils.h>
#include <array>
#include <memory>

namespace {
const auto bg = juce::Colour::fromRGB(16, 24, 33);
const auto panel = juce::Colour::fromRGB(27, 36, 46);
const auto copper = juce::Colour::fromRGB(197, 141, 98);
const auto ink = juce::Colour::fromRGB(239, 252, 253);
const auto muted = juce::Colour::fromRGB(154, 168, 180);
juce::String u(const char* s) { return juce::String::fromUTF8(s); }
class FoundationEditor final : public juce::AudioProcessorEditor {
public:
    explicit FoundationEditor(juce::AudioProcessor& p) : AudioProcessorEditor(p) {
        for (size_t i = 0; i < tabs.size(); ++i) {
            tabs[i] = std::make_unique<juce::TextButton>(u(names[i]));
            tabs[i]->setColour(juce::TextButton::buttonColourId, panel);
            tabs[i]->setColour(juce::TextButton::buttonOnColourId, copper.darker(0.65f));
            tabs[i]->setColour(juce::TextButton::textColourOffId, ink);
            tabs[i]->setColour(juce::TextButton::textColourOnId, copper.brighter(0.3f));
            tabs[i]->onClick = [this, i] { selected = i; refresh(); };
            addAndMakeVisible(*tabs[i]);
        }
        song.setButtonText(u("Réduire la Song Track"));
        song.onClick = [this] { collapsed = !collapsed; song.setButtonText(collapsed ? u("Afficher la Song Track") : u("Réduire la Song Track")); resized(); repaint(); };
        addAndMakeVisible(song);
        setResizable(true, true);
        setResizeLimits(1000, 620, 2400, 1500);
        setSize(1542, 960);
        refresh();
    }
    void resized() override {
        auto strip = getLocalBounds().reduced(20, 0).withTrimmedTop(74).removeFromTop(48);
        for (size_t i = 0; i < tabs.size(); ++i) {
            const int w = strip.getWidth() / static_cast<int>(tabs.size() - i);
            tabs[i]->setBounds(strip.removeFromLeft(w).reduced(1, 2));
        }
        song.setBounds(getWidth()-226, getHeight()-songHeight()-62, 200, 30);
    }
    void paint(juce::Graphics& g) override {
        g.fillAll(bg);
        draw(g, "LA BASSE", {22, 8, 205, 35}, 29, copper, true);
        draw(g, "LIBERTY MUSIC SOFTWARE", {24, 43, 210, 17}, 11, ink, true);
        header(g, "BANQUE", "Factory Bank", 252, 138);
        header(g, "INSTRUMENT", "Style", 398, 110);
        header(g, u("PRÉRÉGLAGE"), "Classic Fingerstyle", 516, 220);
        draw(g, "UI ONLY  /  v0.1.1", {getWidth()-210, 15, 188, 40}, 14, muted, false);
        const int bottom = getHeight()-songHeight()-70;
        auto work = juce::Rectangle<int>(20, 136, getWidth()-40, bottom-144);
        g.setColour(panel); g.fillRoundedRectangle(work.toFloat(), 5);
        draw(g, u(names[selected]), work.reduced(24).removeFromTop(38), 27, ink, true);
        draw(g, u("Fondation native — écran détaillé à reconstruire selon la capture de référence."), work.reduced(24).withTrimmedTop(48).removeFromTop(28), 16, muted, false);
        auto track = juce::Rectangle<int>(20, bottom, getWidth()-40, songHeight());
        g.setColour(panel); g.fillRoundedRectangle(track.toFloat(), 5);
        draw(g, "SONG TRACK", track.reduced(12).removeFromTop(32), 13, copper, true);
        if (!collapsed) {
            auto grid = track.reduced(12).withTrimmedTop(38);
            g.setColour(bg); g.fillRect(grid);
            const int step = juce::jmax(1, grid.getWidth()/16);
            for (int i=0; i<16; ++i) {
                const int x=grid.getX()+i*step;
                g.setColour(muted.withAlpha(0.18f)); g.drawVerticalLine(x, float(grid.getY()), float(grid.getBottom()));
                draw(g, juce::String(i+1), {x+4, grid.getY(), step-4, 20}, 11, muted, false);
            }
        }
        draw(g, u("TRANSPORT — à reconstruire"), {24,getHeight()-64,400,34}, 14, copper, false);
        draw(g, u("Interface uniquement · aucun son ni MIDI émis"), {24,getHeight()-26,getWidth()-48,20}, 12, muted, false);
    }
private:
    static constexpr std::array<const char*, 9> names{"BASS","GROOVES","ÉDITEUR","DRUMS & KEYS","AUDIO TRACKER","MIXEUR","EFFETS","BIBLIOTHÈQUES","RÉGLAGES"};
    std::array<std::unique_ptr<juce::TextButton>,9> tabs;
    juce::TextButton song;
    size_t selected = 0;
    bool collapsed = false;
    int songHeight() const { return collapsed ? 42 : juce::jlimit(110, 178, getHeight()/5); }
    void refresh() { for(size_t i=0;i<tabs.size();++i) tabs[i]->setToggleState(i==selected, juce::dontSendNotification); repaint(); }
    static void draw(juce::Graphics& g, const juce::String& s, juce::Rectangle<int> r, float sz, juce::Colour c, bool bold) {
        g.setColour(c);
        g.setFont(juce::Font(juce::FontOptions(sz, bold ? juce::Font::bold : juce::Font::plain)));
        g.drawFittedText(s,r,juce::Justification::centredLeft,1);
    }
    void header(juce::Graphics& g,const juce::String& label,const juce::String& value,int x,int w) {
        g.setColour(panel); g.fillRoundedRectangle(juce::Rectangle<float>(float(x),12.0f,float(w),49.0f),4);
        draw(g,label,{x+10,15,w-20,14},10,muted,true);
        draw(g,value,{x+10,31,w-20,24},15,ink,true);
    }
};
class Processor final : public juce::AudioProcessor {
public:
    Processor() : AudioProcessor(BusesProperties().withOutput("Output",juce::AudioChannelSet::stereo(),true)) {}
    const juce::String getName() const override { return "LA BASSE"; }
    void prepareToPlay(double,int) override {}
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& l) const override { return l.getMainOutputChannelSet()==juce::AudioChannelSet::stereo(); }
    void processBlock(juce::AudioBuffer<float>& b,juce::MidiBuffer& m) override { b.clear(); m.clear(); }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override { return new FoundationEditor(*this); }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return "Style"; }
    void changeProgramName(int,const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock& b) override { b.setSize(0); }
    void setStateInformation(const void*,int) override {}
};
}
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Processor(); }
