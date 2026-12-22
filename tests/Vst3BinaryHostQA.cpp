#include <juce_audio_utils/juce_audio_utils.h>
#include <iostream>
#include <cmath>

int main(int argc,char** argv){
    juce::ScopedJuceInitialiser_GUI gui;
    if(argc!=2){std::cerr<<"VST3 bundle path required\n";return 1;}
    const juce::File bundle(juce::String::fromUTF8(argv[1]));
    if(!bundle.exists()){std::cerr<<"VST3 bundle missing\n";return 2;}
    juce::VST3PluginFormat format;
    juce::OwnedArray<juce::PluginDescription> descriptions;
    format.findAllTypesForFile(descriptions,bundle.getFullPathName());
    if(descriptions.isEmpty()){std::cerr<<"VST3 scan found no classes\n";return 3;}
    auto* description=descriptions[0];
    for(auto* candidate:descriptions)if(candidate->name=="LA BASSE"){description=candidate;break;}
    juce::String error;
    auto plugin=format.createInstanceFromDescription(*description,48000,64,error);
    if(!plugin){std::cerr<<"VST3 instance failed: "<<error.toRawUTF8()<<"\n";return 4;}
    struct Host final:juce::AudioPlayHead{
        PositionInfo position;
        juce::Optional<PositionInfo> getPosition()const override{return position;}
    } host;
    bool pass=true;
    auto record=[&](const char* name,bool ok){std::cout<<name<<": "<<(ok?"PASS":"FAIL")<<"\n";pass=pass&&ok;};
    record("binary-identity",plugin->getName().equalsIgnoreCase("LA BASSE")||description->name.equalsIgnoreCase("LA BASSE"));
    record("actual-vst3-midi-output-bus",plugin->producesMidi());
    record("actual-vst3-midi-input-bus",plugin->acceptsMidi());
    record("actual-vst3-stereo-output",plugin->getTotalNumOutputChannels()==2);
    plugin->setPlayHead(&host);
    host.position.setBpm(120.0);host.position.setIsPlaying(true);host.position.setPpqPosition(0.0);
    for(double sampleRate:{44100.,48000.,96000.}){
        plugin->prepareToPlay(sampleRate,256);
        juce::AudioBuffer<float> audio(juce::jmax(2,juce::jmax(plugin->getTotalNumOutputChannels(),plugin->getTotalNumInputChannels())),256);
        juce::MidiBuffer midi;
        // A disarmed sequencer still emits no MIDI, but the instrument must
        // now play real audio in response to host input.
        audio.clear();audio.setSample(0,0,1.0f);midi.clear();
        plugin->processBlock(audio,midi);
        record("disarmed-binary-midi-silent",midi.isEmpty());
        record("idle-binary-audio-silent",audio.getMagnitude(0,0,256)==0.0f&&audio.getMagnitude(1,0,256)==0.0f);
        float peak=0;bool clean=true;
        for(int block=0;block<64;++block){
            audio.clear();midi.clear();
            if(block==0)midi.addEvent(juce::MidiMessage::noteOn(1,28,(juce::uint8)100),32);
            host.position.setPpqPosition((block+1)*256*120.0/(60.0*sampleRate));
            plugin->processBlock(audio,midi);
            clean=clean&&midi.isEmpty();
            if(block==0)record("sample-offset-silent-before-note",audio.getMagnitude(0,0,32)==0.0f);
            peak=std::max(peak,audio.getMagnitude(0,0,256));
            clean=clean&&audio.getMagnitude(0,0,256)==audio.getMagnitude(1,0,256);
        }
        record("real-binary-audible-stereo",peak>0.0001f&&peak<=0.98f&&clean);
        // G5.7 includes real release recordings. Verify audible release past
        // the old 80 ms voice fade, then require exact silence at a fixed
        // wall-clock deadline, independently of block size/sample rate.
        constexpr double releaseDeadline=1.5;
        const double declaredTail=plugin->getTailLengthSeconds();
        record("real-binary-declared-tail",std::isfinite(declaredTail)
            &&std::abs(declaredTail-releaseDeadline)<=1.0/sampleRate);
        const int stopBlock=int(std::ceil(releaseDeadline*sampleRate/256.0));
        bool releaseClean=true,afterDeadlineSilent=true;
        float recordedTailPeak=0;
        for(int block=0;block<stopBlock+4;++block){
            audio.clear();midi.clear();if(block==0)midi.addEvent(juce::MidiMessage::noteOff(1,28),0);
            plugin->processBlock(audio,midi);
            const float left=audio.getMagnitude(0,0,256),right=audio.getMagnitude(1,0,256);
            releaseClean=releaseClean&&midi.isEmpty()&&std::isfinite(left)&&left==right&&left<=.98f;
            if(block*256>=int(.100*sampleRate)&&block<stopBlock)recordedTailPeak=std::max(recordedTailPeak,left);
            if(block>=stopBlock)afterDeadlineSilent=afterDeadlineSilent&&left==0.f&&right==0.f;
        }
        record("real-binary-recorded-release-tail",recordedTailPeak>0.000001f);
        record("real-binary-note-release",releaseClean&&afterDeadlineSilent);
        juce::MemoryBlock state;plugin->getStateInformation(state);
        record("vst3-state-block",state.getSize()>0);
        if(state.getSize()>0)plugin->setStateInformation(state.getData(),int(state.getSize()));
        midi.clear();audio.clear();host.position.setIsPlaying(false);
        plugin->processBlock(audio,midi);record("vst3-stopped-after-state",midi.isEmpty());
        host.position.setIsPlaying(true);
        plugin->releaseResources();
    }
    plugin->setPlayHead(nullptr);
    std::cout<<"G5.1 actual VST3 audio + G4.9 MIDI host smoke: "<<(pass?"PASS":"FAIL")<<"\n";
    return pass?0:5;
}
