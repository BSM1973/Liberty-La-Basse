#include <juce_audio_utils/juce_audio_utils.h>
#include <memory>
#include <iostream>
#include <cmath>
#include <algorithm>
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();
void setStyleQAState(juce::AudioProcessorEditor&,int);
bool runStyleFretQA(juce::AudioProcessorEditor&,juce::String&);
bool styleHasArtwork(juce::AudioProcessorEditor&);
bool styleHasReferenceArtwork(juce::AudioProcessorEditor&);
bool runStyleFretClickQA(juce::AudioProcessorEditor&,juce::String&);
bool runStyleInteractionQA(juce::AudioProcessorEditor&,juce::String&);
bool runStyleAcousticExport(juce::AudioProcessorEditor&,const juce::File&,juce::String&,int);
void seedStyleUiState(juce::AudioProcessorEditor&);
juce::String snapshotStyleUiState(juce::AudioProcessorEditor&);
void syncStyleUiState(juce::AudioProcessorEditor&);
bool armStyleLiveMidiQA(juce::AudioProcessorEditor&);
bool styleBassFactoryQA();
void styleBassAuditionQA(juce::AudioProcessorEditor&);
bool styleLocalAudioClickQA(juce::AudioProcessorEditor&,int);
void styleLocalAudioStopQA(juce::AudioProcessorEditor&);
bool styleSongArtSetupQA(juce::AudioProcessorEditor&,int,int);
bool styleSongArtClickQA(juce::AudioProcessorEditor&,int);
bool styleBassToneQA(juce::AudioProcessorEditor&,int);
bool styleBassMixQA(juce::AudioProcessorEditor&,int,int);
void styleBassArtSelectQA(juce::AudioProcessorEditor&,int);
void styleBassArtPreviewQA(juce::AudioProcessorEditor&,int);
bool styleBassArtClipQA(juce::AudioProcessorEditor&,int);
void disarmStyleLiveMidiQA(juce::AudioProcessorEditor&);
bool liveMidiQA(juce::AudioProcessor& processor,juce::AudioProcessorEditor& editor){
 struct Host final:juce::AudioPlayHead{
  PositionInfo position;
  juce::Optional<PositionInfo> getPosition()const override{return position;}
 } host;
 bool pass=true;
 auto record=[&](const char* name,bool ok){std::cout<<name<<": "<<(ok?"PASS":"FAIL")<<"\n";pass=pass&&ok;};
 processor.setPlayHead(&host);processor.prepareToPlay(48000,64);
 juce::AudioBuffer<float> audio(2,64);juce::MidiBuffer midi;
 host.position.setBpm(120.0);host.position.setPpqPosition(0.0);host.position.setIsPlaying(true);
 midi.clear();processor.processBlock(audio,midi);record("default-disarmed",processor.producesMidi()&&midi.isEmpty());
 record("native-arm",armStyleLiveMidiQA(editor));
 audio.setSample(0,0,1.0f);midi.clear();processor.processBlock(audio,midi);
 bool note=false,bend=false;
 for(const auto meta:midi){const auto message=meta.getMessage();note|=message.isNoteOn()&&message.getNoteNumber()==40&&meta.samplePosition==0;bend|=message.isPitchWheel();}
 record("host-block-midi-and-bend",note&&bend);
 float peak=audio.getMagnitude(0,0,64);
 for(int block=1;block<64;++block){host.position.setPpqPosition(block*64.0/24000.0);midi.clear();processor.processBlock(audio,midi);peak=juce::jmax(peak,audio.getMagnitude(0,0,64));}
 record("armed-midi-clip-real-audio",peak>0.0001f);
 host.position.setPpqPosition(64*64.0/24000.0);host.position.setIsPlaying(false);
 midi.clear();processor.processBlock(audio,midi);
 bool off=false,neutral=false;
 for(const auto meta:midi){const auto message=meta.getMessage();off|=message.isNoteOff()&&message.getNoteNumber()==40;neutral|=message.isPitchWheel()&&message.getPitchWheelValue()==8192;}
 record("transport-stop-releases",off&&neutral);
 midi.clear();processor.processBlock(audio,midi);record("stopped-silent",midi.isEmpty());
 host.position.setPpqPosition(0.0);host.position.setIsPlaying(true);
 midi.clear();processor.processBlock(audio,midi);record("transport-restart",!midi.isEmpty());
 disarmStyleLiveMidiQA(editor);host.position.setPpqPosition(64.0/24000.0);midi.clear();processor.processBlock(audio,midi);
 off=false;for(const auto meta:midi)off|=meta.getMessage().isNoteOff();
 record("editor-disarm-releases",off);
 host.position.setPpqPosition(0.0);midi.clear();processor.processBlock(audio,midi);record("disarmed-silent",midi.isEmpty());
 record("rearm",armStyleLiveMidiQA(editor));midi.clear();processor.processBlock(audio,midi);
 juce::MemoryBlock state;processor.getStateInformation(state);processor.setStateInformation(state.getData(),int(state.getSize()));
 host.position.setPpqPosition(64.0/24000.0);midi.clear();processor.processBlock(audio,midi);off=false;
 for(const auto meta:midi)off|=meta.getMessage().isNoteOff();
 record("project-restore-releases",off);
 midi.clear();processor.processBlock(audio,midi);record("project-restore-disarmed",midi.isEmpty());
 record("embedded-factory-complete",styleBassFactoryQA());
 processor.releaseResources();processor.prepareToPlay(48000,64);
 styleBassAuditionQA(editor);float previewPeak=0;bool previewMidiClean=true;
 for(int block=0;block<75;++block){midi.clear();processor.processBlock(audio,midi);previewPeak=juce::jmax(previewPeak,audio.getMagnitude(0,0,64));previewMidiClean&=midi.isEmpty();}
 record("native-keyboard-audible-no-midi-echo",previewPeak>0.0001f&&previewMidiClean);
 processor.releaseResources();processor.setPlayHead(nullptr);return pass;
}
bool bassArticulationNativeQA(){
 struct Host final:juce::AudioPlayHead{
  PositionInfo position;
  juce::Optional<PositionInfo> getPosition()const override{return position;}
 };
 bool pass=true;
 auto record=[&](const char* n,bool ok){std::cout<<n<<": "<<(ok?"PASS":"FAIL")<<"\n";pass&=ok;};
 auto capture=[&](int art,int route,int target=-1,int blocks=64,int tonePreset=-1,int mixPreset=-1,int mute=-1){
  std::unique_ptr<juce::AudioProcessor> p(createPluginFilter());
  std::unique_ptr<juce::AudioProcessorEditor> editor(p->createEditor());
  std::vector<float> result;
  if(!editor)return result;
  if(tonePreset>=0)record("native amp preset UI and mixer",styleBassToneQA(*editor,tonePreset));
  if(mixPreset>=0)record("native mixer factory preset and mute",styleBassMixQA(*editor,mixPreset,mute));
  Host host;p->setPlayHead(&host);p->prepareToPlay(48000,64);
  host.position.setBpm(120.);host.position.setIsPlaying(route==2);
  if(route==0)styleBassArtSelectQA(*editor,art);
  if(route==1)styleBassArtPreviewQA(*editor,art);
  if(route==2)record("arm per-note articulation",styleBassArtClipQA(*editor,art));
  bool expectedMidi=false,unexpectedMidi=false;
  int pitch=target>=0?target:art==14?60:art==3?40:28;
  juce::AudioBuffer<float> audio(2,64);juce::MidiBuffer midi;
  for(int block=0;block<blocks;++block){
   host.position.setPpqPosition(block*64./24000.);
   midi.clear();if(route==0&&block==0)midi.addEvent(juce::MidiMessage::noteOn(1,pitch,juce::uint8(100)),0);
   p->processBlock(audio,midi);
   for(const auto meta:midi){const auto msg=meta.getMessage();expectedMidi|=msg.isNoteOn()&&msg.getNoteNumber()==pitch;unexpectedMidi|=route!=2;}
   for(int i=0;i<64;++i)result.push_back(audio.getSample(0,i));
  }
  record("route MIDI isolation",!unexpectedMidi&&(route!=2||expectedMidi));
  p->releaseResources();p->setPlayHead(nullptr);return result;
 };
 const auto regular=capture(0,0);
 for(int art:{5,18,20,2,3,4,19,14,15,16,21}){
  const int blocks=(art==15||art==16)?160:64;
  const int pitch=art==14?60:art==3?40:28;
  auto baseline=(pitch==28&&blocks==64)?regular:capture(0,0,pitch,blocks);
  auto host=capture(art,0,-1,blocks),preview=capture(art,1,-1,blocks),clip=capture(art,2,-1,blocks);
  double energy=0,difference=0;
  for(std::size_t i=0;i<host.size();++i){energy+=std::abs(host[i]);if(i<baseline.size())difference+=std::abs(host[i]-baseline[i]);}
  record("recorded articulation audible and distinct",energy>.001&&difference>.001);
  record("host / virtual keyboard / piano roll same actual recording",!host.empty()&&host==preview&&host==clip);
 }
 for(int preset=1;preset<=4;++preset){
  auto host=capture(0,0,-1,160,preset),preview=capture(0,1,-1,160,preset),clip=capture(0,2,-1,160,preset);
  auto dry=capture(0,0,-1,160);double diff=0;
  for(std::size_t i=0;i<host.size()&&i<dry.size();++i)diff+=std::abs(host[i]-dry[i]);
  record("native tone changes rendered DI",diff>.001);
  record("tone host / preview / clip exact",!host.empty()&&host==preview&&host==clip);
 }
 for(int preset=1;preset<=4;++preset){
  auto host=capture(0,0,-1,160,-1,preset),preview=capture(0,1,-1,160,-1,preset),clip=capture(0,2,-1,160,-1,preset);
  auto ampOnly=capture(0,0,-1,160,preset);double difference=0;
  for(std::size_t i=0;i<host.size()&&i<ampOnly.size();++i)difference+=std::abs(host[i]-ampOnly[i]);
  record("factory mix preset changes output",difference>.001);
  record("factory mix preset identical generator routing",!host.empty()&&host==preview&&host==clip);
 }
 for(int route=0;route<3;++route){
  const auto muted=capture(0,route,-1,64,-1,0,route==1?2:route==2?1:0);bool zero=!muted.empty();
  for(float v:muted)zero&=v==0.f;
  record("native per-source mute silences audio without suppressing MIDI",zero);
 }
 return pass;
}

