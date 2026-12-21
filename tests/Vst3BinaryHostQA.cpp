#include <juce_audio_utils/juce_audio_utils.h>
#include <iostream>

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
        for(int block=0;block<3;++block){
            audio.clear();audio.setSample(0,0,1.0f);
            midi.clear();midi.addEvent(juce::MidiMessage::noteOn(1,40,(juce::uint8)100),0);
            host.position.setPpqPosition(block*256*120.0/(60.0*sampleRate));
            plugin->processBlock(audio,midi);
            record("disarmed-binary-midi-silent",midi.isEmpty());
            record("disarmed-binary-audio-silent",audio.getMagnitude(0,0,256)==0.0f&&audio.getMagnitude(1,0,256)==0.0f);
        }
        juce::MemoryBlock state;plugin->getStateInformation(state);
        record("vst3-state-block",state.getSize()>0);
        if(state.getSize()>0)plugin->setStateInformation(state.getData(),int(state.getSize()));
        midi.clear();audio.clear();host.position.setIsPlaying(false);
        plugin->processBlock(audio,midi);record("vst3-stopped-after-state",midi.isEmpty());
        host.position.setIsPlaying(true);
        plugin->releaseResources();
    }
    plugin->setPlayHead(nullptr);
    std::cout<<"G4.9 actual VST3 binary host smoke: "<<(pass?"PASS":"FAIL")<<"\n";
    return pass?0:5;
}