// G5.10: render a repeatable stereo reference from the native processor.
// This is automated playback of factory recordings, not a physical DAW test.
bool localAudioUIQA(){
 bool pass=true;
 const char* names[]={"virtual keyboard","effects preview","song play","groove preview","piano roll play","drums/keys bass preview","tracker transcription preview","piano roll keyboard","preset preview","library preview","settings preview","last factory groove"};
 for(int action=0;action<12;++action){
  std::unique_ptr<juce::AudioProcessor> p(createPluginFilter());
  std::unique_ptr<juce::AudioProcessorEditor> e(p->createEditor());if(!e)return false;
  // No host playhead and no incoming MIDI, including first click before prepare.
  if(action!=0)p->prepareToPlay(48000,64);
  if(!styleLocalAudioClickQA(*e,action))return false;
  if(action==0)p->prepareToPlay(48000,64);
  juce::AudioBuffer<float> audio(2,64);juce::MidiBuffer midi;float peak=0;bool clean=true;
  for(int n=0;n<900;++n){midi.clear();p->processBlock(audio,midi);peak=std::max(peak,audio.getMagnitude(0,0,64));clean&=midi.isEmpty();}
  const bool heard=peak>.0001f&&clean;pass&=heard;
  styleLocalAudioStopQA(*e);
  bool stopped=true;
  for(int n=0;n<1500;++n){midi.clear();p->processBlock(audio,midi);if(n>=1490)stopped&=audio.getMagnitude(0,0,64)==0.f&&audio.getMagnitude(1,0,64)==0.f;stopped&=midi.isEmpty();}
  pass&=stopped;std::cout<<names[action]<<" audio / stop : "<<(heard&&stopped?"PASS":"FAIL")<<" peak="<<peak<<"\n";
  p->releaseResources();
 }
 return pass;
}
// Compare actual PCM from SONG Play: note-specific vs active UI selection,
// including a change during playback and restoration of note-specific mode.
bool songArticulationQA(){
 using PCM=std::vector<std::int16_t>;
 auto render=[](int mode,int id,PCM& pcm){
  std::unique_ptr<juce::AudioProcessor> p(createPluginFilter());
  std::unique_ptr<juce::AudioProcessorEditor> e(p->createEditor());if(!e)return false;
  p->prepareToPlay(48000,64);if(!styleSongArtSetupQA(*e,mode,id))return false;
  juce::AudioBuffer<float> audio(2,64);juce::MidiBuffer midi;float peak=0.f;
  for(int n=0;n<900;++n){
   if(mode==2&&n==225&&!styleSongArtClickQA(*e,id))return false;
   midi.clear();p->processBlock(audio,midi);if(!midi.isEmpty())return false;
   for(int i=0;i<64;++i)for(int ch=0;ch<2;++ch){float x=audio.getSample(ch,i);if(!std::isfinite(x))return false;peak=std::max(peak,std::abs(x));pcm.push_back(std::int16_t(std::lround(32767.f*std::clamp(x,-1.f,1.f))));}
  }
  styleLocalAudioStopQA(*e);p->releaseResources();return peak>.0001f;
 };
 bool ok=true;PCM normal;if(!render(0,0,normal))return false;
 for(int id=0;id<22;++id){
  PCM notes,active;if(!render(0,id,notes)||!render(1,id,active))return false;
  bool match=notes==active;ok&=match;std::cout<<"SONG articulation "<<id<<" note/active PCM: "<<(match?"PASS":"FAIL")<<"\n";
  if(id==1||id==2||id==4||id==5||id==15||id==16||id==18||id==19||id==21)ok&=notes!=normal;
 }
 PCM changed,mixed,restored,ghost;
 if(!render(2,5,changed)||!render(4,5,mixed)||!render(3,5,restored)||!render(0,5,ghost))return false;
 const bool dynamic=changed==mixed&&changed!=normal&&changed!=ghost, revert=restored==ghost;
 std::cout<<"SONG live selection "<<(dynamic?"PASS":"FAIL")<<"; note mode restored "<<(revert?"PASS":"FAIL")<<"\n";
 return ok&&dynamic&&revert;
}
bool bassPhysicalReferenceQA(const juce::File& folder){
 if(folder.createDirectory().failed())return false;
 constexpr int rate=48000,block=64,frames=108800;
 auto render=[&](int art,int preset,const juce::String& name){
  std::unique_ptr<juce::AudioProcessor> p(createPluginFilter());
  std::unique_ptr<juce::AudioProcessorEditor> editor(p->createEditor());
  if(!editor||!styleBassMixQA(*editor,preset,-1))return false;
  styleBassArtSelectQA(*editor,art);
  p->prepareToPlay(rate,block);
  juce::AudioBuffer<float> audio(2,block);juce::MidiBuffer midi;
  juce::MemoryOutputStream pcm;
  // 0.1s and 0.35s note-on, overlap 25ms, final note-off at 0.65s.
  int first=art==14?60:art==3?40:28,second=art==14?62:art==3?43:33;
  if(art==8||art==11)std::swap(first,second);
  int positions[]={4800,16800,18000,31200};
  juce::MidiMessage events[]={juce::MidiMessage::noteOn(1,first,juce::uint8(100)),juce::MidiMessage::noteOn(1,second,juce::uint8(85)),juce::MidiMessage::noteOff(1,first),juce::MidiMessage::noteOff(1,second)};
  float peak=0.f;bool ok=true;
  for(int start=0;start<frames;start+=block){
   midi.clear();for(int k=0;k<4;++k)if(positions[k]>=start&&positions[k]<start+block)midi.addEvent(events[k],positions[k]-start);
   p->processBlock(audio,midi);ok&=midi.isEmpty();
   for(int i=0;i<block;++i)for(int ch=0;ch<2;++ch){
    const float x=audio.getSample(ch,i);
    if(!std::isfinite(x)||std::abs(x)>.980001f){ok=false;pcm.writeShort(0);continue;}
    peak=std::max(peak,std::abs(x));
    if(start+i<4800||start+i>=103200)ok&=x==0.f;
    pcm.writeShort(static_cast<short>(std::lround(x*32767.f)));
   }
  }
  p->releaseResources();
  std::cout<<name.toRawUTF8()<<": peak="<<peak<<" "<<(ok&&peak>.0001f?"PASS":"FAIL")<<"\n";
  return ok&&peak>.0001f&&pcm.getDataSize()==size_t(frames*4)&&folder.getChildFile(name+".pcm").replaceWithData(pcm.getData(),pcm.getDataSize());
 };
 for(int art=0;art<22;++art)if(!render(art,0,"art-"+juce::String(art)))return false;
 for(int preset=0;preset<5;++preset)if(!render(0,preset,"preset-"+juce::String(preset)))return false;
 return true;
}

bool seedStyleMidiProfileQA(juce::AudioProcessorEditor&);
std::vector<std::uint8_t> styleMidiProfileBytesQA(juce::AudioProcessorEditor&);
bool styleMidiProfileArmedQA(juce::AudioProcessorEditor&);
bool armStyleMidiProfileQA(juce::AudioProcessorEditor&);
bool projectMidiQA(){
 struct Host final:juce::AudioPlayHead{
  PositionInfo position;
  juce::Optional<PositionInfo> getPosition()const override{return position;}
 } host;
 bool pass=true;auto record=[&](const char* n,bool ok){std::cout<<n<<": "<<(ok?"PASS":"FAIL")<<"\n";pass=pass&&ok;};
 std::unique_ptr<juce::AudioProcessor> p(createPluginFilter()),other(createPluginFilter());
 std::unique_ptr<juce::AudioProcessorEditor> editor(p->createEditor()),second(other->createEditor());
 if(!editor||!second)return false;
 record("profile-ui",seedStyleMidiProfileQA(*editor));
 const auto expected=styleMidiProfileBytesQA(*editor);
 juce::MemoryInputStream input(expected.data(),expected.size(),false);juce::MidiFile file;
 bool keys=false,bend=false;
 if(!expected.empty()&&file.readFrom(input)&&file.getNumTracks()==1)for(int i=0;i<file.getTrack(0)->getNumEvents();++i){
  auto& m=file.getTrack(0)->getEventPointer(i)->message;keys|=m.isNoteOn()&&m.getNoteNumber()==25;bend|=m.isPitchWheel();
 }
 record("profile-and-curve-midi",keys&&bend);
 juce::MemoryBlock state;p->getStateInformation(state);
 other->setStateInformation(state.getData(),int(state.getSize()));syncStyleUiState(*second);
 record("project-recall-byte-identical",styleMidiProfileBytesQA(*second)==expected&&!expected.empty());
 record("project-recall-disarmed",!styleMidiProfileArmedQA(*second));
 record("arm-before-close",armStyleMidiProfileQA(*editor));
 p->setPlayHead(&host);p->prepareToPlay(48000,64);
 juce::AudioBuffer<float> audio(2,64);juce::MidiBuffer midi;
 host.position.setBpm(120.0);host.position.setPpqPosition(0.0);host.position.setIsPlaying(true);
 editor.reset();p->processBlock(audio,midi);bool sounding=false;
 for(const auto meta:midi)sounding|=meta.getMessage().isNoteOn()&&meta.getMessage().getNoteNumber()==40;
 record("closed-editor-keeps-midi",sounding);
 editor.reset(p->createEditor());record("reopen-keeps-arm",editor&&styleMidiProfileArmedQA(*editor)&&styleMidiProfileBytesQA(*editor)==expected);
 p->setStateInformation(state.getData(),int(state.getSize()));
 host.position.setPpqPosition(64.0/24000.0);p->processBlock(audio,midi);bool off=false;
 for(const auto meta:midi)off|=meta.getMessage().isNoteOff()&&meta.getMessage().getNoteNumber()==40;
 record("recall-releases-live-notes",off);
 if(editor){syncStyleUiState(*editor);record("recall-not-armed",!styleMidiProfileArmedQA(*editor));}
 auto json=juce::JSON::parse(juce::String::fromUTF8(static_cast<const char*>(state.getData()),int(state.getSize())));
 auto* root=json.getDynamicObject();
 if(!root)return false;
 auto settings=root->getProperty("editorMidi");if(!settings.getDynamicObject())return false;
 settings.getDynamicObject()->setProperty("normal",40);
 auto invalid=juce::JSON::toString(json,true);
 other->setStateInformation(invalid.toRawUTF8(),int(invalid.getNumBytesAsUTF8()));syncStyleUiState(*second);
 auto fallback=styleMidiProfileBytesQA(*second);
 record("invalid-profile-neutral-fallback",!fallback.empty()&&fallback!=expected&&!styleMidiProfileArmedQA(*second));
 root->removeProperty("editorMidi");auto legacy=juce::JSON::toString(json,true);
 other->setStateInformation(legacy.toRawUTF8(),int(legacy.getNumBytesAsUTF8()));syncStyleUiState(*second);
 record("legacy-project-neutral",styleMidiProfileBytesQA(*second)==fallback);
 p->releaseResources();p->setPlayHead(nullptr);return pass;
}
bool stateQA(juce::String& report){
 report="test,result\n";bool pass=true;auto record=[&](const char* name,bool ok){report+=juce::String(name)+","+(ok?"PASS":"FAIL")+"\n";pass=pass&&ok;};
 std::unique_ptr<juce::AudioProcessor> first(createPluginFilter()),second(createPluginFilter());
 std::unique_ptr<juce::AudioProcessorEditor> a(first->createEditor()),b(second->createEditor());
 if(!a||!b)return false;
 const auto baseline=snapshotStyleUiState(*b);
 seedStyleUiState(*a);const auto expected=snapshotStyleUiState(*a);
 juce::MemoryBlock saved;first->getStateInformation(saved);
 record("nonempty-state",saved.getSize()>0&&expected!=baseline);
 record("independent-instance",snapshotStyleUiState(*b)==baseline);
 a.reset();a.reset(first->createEditor());record("editor-reopen",a&&snapshotStyleUiState(*a)==expected);
 second->setStateInformation(saved.getData(),int(saved.getSize()));syncStyleUiState(*b);
 record("restore-open-editor",snapshotStyleUiState(*b)==expected);
 b.reset();b.reset(second->createEditor());record("restore-new-editor",b&&snapshotStyleUiState(*b)==expected);
 const char bad[]="invalid JSON";second->setStateInformation(bad,int(sizeof(bad)-1));syncStyleUiState(*b);
 record("invalid-state-ignored",snapshotStyleUiState(*b)==expected);
 juce::MemoryBlock roundtrip;second->getStateInformation(roundtrip);
 record("serialized-roundtrip",roundtrip==saved);
 return pass;
}
int main(int argc,char** argv){
 juce::ScopedJuceInitialiser_GUI gui;
 std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
 std::unique_ptr<juce::AudioProcessorEditor> editor(processor->createEditor());
 if(!editor)return 1;
 if(argc==2&&juce::String(argv[1])=="--song-articulation-qa")return songArticulationQA()?0:23;
 if(argc==2&&juce::String(argv[1])=="--local-audio-qa")return localAudioUIQA()?0:22;
 if(argc==3&&juce::String(argv[1])=="--physical-audio-reference")return bassPhysicalReferenceQA(juce::File::getCurrentWorkingDirectory().getChildFile(juce::String::fromUTF8(argv[2])))?0:21;
 if(argc==3&&juce::String(argv[1])=="--physical-midi-reference"){
  const auto bytes=styleMidiProfileBytesQA(*editor);
  const auto out=juce::File::getCurrentWorkingDirectory().getChildFile(juce::String::fromUTF8(argv[2]));
  if(bytes.empty()||!out.getParentDirectory().createDirectory().wasOk()||!out.replaceWithData(bytes.data(),bytes.size()))return 19;
  std::cout<<"G4.10 default native draft reference written (not physical capture)\n";return 0;
 }
 if(argc==2&&juce::String(argv[1])=="--bass-articulation-qa")return bassArticulationNativeQA()?0:20;
 if(argc==2&&juce::String(argv[1])=="--project-midi-qa")return projectMidiQA()?0:18;
 if(argc==2&&juce::String(argv[1])=="--live-midi-qa")return liveMidiQA(*processor,*editor)?0:17;
 if((argc==3||argc==4)&&juce::String(argv[1])=="--analyse-di"){int windowMs=120;if(argc==4){if(juce::String(argv[3])=="100")windowMs=100;else if(juce::String(argv[3])=="adaptive")windowMs=0;else if(juce::String(argv[3])=="adaptive100")windowMs=1;else if(juce::String(argv[3])=="adaptive100fast")windowMs=2;else if(juce::String(argv[3])=="recovery70")windowMs=3;else if(juce::String(argv[3])=="recovery50")windowMs=4;else if(juce::String(argv[3])=="recovery40")windowMs=5;else if(juce::String(argv[3])=="dense")windowMs=6;else if(juce::String(argv[3])=="denseguarded")windowMs=7;else if(juce::String(argv[3])=="densefast")windowMs=8;else if(juce::String(argv[3])=="densearticulation")windowMs=9;else if(juce::String(argv[3])=="default")windowMs=-1;else return 14;}juce::String result;if(!runStyleAcousticExport(*editor,juce::File::getCurrentWorkingDirectory().getChildFile(juce::String::fromUTF8(argv[2])),result,windowMs)){std::cerr<<"DI import failed\n";return 13;}std::cout<<result.toRawUTF8()<<"\n";return 0;}
 if(argc!=1)return 14;
 auto out=juce::File::getCurrentWorkingDirectory().getChildFile("style-ui-qa");
 if(out.createDirectory().failed())return 2;
 juce::String report;
 const bool fretOk=runStyleFretQA(*editor,report);
 if(!out.getChildFile("fret-geometry.csv").replaceWithText(report))return 7;
 juce::String clickReport;
 const bool clickOk=runStyleFretClickQA(*editor,clickReport);
 if(!out.getChildFile("fret-clicks.csv").replaceWithText(clickReport))return 10;
 const bool exactArtwork=styleHasReferenceArtwork(*editor);
 if(!out.getChildFile("qualification.txt").replaceWithText(juce::String("Fret coordinate checks (528 centres + 6 outside checks): ")+(fretOk?"PASS":"FAIL")+"\nArtwork loaded: "+(styleHasArtwork(*editor)?"YES":"NO - photorealistic qualification blocked")+"\nExact embedded reference: "+(exactArtwork?"YES":"NO - BLOCKED")+"\nNative click routing (528 cases): "+(exactArtwork?(clickOk?"PASS":"FAIL"):"SKIPPED - reference absent")+"\nNative screenshot visual approval: PENDING\n"))return 8;
 juce::String interactions;
 const bool interactionsOk=runStyleInteractionQA(*editor,interactions);
 if(!out.getChildFile("ui-interactions.csv").replaceWithText(interactions))return 11;
 juce::String stateReport;const bool stateOk=stateQA(stateReport);
 if(!out.getChildFile("ui-state.csv").replaceWithText(stateReport))return 12;
 if(!fretOk||!clickOk||!interactionsOk||!stateOk)return 9;
 juce::String visualReport="state,width,height,decoded,non_uniform,pixel_fidelity\n";
 auto verifySnapshot=[&](const juce::Image& original,const juce::File& file,const juce::String& name,int width){
  const auto decoded=juce::ImageFileFormat::loadFrom(file);
  const int height=juce::roundToInt(width*960.0/1542.0);
  const bool dimensions=original.getWidth()==width&&original.getHeight()==height&&decoded.isValid()&&decoded.getWidth()==width&&decoded.getHeight()==height;
  bool varied=false;bool fidelity=dimensions;if(dimensions){
   for(int y=0;y<height&&fidelity;y+=17)for(int x=0;x<width;x+=17)if(decoded.getPixelAt(x,y)!=original.getPixelAt(x,y)){fidelity=false;break;}
   const auto first=decoded.getPixelAt(0,0);
   for(int y=0;y<height&&!varied;y+=8)for(int x=0;x<width;x+=8)if(decoded.getPixelAt(x,y)!=first){varied=true;break;}
  }
  visualReport+=name+","+juce::String(width)+","+juce::String(height)+","+(dimensions?"PASS":"FAIL")+","+(varied?"PASS":"FAIL")+","+(fidelity?"PASS":"FAIL")+"\n";
  return dimensions&&varied&&fidelity;
 };
 const int widths[]={1157,1542,1928};
 for(auto w:widths){
  editor->setSize(w,juce::roundToInt(w*960.0/1542.0));
  auto snapshot=editor->createComponentSnapshot(editor->getLocalBounds(),true,1.0f);
  if(!snapshot.isValid())return 3;
  auto file=out.getChildFile("bass-"+juce::String(w)+".png");file.deleteFile();
  auto stream=file.createOutputStream();juce::PNGImageFormat png;
  if(!stream||!png.writeImageToStream(snapshot,*stream))return 4;
  stream->flush();
  stream.reset();if(!verifySnapshot(snapshot,file,"bass",w))return 15;
  std::cout<<"Captured "<<w<<" x "<<editor->getHeight()<<"\n";
 }
 const char* names[]={"bass","performance","articulations","presets","collapsed","grooves","grooves-rhythm","grooves-clips","editor","editor-fretboard","drums-keys-a","drums-keys-b","drums-keys-three-four","drums-keys-six-eight","audio-tracker","audio-tracker-zoom","audio-tracker-corrections","audio-tracker-original","audio-tracker-hd","audio-tracker-hd-zoom"};
 for(auto w:widths)for(int state=1;state<=19;++state){
  editor->setSize(w,juce::roundToInt(w*960.0/1542.0));
  setStyleQAState(*editor,state);
  auto snapshot=editor->createComponentSnapshot(editor->getLocalBounds(),true,1.0f);
  if(!snapshot.isValid())return 5;
  auto file=out.getChildFile(juce::String(names[state])+"-"+juce::String(w)+".png");file.deleteFile();
  auto stream=file.createOutputStream();juce::PNGImageFormat png;
  if(!stream||!png.writeImageToStream(snapshot,*stream))return 6;
  stream->flush();stream.reset();
  if(!verifySnapshot(snapshot,file,juce::String(names[state]),w))return 15;
 }
 if(!out.getChildFile("native-snapshot-integrity.csv").replaceWithText(visualReport))return 16;
 return 0;
}
