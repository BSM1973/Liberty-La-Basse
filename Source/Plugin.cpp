#include <juce_audio_utils/juce_audio_utils.h>
#include "PianoRollMidiExport.h"
#include "RealtimeMidi.h"
#include "BassSoundEngine.h"
#include "BassToneEngine.h"
#include "BassMixerEngine.h"
#include "BassLocalPlayback.h"
#include "BassGrooveBank.h"
#include "BassFactoryData.h"
#include "BassMultisampleData.h"
#include "BassArticulationData.h"
#include "BassPerformanceData.h"
#include "BassHarmonicsData.h"
#include "BassNoiseData.h"
#include "BassArticulationPlan.h"
#include <array>
#include <functional>
#include <vector>
#include <cmath>
#include <algorithm>
#if defined(STYLE_UI_QA) || defined(LIBERTY_AT_HYBRID_PREVIEW)
#include "AudioTrackerTimeline.h"
#endif
#ifdef STYLE_UI_QA
#include "AudioTrackerOriginEvidence.h"
#include "AudioTrackerSlideEvidence.h"
#include "AudioTrackerLegatoEvidence.h"
#include "AudioTrackerReattackEvidence.h"
#include "AudioTrackerUnpitchedEvidence.h"
#include "AudioTrackerFusionEvidence.h"
#include "AudioTrackerQuietPartition.h"
#include <chrono>
#include <ctime>
#if JUCE_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#elif JUCE_MAC
#include <sys/resource.h>
#endif
#endif
#ifdef LA_BASSE_ARTWORK
#include "BinaryData.h"
#endif
namespace {
const auto bg=juce::Colour(0xff14191d), panel=juce::Colour(0xff1c2226), border=juce::Colour(0xff323a40);
const auto copper=juce::Colour(0xffc9a078), ink=juce::Colour(0xffeffcfd), muted=juce::Colour(0xff9aa8b4), ice=juce::Colour(0xff79c9e2);
juce::String u(const char* s){return juce::String::fromUTF8(s);}
using R=juce::Rectangle<float>;
using ToneSettings=liberty::bass::tone::Settings;
juce::var encodeTone(const ToneSettings& s){
 juce::Array<juce::var> a;a.add(s.enabled?1:0);a.add(s.amp);a.add(s.cab);for(int v:s.value)a.add(v);return juce::var(a);
}
ToneSettings decodeTone(const juce::var& data){
 auto* a=data.getArray();if(!a||a->size()!=3+liberty::bass::tone::count)return {};
 for(const auto& v:*a)if(!v.isInt()&&!v.isInt64())return {};
 auto in=[&](int i,int hi){const auto v=juce::int64(a->getReference(i));return v>=0&&v<=hi;};
 if(!in(0,1)||!in(1,2)||!in(2,3))return {};
 ToneSettings s;s.enabled=int(a->getReference(0))!=0;s.amp=int(a->getReference(1));s.cab=int(a->getReference(2));
 for(int i=0;i<liberty::bass::tone::count;++i){if(!in(i+3,100))return {};s.value[std::size_t(i)]=int(a->getReference(i+3));}return s;
}

using MixerSettings=liberty::bass::mixer::Settings;
juce::var encodeMixer(const MixerSettings& s){
 juce::Array<juce::var> a;for(auto v:s.level)a.add(v);for(auto v:s.pan)a.add(v);
 a.add(int(s.mute));a.add(int(s.solo));a.add(s.master);a.add(s.route);a.add(s.fx);return juce::var(a);
}
MixerSettings decodeMixer(const juce::var& data){
 auto* a=data.getArray();if(!a||a->size()!=11)return {};
 constexpr int limits[]={100,100,100,100,100,100,7,7,100,3,100};
 for(int i=0;i<11;++i){const auto& v=a->getReference(i);if(!v.isInt()&&!v.isInt64())return {};
  if(juce::int64(v)<0||juce::int64(v)>limits[i])return {};}
 MixerSettings s;for(int i=0;i<3;++i){s.level[i]=int(a->getReference(i));s.pan[i]=int(a->getReference(i+3));}
 s.mute=unsigned(int(a->getReference(6)));s.solo=unsigned(int(a->getReference(7)));
 s.master=int(a->getReference(8));s.route=int(a->getReference(9));s.fx=int(a->getReference(10));return s;
}
struct UiStateStore {
 juce::CriticalSection mutex; juce::String json; uint64_t revision=0;
 liberty::bass::ArtMailbox liveMidi;
 liberty::bass::local::Mailbox localPlayback;
 std::atomic<unsigned> localFinished{0},localPosition{0},localGenerationCounter{0};
 std::atomic<unsigned> preview{0};std::atomic<int> bassArt{0},songArtOverride{-1};
 std::atomic<unsigned> noiseMix{30u|(50u<<8)};
 std::atomic<std::uint64_t> toneWord{ToneSettings{}.pack()};
 std::atomic<unsigned> tonePeak{0};
 std::atomic<std::uint64_t> mixerWord{MixerSettings{}.pack()};
 std::array<std::atomic<unsigned>,3> mixerPeak{};
 static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
 void setNoiseMix(float strings,float frets)noexcept{
  auto pct=[](float v){return unsigned(juce::roundToInt(100.f*(std::isfinite(v)?juce::jlimit(0.f,1.f,v):0.f)));};
  noiseMix.store(pct(strings)|(pct(frets)<<8),std::memory_order_release);
 }
 static_assert(std::atomic<unsigned>::is_always_lock_free);
 void stopAudition() noexcept {preview.store(((preview.load(std::memory_order_relaxed)+(1u<<19))&0xfff80000u),std::memory_order_release);}
 void audition(int n,int v,int art) noexcept {if(n<28||n>64||v<1||v>127||art<0||art>21)return;const unsigned data=unsigned(n)|(unsigned(v)<<7)|(unsigned(art)<<14);preview.store(((preview.load(std::memory_order_relaxed)+(1u<<19))&0xfff80000u)|data,std::memory_order_release);}
 bool liveArmed=false;unsigned liveArmEpoch=0;liberty::piano::Bytes liveArmBytes;juce::String liveArmClip;
 std::pair<juce::String,uint64_t> read(){const juce::ScopedLock l(mutex);return {json,revision};}
 bool publish(const juce::String& value,uint64_t& seen){const juce::ScopedLock l(mutex);if(seen!=revision)return false;if(json!=value){json=value;++revision;}seen=revision;return true;}
 void restore(const juce::String& value){const juce::ScopedLock l(mutex);liveMidi.epoch.fetch_add(1,std::memory_order_release);json=value;++revision;}
};
class FoundationEditor final: public juce::AudioProcessorEditor, public juce::FileDragAndDropTarget, private juce::Timer {
public:
 explicit FoundationEditor(juce::AudioProcessor& p,UiStateStore& store):AudioProcessorEditor(p),uiStore(store) {
#ifdef LA_BASSE_ARTWORK
 artwork=juce::ImageFileFormat::loadFrom(BinaryData::StyleArtwork_png,BinaryData::StyleArtwork_pngSize);
#endif
 if(!artwork.isValid()) artwork=juce::ImageFileFormat::loadFrom(juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("Liberty Music Software/LA BASSE/StyleArtwork.png"));
 prepareArtwork();
 setResizable(true,true);setResizeLimits(1000,622,2400,1494);
 if(auto* c=getConstrainer())c->setFixedAspectRatio(1542.0/960.0);
 search.setColour(juce::TextEditor::backgroundColourId,bg);search.setColour(juce::TextEditor::textColourId,ink);search.setColour(juce::TextEditor::outlineColourId,border);search.setTextToShowWhenEmpty(u("Rechercher un preset..."),muted);search.onTextChange=[this]{repaint();};addChildComponent(search);
 setupGrooves();setSize(1542,960);syncUi();publishUi();startTimerHz(30);
 }
 ~FoundationEditor()override{stopTimer();stopLocal();}
 void resized() override {search.setBounds(juce::Rectangle<float>(402,287,656,30).transformedBy(juce::AffineTransform::scale(getWidth()/1542.0f,getHeight()/960.0f)).toNearestInt());search.setFont(juce::Font(juce::FontOptions("Arial",juce::jlimit(10.0f,22.0f,14.0f*getHeight()/960.0f),juce::Font::plain)));grooveSearch.setBounds(R(307,249,563,27).transformedBy(juce::AffineTransform::scale(getWidth()/1542.0f,getHeight()/960.0f)).toNearestInt());grooveSearch.setFont(juce::Font(juce::FontOptions("Arial",juce::jlimit(10.0f,22.0f,14.0f*getHeight()/960.0f),juce::Font::plain)));}
 void paint(juce::Graphics& g) override {
  g.fillAll(bg);g.addTransform(juce::AffineTransform::scale(getWidth()/1542.0f,getHeight()/960.0f));
  hits.clear();dragZones.clear();
  header(g);
  if(tab==0) bass(g);else if(tab==1)grooves(g);else if(tab==2)noteEditor(g);else if(tab==3)drumsKeys(g);else if(tab==4){
#if defined(STYLE_UI_QA) || defined(LIBERTY_AT_HYBRID_PREVIEW)
  if(hdVisible())qaHdPaint(g);else
#endif
  audioTracker(g);
 }else if(tab==5||tab==6)tonePanel(g,tab==5);else if(tab==7)libraryPanel(g);else settingsPanel(g);
  songTrack(g);transport(g);
  if(presetOpen) presetDialog(g);else grooveDragOverlay(g);
 }
 void mouseDown(const juce::MouseEvent& e) override { syncUi();dispatchClick(point(e));if(tab==4&&atEditing&&atDragging&&e.mods.isPopupMenu()){atDragging=false;atChooseArt();}publishUi(); }
 void dispatchClick(juce::Point<float> p){
  hover=p;activeDrag=-1;toneDrag=-1;mixDrag=-1;grooveSlider=-1;grooveDragItem=-1;grooveDragging=false;editorDragging=false;editorDragIndex=-1;editorMarquee=false;dkSlider=-1;atSlider=-1;
#if defined(STYLE_UI_QA) || defined(LIBERTY_AT_HYBRID_PREVIEW)
  qaHdDragging=false;
  if(!presetOpen&&tab==4&&hdVisible()&&qaHdBegin(p)){repaint();return;}
#endif
  if(!presetOpen&&tab==0&&!allArts&&velocityBounds().contains(p)){activeDrag=13;setVelocity(p.x);repaint();return;}
  if(!presetOpen && !allArts && tab==0 && R(1203,618,278,20).contains(p)){activeDrag=12;values[12]=1.0f-juce::jlimit(0.0f,1.0f,(p.x-1203)/278);repaint();return;}
  for(int i=int(dragZones.size())-1;i>=0;--i)if(dragZones[size_t(i)].r.contains(p)){activeDrag=dragZones[size_t(i)].index;dragStart=p.y;dragValue=values[size_t(activeDrag)];return;}
  for(auto it=hits.rbegin();it!=hits.rend();++it)if(it->r.contains(p)){auto fn=it->fn;fn();repaint();return;}
 }
 void mouseDrag(const juce::MouseEvent& e) override { syncUi();dragTo(point(e));
#if defined(STYLE_UI_QA) || defined(LIBERTY_AT_HYBRID_PREVIEW)
  if(qaHdDragging)return;
#endif
  publishUi(); }
 void dragTo(juce::Point<float> pos){
#if defined(STYLE_UI_QA) || defined(LIBERTY_AT_HYBRID_PREVIEW)
  if(qaHdDragging){qaHdUpdate(pos);return;}
#endif
  if(tab==5&&!presetOpen&&mixDrag>=0){mixSet(mixDrag,mixDragBounds,pos.x);return;}
  if((tab==5||tab==6)&&!presetOpen&&toneDrag>=0){toneSet(toneDrag,toneDragBounds,pos.x);return;}
  if(tab==4&&!presetOpen&&atMarquee){atUpdateMarquee(pos);return;}
  if(tab==4&&!presetOpen&&atDragging){atDragDelta=juce::roundToInt((pos.x-atDragX)*atWindow()/1034.0f);repaint();return;}
  if(tab==4&&!presetOpen&&atSlider>=0){atSetSlider(atSlider,pos.x);return;}
  if(tab==3&&!presetOpen&&dkSlider>=0){dkSetSlider(dkSlider,pos.x);return;}
  if(tab==2&&!presetOpen&&editorMarquee){editorUpdateMarquee(pos);return;}
  if(tab==2&&!presetOpen&&editorDragging){editorDrag(pos);return;}
  if(tab==1&&!presetOpen&&grooveSlider>=0){setGrooveSlider(grooveSlider,pos.x);repaint();return;}
  if(tab==1&&!presetOpen&&grooveDragItem>=0){updateGrooveDrag(pos);return;}
  if(activeDrag==13){setVelocity(pos.x);repaint();return;}
  if(activeDrag==12){values[12]=1.0f-juce::jlimit(0.0f,1.0f,(pos.x-1203)/278);repaint();return;}
  if(activeDrag>=0){values[size_t(activeDrag)]=juce::jlimit(0.0f,1.0f,dragValue+(dragStart-pos.y)/160.0f);if(activeDrag==8||activeDrag==9)uiStore.setNoiseMix(values[8],values[9]);repaint();}
 }
 void mouseUp(const juce::MouseEvent& e) override{
#if defined(STYLE_UI_QA) || defined(LIBERTY_AT_HYBRID_PREVIEW)
  if(qaHdDragging){qaHdFinish(point(e));publishUi();return;}
#endif
  if(atMarquee){atUpdateMarquee(point(e));atMarquee=false;repaint();}if(atDragging){atDragDelta=juce::roundToInt((point(e).x-atDragX)*atWindow()/1034.0f);atFinishDrag();publishUi();}if(grooveDragItem>=0){syncUi();finishGrooveDrag(point(e));publishUi();}activeDrag=-1;toneDrag=-1;mixDrag=-1;grooveSlider=-1;dkSlider=-1;atSlider=-1;if(editorDragging)editorFinishDrag();if(editorMarquee){editorMarquee=false;repaint();}}
 void mouseMove(const juce::MouseEvent& e) override {hover=point(e);repaint();}
 void mouseExit(const juce::MouseEvent&) override {hover={-100,-100};repaint();}
 void mouseDoubleClick(const juce::MouseEvent& e) override {syncUi();if(presetOpen){auto pos=point(e);if(R(402,378,610,273).contains(pos)){int row=int((pos.y-378)/39);for(int i=0;i<int(presets.size());++i)if(visiblePreset(i)){if(row--==0){selectPreset(i);closePresets();repaint();break;}}}}else if(!allArts){auto pos=point(e);for(const auto& d:dragZones)if(d.r.contains(pos)){values[size_t(d.index)]=defaults[size_t(d.index)];repaint();break;}}publishUi();}
#ifdef STYLE_UI_QA
 juce::String qaStateSnapshot() const {return captureUi();}
 void qaSyncState(){syncUi();}
 void qaSeedState(){
  toneSettings=ToneSettings::preset(3);mixerSettings=MixerSettings::preset(3);mixerSettings.pan[2]=63;selectPreset(2);art=21;selectFret(3,10);velocity=117;values[1]=.31f;values[12]=.82f;favourites[2]=true;bpm=147;beatsPerBar=3;mode=1;collapsed=true;follow=false;loop=false;
  editTrack(0,12,"Pocket Motif");editTrack(1,12,u("Pré-refrain"));editTrack(2,12,"G7");resetGrooveFilters();trackClips={};selectGroove(5);grooveVariation=2;grooveSwing=63;grooveHuman=41;grooveTempo=111;insertGroove(5,1);selectGroove(3);insertGroove(3,8);grooveFavourites[5]=true;editorNotes=demoEditorNotes();editorSelected=3;editorChange(4,119);editorAdd(63,40);TrackClip custom{"Edited Demo",4};custom.customNotes=true;custom.notes=editorNotes;putClip(4,custom);selectedBar=4;editorLoadSelectedClip();editorSelected=0;editorChange(4,123);dkTake=1;dkValues[0]=67;dkSteps[0]^=2;publishUi();
 }
 void qaState(int state){qaHdDragging=false;qaHdSnapshot=false;if(qaClipSnapshot){trackClips=qaSavedClips;qaClipSnapshot=false;}setTab(state>=14?4:state>=10?3:state>=8?2:state>=5?1:0);mode=state==1?1:0;allArts=state==2;closePresets();collapsed=state==4;if(state==3)openPresets();if(state>=5&&state<=7){resetGrooveFilters();rhythmOpen=state==6;grooveAuto=false;grooveSwing=16;grooveHuman=12;grooveVariation=0;selectGroove(0);grooveTempo=grooveBank[0].tempo;groovePlaying=false;}
  if(state==6){for(int j=0;j<16;++j)if(grooveVisualNote(2,j,0))rhythmMask|=1u<<j;refreshGrooveSelection();}
  if(state==7){qaSavedClips=trackClips;qaClipSnapshot=true;trackClips={};trackClips[0]={u(grooveBank[5].name),2,5,1,25,18,82};trackClips[2]={u(grooveBank[0].name),4,0,0,16,12,96};trackClips[6]={u(grooveBank[3].name),8,3,2,35,20,108};selectedBar=0;}
  if(state>=14){atReset();if(state==15){atZoom=1;atMarkers=false;atStart=64;}if(state==16||state==17){atName=u("Test synthétique.wav");atHasAnalysis=true;atDuration=4000;atValues[5]=20;atPitch.fill(0);atConfidence.fill(0);atPitchLevel.fill(0);atPeaks.fill(0);atRms.fill(0);for(int i=16;i<80;++i){atPitch[size_t(i)]=4000;atConfidence[size_t(i)]=100;atPitchLevel[size_t(i)]=500;atPeaks[size_t(i)]=650;atRms[size_t(i)]=450;}for(int i=112;i<176;++i){atPitch[size_t(i)]=4300;atConfidence[size_t(i)]=100;atPitchLevel[size_t(i)]=250;atPeaks[size_t(i)]=400;atRms[size_t(i)]=200;}atBeginEdit();atSelected=0;atSetManualArt(23);atChangeVelocity(10);if(state==17)atToggleCompare();}}
  if(state>=10&&state<=13){dkReset();dkTake=state==11?1:0;if(state==12)dkSetMeter(1);if(state==13){dkSetMeter(2);dkSetBars(8);dkPage=1;dkTake=1;}}
  if(state>=8&&state<=9){editorMulti=false;editorSelection.clear();editorFretboard=state==9;editorTool=0;editorH=editorV=editorStart=0;editorTop=52;editorGrid=1;editorSelected=juce::jmin(3,int(editorNotes.size())-1);}
  if(state==18||state==19){qaHdSnapshot=true;qaHdSetup(state==19);}
  repaint();}
 bool qaFret(juce::String& report){
  int checks=0,failed=0;
  report="width,height,collapsed,string,fret,midi,x,y,result\n";
  const int widths[]={1157,1542,1928};
  for(int w:widths)for(int c=0;c<2;++c){
   setSize(w,juce::roundToInt(w*960.0/1542.0));collapsed=c!=0;
   auto fit=juce::RectanglePlacement(juce::RectanglePlacement::centred).appliedTo(R(0,0,1149,389),artworkBounds());
   for(int str=0;str<4;++str)for(int fr=0;fr<22;++fr){
    const auto pt=fretPoint(fit,str,fr);selectFret((str+1)%4,(fr+1)%22);
    // Simulate actual host pixel coordinates, then map them to reference layout.
    auto host=juce::Point<float>(float(juce::roundToInt(pt.x*getWidth()/1542.0f)),float(juce::roundToInt(pt.y*getHeight()/960.0f)));
    pickFret(fit,{host.x*1542.0f/getWidth(),host.y*960.0f/getHeight()});
    const bool ok=stringIndex==str&&fret==fr&&note==openNotes[size_t(str)]+fr&&fit.contains(pt);
    ++checks;if(!ok)++failed;
    report<<w<<","<<getHeight()<<","<<c<<","<<str<<","<<fr<<","<<note<<","<<juce::String(pt.x,2)<<","<<juce::String(pt.y,2)<<","<<(ok?"PASS":"FAIL")<<"\n";
   }
   const int old=note;pickFret(fit,{fit.getX(),fit.getBottom()});++checks;if(note!=old)++failed;
  }
  collapsed=false;setSize(1542,960);selectFret(1,12);
  return checks==534&&failed==0;
 }
 bool qaArtwork() const {return artwork.isValid();}
 bool qaReferenceArtwork() const {
#ifdef LA_BASSE_REFERENCE_ARTWORK
  return artwork.isValid() && artwork.getWidth()==1149 && artwork.getHeight()==389;
#else
  return false;
#endif
 }
 bool qaFretClicks(juce::String& report){
  report="width,height,collapsed,string,fret,result\n";
  if(!qaReferenceArtwork()){report+="SKIPPED - exact embedded reference absent\n";return true;}
  int checks=0,failed=0;
  const int widths[]={1157,1542,1928};
  tab=0;mode=0;allArts=false;closePresets();follow=true;
  for(int w:widths)for(int c=0;c<2;++c){
   setSize(w,juce::roundToInt(w*960.0/1542.0));collapsed=c!=0;
   // Paint the actual editor to build its click targets, not a separate mockup.
   auto frame=createComponentSnapshot(getLocalBounds(),true,1.0f);
   if(!frame.isValid())return false;
   auto fit=juce::RectanglePlacement(juce::RectanglePlacement::centred).appliedTo(artwork.getBounds().toFloat(),artworkBounds());
   for(int str=0;str<4;++str)for(int fr=0;fr<22;++fr){
    const auto pt=fretPoint(fit,str,fr);selectFret((str+1)%4,(fr+1)%22);
    const float hx=float(juce::roundToInt(pt.x*getWidth()/1542.0f)),hy=float(juce::roundToInt(pt.y*getHeight()/960.0f));
    dispatchClick({hx*1542.0f/getWidth(),hy*960.0f/getHeight()});
    const bool ok=stringIndex==str&&fret==fr&&note==openNotes[size_t(str)]+fr;
    ++checks;if(!ok)++failed;
    report<<w<<","<<getHeight()<<","<<c<<","<<str<<","<<fr<<","<<(ok?"PASS":"FAIL")<<"\n";
   }
  }
  collapsed=false;setSize(1542,960);selectFret(1,12);hover={-100,-100};
  return checks==528&&failed==0;
 }
 // QA-only export: identical importer, estimator and default detection settings as the UI.
 static double qaProcessCpuMs(){
#if JUCE_WINDOWS
  FILETIME creation{},exitTime{},kernel{},user{};if(!::GetProcessTimes(::GetCurrentProcess(),&creation,&exitTime,&kernel,&user))return -1.0;ULARGE_INTEGER k{},u{};k.LowPart=kernel.dwLowDateTime;k.HighPart=kernel.dwHighDateTime;u.LowPart=user.dwLowDateTime;u.HighPart=user.dwHighDateTime;return double(k.QuadPart+u.QuadPart)/10000.0;
#else
  const auto ticks=std::clock();return ticks==std::clock_t(-1)?-1.0:1000.0*double(ticks)/CLOCKS_PER_SEC;
#endif
 }
 static juce::var qaPeakResidentBytes(){
#if JUCE_WINDOWS
  PROCESS_MEMORY_COUNTERS counters{};counters.cb=sizeof(counters);
  if(::K32GetProcessMemoryInfo(::GetCurrentProcess(),&counters,sizeof(counters)))return juce::var(juce::int64(counters.PeakWorkingSetSize));
#elif JUCE_MAC
  struct rusage usage{};if(::getrusage(RUSAGE_SELF,&usage)==0)return juce::var(juce::int64(usage.ru_maxrss));
#endif
  return {};
 }
#endif
#if defined(STYLE_UI_QA) || defined(LIBERTY_AT_HYBRID_PREVIEW)
 struct ATDenseRow{double start,end,contextStart,contextEnd;int pitch,velocity,hint,score,cents;bool clipped;int contextHint=-1,contextScore=0;};
 struct ATDenseResult{int shortRecovered=0;std::vector<ATDenseRow> notes;int blocks=0,seams=0,ambiguous=0,frames=0,supported=0,vetoEnergy=0,vetoContext=0;double maxBin=0;std::vector<std::int64_t> qaCoreBoundaries;bool qaQuietPartition=false;};
 static int atDenseBlockCount(juce::int64 samples,double rate){return samples<=2.0*rate?1:int(std::ceil(samples/(1.5*rate)));}
 // Shared offline block analysis: disjoint cores own timestamps, overlapping margins supply context.
 bool atAnalyseDense(juce::AudioFormatReader& source,const juce::String& name,bool guarded,bool fast,bool qaReset,ATDenseResult& result){
  auto* reader=&source;result={};
  const double sr=reader->sampleRate;
  const auto total=reader->lengthInSamples;
  const int blocks=atDenseBlockCount(total,sr);
  const auto margin=juce::int64(std::llround(sr*.250));
  // G3.11 correction: keep the original equal-core block budget but avoid
  // cutting long mono QA phrases through a voiced gesture when a complete
  // quiet partition exists. Production/preview import, one/two-block
  // analyses, thresholds and ambiguity fallback are unchanged.
  auto& cores=result.qaCoreBoundaries;
#ifdef STYLE_UI_QA
  for(int i=0;i<=blocks;++i)cores.push_back(total*i/blocks);
  if(qaReset&&guarded&&blocks>=3&&reader->numChannels==1&&sr>=44100&&sr<=192000&&sr==std::round(sr)){
   juce::AudioBuffer<float> original(1,int(total));original.clear();
   if(reader->read(&original,0,int(total),0,true,false)){
    const auto plan=at_evidence::quietDensePartition(original.getReadPointer(0),total,int(sr),blocks);
    if(!plan.empty()&&plan!=cores){cores=plan;result.qaQuietPartition=true;}
   }
  }
#endif
  auto& notes=result.notes;notes.reserve(256);auto& seams=result.seams;auto& ambiguous=result.ambiguous;auto& frames=result.frames;auto& supported=result.supported;auto& vetoEnergy=result.vetoEnergy;auto& vetoContext=result.vetoContext;result.blocks=blocks;
  // A short envelope dip near a core boundary may be masked by a 5 ms
  // grid. Only use this additional veto in the upper bass register, where
  // a 4 ms central interval is less vulnerable to low-frequency phase.
  auto shortReattack=[&](juce::int64 centre,int pitch,double ratio=.12){
   if(pitch<40)return false;
   const int half=juce::jmax(1,juce::roundToInt(sr*.002));
   const int inner=juce::roundToInt(sr*.010),outer=juce::roundToInt(sr*.030);
   if(centre<outer||centre+outer>total||inner<=half)return false;
   juce::AudioBuffer<float> local(int(reader->numChannels),2*outer);local.clear();
   if(!reader->read(&local,0,2*outer,centre-outer,true,reader->numChannels>1))return false;
   auto power=[&](int a,int b){
    double p=0;for(int ch=0;ch<local.getNumChannels();++ch)for(int i=a;i<b;++i){const double x=local.getSample(ch,i);if(!std::isfinite(x))return -1.0;p+=x*x;}
    return p/((b-a)*local.getNumChannels());
   };
   const double left=power(0,outer-inner),right=power(outer+inner,2*outer);
   const double valley=power(outer-half,outer+half);
   const double flank=juce::jmin(left,right);
   return flank>1e-6&&valley>=0&&valley<flank*ratio;
  };
  // Compare local energy on either side of the core boundary. This is a
  // conservative heuristic, not evidence of a particular playing technique.
  auto seamEnergy=[&](juce::int64 centre){
   const int hop=juce::jmax(1,juce::roundToInt(sr*.005));const int count=16*hop;
   if(centre<8*hop||centre+8*hop>total)return -1;
   juce::AudioBuffer<float> local(int(reader->numChannels),count);local.clear();
   if(!reader->read(&local,0,count,centre-8*hop,true,reader->numChannels>1))return -1;
   std::array<double,16> energy{};
   for(int k=0;k<16;++k){double power=0;for(int ch=0;ch<local.getNumChannels();++ch){const float* v=local.getReadPointer(ch);for(int j=0;j<hop;++j){const double x=v[k*hop+j];if(!std::isfinite(x))return -1;power+=x*x;}}energy[size_t(k)]=power/(hop*local.getNumChannels());}
   double left=0,right=0;for(int k=0;k<4;++k){left+=energy[size_t(k)];right+=energy[size_t(12+k)];}
   const double flank=juce::jmin(left,right)/4.0;if(flank<1e-8)return -1;
   double valley=energy[5];for(int k=6;k<=10;++k)valley=juce::jmin(valley,energy[size_t(k)]);
   return valley<flank*.0625?0:1;
  };
  auto& maxBin=result.maxBin;
  if(qaReset)atReset();
  for(int b=0;b<blocks;++b){
   const auto coreStart=cores.empty()?total*b/blocks:juce::int64(cores[std::size_t(b)]),coreEnd=cores.empty()?total*(b+1)/blocks:juce::int64(cores[std::size_t(b+1)]);
   const auto start=juce::jmax(juce::int64(0),coreStart-margin),end=juce::jmin(total,coreEnd+margin);
   const auto length=end-start;
   if(length<256)return false;
   juce::AudioSubsectionReader section(reader,start,length,false);
   if(qaReset)atReset();
#ifdef STYLE_UI_QA
   atQAShortFrames=atQAShortEvaluated=0;atQARecovered.fill(false);
#endif
   if(!atAnalyseReader(section,name,2,fast))return false;
   maxBin=juce::jmax(maxBin,1000.0*length/(256.0*sr));frames+=256;
   for(const auto& n:atDetectedNotes()){
    const double a=start+n.start*length/256.0,z=start+n.end*length/256.0;
    const double lo=juce::jmax(double(coreStart),a),hi=juce::jmin(double(coreEnd),z);
    if(hi<=lo)continue;
    const bool clipped=lo>a+1e-6||hi<z-1e-6;
    auto hint=atArticulation(n);std::vector<int> cents;for(int k=n.start;k<n.end;++k)if(atPitchVisible(k))cents.push_back(atPitch[size_t(k)]);
    std::sort(cents.begin(),cents.end());
    ATDenseRow row{lo,hi,a,z,n.pitch,atNoteVelocity(n),int(hint.kind),hint.score,cents.empty()?n.pitch*100:cents[cents.size()/2],clipped};
    row.contextHint=row.hint;row.contextScore=row.score;
    if(!notes.empty()&&std::abs(notes.back().end-lo)<1e-6&&std::abs(lo-coreStart)<1e-6&&b>0){
     if(notes.back().pitch==row.pitch&&notes.back().clipped&&row.clipped){
      bool merge=true;
      if(guarded){
       const double minContext=sr*.020;
       const bool bothCross=notes.back().contextStart<=coreStart-minContext&&notes.back().contextEnd>=coreStart+minContext&&a<=coreStart-minContext&&z>=coreStart+minContext;
       const int energy=seamEnergy(coreStart);
       if(energy==0||shortReattack(coreStart,row.pitch)){++vetoEnergy;merge=false;}else if(!bothCross||energy<0){++vetoContext;merge=false;}else ++supported;
      }
      if(merge){auto& prior=notes.back();if(prior.contextHint!=row.contextHint){prior.contextHint=-1;prior.contextScore=0;}else prior.contextScore=juce::jmin(prior.contextScore,row.contextScore);prior.end=hi;prior.contextStart=a;prior.contextEnd=z;prior.clipped=true;++seams;++ambiguous;continue;}
     }
    }
    if(notes.size()>=1024)return false;
    notes.push_back(row);
   }
  }
  // Experimental dense-route interior reattack evidence; standard import unchanged.
  if(guarded&&fast&&blocks==1){
   std::vector<ATDenseRow> split;split.reserve(notes.size());
   const auto step=juce::jmax(1,juce::roundToInt(sr*.002));
   for(const auto& row:notes){
    std::vector<std::pair<juce::int64,juce::int64>> groups;
    if(!row.clipped&&row.pitch>=40&&row.end-row.start>=sr*.150&&row.end-row.start<=sr*.480&&notes.size()+split.size()<1024){
     for(auto pos=juce::int64(std::ceil(row.start+sr*.045));pos<=juce::int64(std::floor(row.end-sr*.025));pos+=step){
      if(!shortReattack(pos,row.pitch,row.pitch<48?.12:.12))continue;
      if(groups.empty()||pos-groups.back().second>3*step)groups.emplace_back(pos,pos);
      else groups.back().second=pos;
     }
    }
    std::vector<double> boundaries;bool valid=!groups.empty()&&groups.size()<=3;
    for(const auto& g:groups){
     const double boundary=double(g.first+(g.second-g.first)/2);
     if(g.second-g.first>6*step||(!boundaries.empty()&&boundary-boundaries.back()<sr*.045))valid=false;
     boundaries.push_back(boundary);
    }
    if(valid){
     auto part=row;
     for(double boundary:boundaries){
      part.end=boundary;part.contextEnd=boundary;part.hint=0;part.score=0;part.contextHint=-1;part.contextScore=0;
      split.push_back(part);part=row;part.start=boundary;part.contextStart=boundary;
     }
     part.hint=0;part.score=0;part.contextHint=-1;part.contextScore=0;split.push_back(part);
    }else split.push_back(row);
   }
   if(split.size()>1024)return false;
   notes=std::move(split);
  }
  // Experimental dense route: replace unsupported triple segmentation only
  // when a single localized acoustic valley supports a two-note boundary.
  if(guarded&&fast&&blocks==1&&notes.size()>=3){
   const auto step=juce::jmax(1,juce::roundToInt(sr*.002));
   for(size_t i=0;i+2<notes.size();++i){
    const auto a=notes[i],b=notes[i+1],c=notes[i+2];
    if(a.pitch<40||a.pitch>=48||a.pitch!=b.pitch||b.pitch!=c.pitch||a.clipped||b.clipped||c.clipped||
       b.start-a.end>sr*.012||c.start-b.end>sr*.012||c.end-a.start>sr*.300||c.end-a.start<sr*.120)continue;
    std::vector<std::pair<juce::int64,juce::int64>> groups;
    for(auto pos=juce::int64(std::ceil(a.start+sr*.045));pos<=juce::int64(std::floor(c.end-sr*.045));pos+=step){
     if(!shortReattack(pos,a.pitch,.20))continue;
     if(groups.empty()||pos-groups.back().second>3*step)groups.emplace_back(pos,pos);
     else groups.back().second=pos;
    }
    if(groups.size()!=1||groups[0].second-groups[0].first>6*step)continue;
    const double boundary=double(groups[0].first+(groups[0].second-groups[0].first)/2);
    if(boundary<b.start-sr*.012||boundary>b.end+sr*.012)continue;
    auto left=a,right=c;
    left.end=boundary;left.contextEnd=boundary;right.start=boundary;right.contextStart=boundary;
    left.velocity=juce::jmax(a.velocity,b.velocity);right.velocity=juce::jmax(b.velocity,c.velocity);
    left.hint=right.hint=0;left.score=right.score=0;left.contextHint=right.contextHint=-1;left.contextScore=right.contextScore=0;
    notes[i]=left;notes[i+1]=right;notes.erase(notes.begin()+i+2);
   }
  }
  // Experimental dense route: recover a third event from a fragmented pair
  // only with two distinct, localized acoustic valleys and adequate spacing.
  if(guarded&&fast&&blocks==1&&notes.size()>=2){
   const auto step=juce::jmax(1,juce::roundToInt(sr*.002));
   for(size_t i=0;i+1<notes.size();++i){
    const auto a=notes[i],b=notes[i+1];
    if(a.pitch<40||a.pitch>=48||a.pitch!=b.pitch||a.clipped||b.clipped||
       b.start<a.end||b.start-a.end>sr*.110||b.end-a.start>sr*.440||b.end-a.start<sr*.150||notes.size()>=1024)continue;
    std::vector<std::pair<juce::int64,juce::int64>> groups;
    for(auto pos=juce::int64(std::ceil(a.start+sr*.045));pos<=juce::int64(std::floor(b.end-sr*.045));pos+=step){
     if(!shortReattack(pos,a.pitch,.12))continue;
     if(groups.empty()||pos-groups.back().second>3*step)groups.emplace_back(pos,pos);
     else groups.back().second=pos;
    }
    if(groups.size()!=2||groups[0].second-groups[0].first>6*step||groups[1].second-groups[1].first>6*step)continue;
    const double x=double(groups[0].first+(groups[0].second-groups[0].first)/2);
    const double y=double(groups[1].first+(groups[1].second-groups[1].first)/2);
    if(y-x<sr*.045)continue;
    auto first=a,middle=a,last=b;
    first.end=x;first.contextEnd=x;middle.start=x;middle.contextStart=x;middle.end=y;middle.contextEnd=y;last.start=y;last.contextStart=y;
    middle.velocity=juce::jmax(a.velocity,b.velocity);
    for(auto* row:{&first,&middle,&last}){row->hint=0;row->score=0;row->contextHint=-1;row->contextScore=0;}
    notes[i]=first;notes[i+1]=middle;notes.insert(notes.begin()+i+2,last);i+=2;
   }
  }
  // Experimental periodic residual: detect an abrupt phase/envelope change
  // against the waveform one fundamental period earlier, not a raw RMS dip.
  if(guarded&&fast&&blocks==1&&notes.size()>=2){
   std::vector<ATDenseRow> output;output.reserve(notes.size());
   for(size_t i=0;i<notes.size();++i){
    const auto& row=notes[i];double best=0;juce::int64 split=-1;
    const bool repeated=(i>0&&notes[i-1].pitch==row.pitch&&row.start-notes[i-1].end<sr*.025)||(i+1<notes.size()&&notes[i+1].pitch==row.pitch&&notes[i+1].start-row.end<sr*.025);
    if(repeated&&!row.clipped&&row.pitch>=40&&row.pitch<48&&row.end-row.start>=sr*.145&&row.end-row.start<=sr*.300&&output.size()+notes.size()<1024){
     const auto first=juce::int64(std::ceil(row.start)),last=juce::int64(std::floor(row.end));
     const int count=int(last-first),lag=juce::jmax(1,juce::roundToInt(sr/(440.0*std::pow(2.0,(row.cents/100.0-69)/12.0))));
     const int step=juce::jmax(1,juce::roundToInt(sr*.002)),guard=juce::jmax(2*lag,juce::roundToInt(sr*.040));
     juce::AudioBuffer<float> data(int(reader->numChannels),count);data.clear();
     if(reader->read(&data,0,count,first,true,reader->numChannels>1)){
      std::vector<double> err(size_t(count)+1,0.0),power(size_t(count)+1,0.0);bool finite=true;
      for(int k=0;k<count;++k){double e=0,p=0;for(int ch=0;ch<data.getNumChannels();++ch){const double x=data.getSample(ch,k),y=k>=lag?data.getSample(ch,k-lag):x;if(!std::isfinite(x)||!std::isfinite(y))finite=false;e+=(x-y)*(x-y);p+=x*x+y*y;}err[size_t(k)+1]=err[size_t(k)]+e;power[size_t(k)+1]=power[size_t(k)]+p;}
      auto ratio=[&](int a,int b){const double p=power[size_t(b)]-power[size_t(a)];return p>1e-6?(err[size_t(b)]-err[size_t(a)])/p:0.;};
      if(finite)for(int k=guard;k+guard<count;k+=step){
       const int half=juce::jmax(1,lag/2);
       const double center=ratio(k-half,k+half),left=ratio(k-2*lag,k-lag),right=ratio(k+lag,k+2*lag);
       const double score=center-juce::jmax(left,right);
       if(center>.20&&score>.16&&score>best){best=score;split=first+k-lag/2;}
      }
     }
    }
    if(split>row.start+sr*.035&&split<row.end-sr*.035){auto left=row,right=row;left.end=left.contextEnd=double(split);right.start=right.contextStart=double(split);for(auto* n:{&left,&right}){n->hint=n->score=0;n->contextHint=-1;n->contextScore=0;}output.push_back(left);output.push_back(right);}
    else output.push_back(row);
   }
   if(output.size()>1024)return false;
   notes=std::move(output);
  }
  // Refine a suspicious boundary between adjacent repeated low notes using
  // a localized periodic residual. Preserve the outer interval and pitch.
  if(guarded&&fast&&blocks==1&&notes.size()>=2){
   for(size_t i=0;i+1<notes.size();++i){
    auto& a=notes[i];auto& b=notes[i+1];
    if(a.clipped||b.clipped||a.pitch<40||a.pitch>=48||a.pitch!=b.pitch||
       a.end-a.start>sr*.085||b.end-b.start<sr*.090||b.end-b.start>sr*.160||
       b.start-a.end<0||b.start-a.end>sr*.018)continue;
    const auto first=juce::int64(std::ceil(a.start)),last=juce::int64(std::floor(b.end));
    const int count=int(last-first),lag=juce::jmax(1,juce::roundToInt(sr/(440.0*std::pow(2.0,(a.cents/100.0-69)/12.0))));
    const int step=juce::jmax(1,juce::roundToInt(sr*.002)),half=juce::jmax(1,lag/2);
    juce::AudioBuffer<float> data(int(reader->numChannels),count);data.clear();
    if(!reader->read(&data,0,count,first,true,reader->numChannels>1))continue;
    std::vector<double> error(size_t(count)+1,0.0),power(size_t(count)+1,0.0);bool finite=true;
    for(int k=0;k<count;++k){double e=0,p=0;for(int ch=0;ch<data.getNumChannels();++ch){const double x=data.getSample(ch,k),y=k>=lag?data.getSample(ch,k-lag):x;if(!std::isfinite(x)||!std::isfinite(y))finite=false;e+=(x-y)*(x-y);p+=x*x+y*y;}error[size_t(k)+1]=error[size_t(k)]+e;power[size_t(k)+1]=power[size_t(k)]+p;}
    if(!finite)continue;
    const auto ratio=[&](int lo,int hi){const double p=power[size_t(hi)]-power[size_t(lo)];return p>1e-6?(error[size_t(hi)]-error[size_t(lo)])/p:0.;};
    const int current=int(std::round(b.start-first));double old=0,best=0;juce::int64 boundary=-1;
    for(int k=juce::jmax(3*lag,current-2*lag);k<=juce::jmin(count-2*lag,current+2*lag);k+=step)old=juce::jmax(old,ratio(k-half,k+half));
    for(int k=juce::jmax(3*lag,current+juce::roundToInt(sr*.020));k+2*lag<count;k+=step){
     const double center=ratio(k-half,k+half),left=ratio(k-2*lag,k-lag),right=ratio(k+lag,k+2*lag);
     const double score=center-juce::jmax(left,right);
     const auto at=first+k-lag/2;
     if(at-a.start<sr*.045||b.end-at<sr*.025)continue;
     if(center>.20&&score>.16&&center>old+.08&&score>best){best=score;boundary=at;}
    }
    if(boundary>=0){a.end=a.contextEnd=double(boundary);b.start=b.contextStart=double(boundary);for(auto* n:{&a,&b}){n->hint=n->score=0;n->contextHint=-1;n->contextScore=0;}++i;}
   }
  }
  return true;
 }
 // Experimental recovery: inspect only uncovered intervals. The original
 // detections are immutable. Require local energy, two consistent periodicity
 // estimates, and an upper-register pitch with enough observed cycles.
 bool atRecoverDenseShort(juce::AudioFormatReader& reader,ATDenseResult& result){
  const double sr=reader.sampleRate;const auto total=reader.lengthInSamples;
  const int hop=juce::jmax(1,juce::roundToInt(sr*.002)),dec=juce::jmax(1,juce::roundToInt(sr/4000.0));
  const double rate=sr/dec;
  const double threshold=juce::jmax(.045,std::pow(10.0,(atValues[3]-100)/20.0));
  std::vector<ATDenseRow> extra;extra.reserve(32);
  juce::AudioBuffer<float> chunk(int(reader.numChannels),hop*128);
  auto inspectWhole=[&](juce::int64 a,juce::int64 b,int leftPitch,int rightPitch,juce::int64 gapStart,juce::int64 gapEnd){
   if(b-a<sr*.020||b-a>sr*.125)return;
   a=juce::jmax(gapStart,a-hop);b=juce::jmin(gapEnd,b+hop);
   const int count=int((b-a)/dec);if(count<84)return;
   juce::AudioBuffer<float> data(int(reader.numChannels),count*dec);data.clear();
   if(!reader.read(&data,0,count*dec,a,true,reader.numChannels>1))return;
   const int ch=reader.numChannels==2&&data.getRMSLevel(1,0,count*dec)>data.getRMSLevel(0,0,count*dec)?1:0;
   std::vector<float> mono(size_t(count),0.f);
   for(int i=0;i<count;++i){double sum=0;for(int j=0;j<dec;++j){const float v=data.getSample(ch,i*dec+j);if(!std::isfinite(v))return;sum+=v;}mono[size_t(i)]=float(sum/dec);}
   // Use the stable interior to avoid onset/offset envelope decorrelation.
   const int trim=juce::jmax(1,juce::roundToInt(rate*.002));
   const int leftTrim=juce::jmin(trim*2,juce::jmax(0,(count-80)/2));
   const int rightTrim=juce::jmin(trim*2,juce::jmax(0,count-80-leftTrim));
   const std::vector<float> inner(mono.begin()+leftTrim,mono.end()-rightTrim);
   const auto first=atEstimatePitch(inner,rate,2,true);
   const int trim2=juce::jmin(trim,juce::jmax(0,(count-80)/2));
   const std::vector<float> wider(mono.begin()+trim2,mono.end()-trim2);
   const auto second=atEstimatePitch(wider,rate,2,true);
   if(first.cents<2800||first.cents>6400||first.confidence<92||second.confidence<82||std::abs(first.cents-second.cents)>35||first.level<100)return;
   const int pitch=juce::roundToInt(first.cents/100.0);
   const double hz=440.0*std::pow(2.0,(first.cents/100.0-69)/12.0);
   if((b-a)*hz/sr<2.3||(first.cents<4000&&(b-a)*hz/sr<3.0))return;
   if((pitch==leftPitch&&a-gapStart<sr*.012)||(pitch==rightPitch&&gapEnd-b<sr*.012))return;
   const int vel=juce::jlimit(1,127,juce::roundToInt(127*std::sqrt(first.level/1000.0)));
   if(std::any_of(extra.begin(),extra.end(),[&](const auto& n){return a<n.end&&b>n.start;}))return; // reject every overlap
   if(result.notes.size()+extra.size()>=1024)return;
   extra.push_back({double(a),double(b),double(a),double(b),pitch,vel,0,0,first.cents,false,-1,0});
  };
  // A voiced gap may contain a short note followed by the undetected onset
  // of the next note. Search locally stable pitch runs instead of assuming
  // the entire gap has one pitch. Existing notes are never modified.
  auto inspect=[&](juce::int64 a,juce::int64 b,int leftPitch,int rightPitch,juce::int64 gapStart,juce::int64 gapEnd){
   const auto before=extra.size();inspectWhole(a,b,leftPitch,rightPitch,gapStart,gapEnd);
   if(extra.size()!=before||b-a<sr*.024||b-a>sr*.280)return;
   const int count=int((b-a)/dec);if(count<96)return;
   juce::AudioBuffer<float> data(int(reader.numChannels),count*dec);data.clear();
   if(!reader.read(&data,0,count*dec,a,true,reader.numChannels>1))return;
   const int ch=reader.numChannels==2&&data.getRMSLevel(1,0,count*dec)>data.getRMSLevel(0,0,count*dec)?1:0;
   std::vector<float> mono(size_t(count),0.f);
   for(int i=0;i<count;++i){double sum=0;for(int j=0;j<dec;++j){const float x=data.getSample(ch,i*dec+j);if(!std::isfinite(x))return;sum+=x;}mono[size_t(i)]=float(sum/dec);}
   const int stride=juce::jmax(1,juce::roundToInt(rate*.004));
   for(double seconds:{.024,.040,.060,.068,.072}){
    const int width=juce::roundToInt(rate*seconds);if(width>count||width<80)continue;
    int first=-1,last=-1,pitch=-1,hits=0,level=0,cents=0;
    auto finish=[&](){
     const bool deepBass=seconds>=.068&&pitch>=23&&pitch<28;
     if(hits>=(deepBass?2:3)&&(deepBass||pitch>=28)&&pitch<=64){
      const auto lo=a+juce::int64(first)*dec,hi=a+juce::int64(last+width)*dec;
      const double hz=440.0*std::pow(2.0,(pitch-69)/12.0);
      if(hi-lo>=sr*.020&&hi-lo<=sr*.130&&(hi-lo)*hz/sr>=(deepBass?2.08:pitch<40?3.0:2.3)&&lo>=gapStart&&hi<=gapEnd&&
         (pitch!=leftPitch||lo-gapStart>=sr*.020)&&(pitch!=rightPitch||gapEnd-hi>=sr*.020)&&
         std::none_of(extra.begin(),extra.end(),[&](const auto& n){return lo<n.end&&hi>n.start;})&&result.notes.size()+extra.size()<1024){
       const int vel=juce::jlimit(1,127,juce::roundToInt(127*std::sqrt(level/1000.0)));
       extra.push_back({double(lo),double(hi),double(lo),double(hi),pitch,vel,0,0,cents,false,-1,0});
      }
     }
     first=last=-1;pitch=-1;hits=level=cents=0;
    };
    std::vector<float> window(size_t(width),0.f);
    for(int k=0;k+width<=count;k+=stride){
     std::copy_n(mono.begin()+k,width,window.begin());
     const auto estimate=atEstimatePitch(window,rate,2,true);
     const int p=juce::roundToInt(estimate.cents/100.0);
     const bool deepBass=seconds>=.068&&p>=23&&p<28;
     const bool usable=estimate.confidence>=(deepBass?94:96)&&estimate.level>=100&&(deepBass||p>=28)&&p<=64&&
       std::abs(estimate.cents-p*100)<=30&&seconds*440.0*std::pow(2.0,(p-69)/12.0)>=(deepBass?2.05:2.2);
     if(!usable){finish();continue;}
     if(p!=pitch){finish();first=k;pitch=p;cents=estimate.cents;}
     last=k;++hits;level=juce::jmax(level,estimate.level);
    }
    finish();
   }
   std::sort(extra.begin(),extra.end(),[](const auto& x,const auto& y){return x.start<y.start;});
  };
  auto scanGaps=[&](const std::vector<ATDenseRow>& anchors,const std::vector<ATDenseRow>* recovered)->bool{
  juce::int64 previous=0;int leftPitch=-1;
  for(size_t i=0;i<=anchors.size();++i){
   const auto end=i<anchors.size()?juce::int64(std::floor(anchors[i].start)):total;
   const int rightPitch=i<anchors.size()?anchors[i].pitch:-1;
   const bool changed=!recovered||std::any_of(recovered->begin(),recovered->end(),[&](const auto& n){return (i>0&&n.start==anchors[i-1].start&&n.end==anchors[i-1].end)||(i<anchors.size()&&n.start==anchors[i].start&&n.end==anchors[i].end);});
   if(changed&&end-previous>=sr*.020){
    juce::int64 run=-1,lastVoiced=-1;
    for(auto offset=previous;offset<end;){
     const int n=int(juce::jmin(juce::int64(hop*128),end-offset));chunk.clear();
     if(!reader.read(&chunk,0,n,offset,true,reader.numChannels>1))return false;
     for(int k=0;k<n;k+=hop){
      const int len=juce::jmin(hop,n-k);double energy=0;
      for(int ch=0;ch<chunk.getNumChannels();++ch)for(int j=0;j<len;++j){const float x=chunk.getSample(ch,k+j);if(!std::isfinite(x))return false;energy+=double(x)*x;}
      const bool voiced=std::sqrt(energy/(len*chunk.getNumChannels()))>=threshold;
      if(voiced){if(run<0)run=offset+k;lastVoiced=offset+k+len;}else if(run>=0&&offset+k+len-lastVoiced>(lastVoiced-run>=sr*.100?hop:2*hop)){inspect(run,lastVoiced,leftPitch,rightPitch,previous,end);run=lastVoiced=-1;}
     }
     offset+=n;
    }
    if(run>=0)inspect(run,lastVoiced,leftPitch,rightPitch,previous,end);
   }
   if(i<anchors.size()){previous=juce::int64(std::ceil(anchors[i].end));leftPitch=anchors[i].pitch;}
  }
   return true;
  };
  if(!scanGaps(result.notes,nullptr))return false;
  if(!extra.empty()){
   auto anchors=result.notes;anchors.insert(anchors.end(),extra.begin(),extra.end());
   std::sort(anchors.begin(),anchors.end(),[](const auto& x,const auto& y){return x.start<y.start;});
   const auto frozenRecovered=extra;
   if(!scanGaps(anchors,&frozenRecovered))return false;
  }
  // Additional offline gap experiment: identify stable pitch in remaining
  // uncovered intervals, never move or overwrite original or recovered rows.
  if(result.blocks==1){
   auto anchors=result.notes;anchors.insert(anchors.end(),extra.begin(),extra.end());
   std::sort(anchors.begin(),anchors.end(),[](const auto& a,const auto& b){return a.start<b.start;});
   for(size_t i=1;i<anchors.size()&&result.notes.size()+extra.size()<1024;++i){
    const auto& left=anchors[i-1];const auto& right=anchors[i];
    if(left.clipped||right.clipped||left.pitch<40||left.pitch>=48||right.pitch!=left.pitch)continue;
    const auto lo=juce::int64(std::ceil(left.end)),hi=juce::int64(std::floor(right.start));
    if(hi-lo<sr*.045||hi-lo>sr*.095)continue;
    const int count=int((hi-lo)/dec);if(count<100)continue;
    juce::AudioBuffer<float> data(int(reader.numChannels),count*dec);data.clear();
    if(!reader.read(&data,0,count*dec,lo,true,reader.numChannels>1))continue;
    const int ch=reader.numChannels==2&&data.getRMSLevel(1,0,count*dec)>data.getRMSLevel(0,0,count*dec)?1:0;
    std::vector<float> mono(size_t(count),0.f);bool finite=true;
    for(int k=0;k<count;++k){double p=0;for(int j=0;j<dec;++j){const float x=data.getSample(ch,k*dec+j);if(!std::isfinite(x))finite=false;p+=x;}mono[size_t(k)]=float(p/dec);}
    if(!finite)continue;
    const int width=juce::roundToInt(rate*.036),stride=juce::jmax(1,juce::roundToInt(rate*.004));
    if(width<100||width>count)continue;
    int first=-1,last=-1,level=0,cents=0,hits=0;
    for(int k=0;k+width<=count;k+=stride){
     const std::vector<float> window(mono.begin()+k,mono.begin()+k+width);
     const auto e=atEstimatePitch(window,rate,2,true);
     const bool valid=std::abs(e.cents-left.pitch*100)<=30&&e.confidence>=97&&e.level>=100;
     if(!valid){if(hits>=3)break;first=last=-1;hits=level=0;continue;}
     if(first<0){first=k;cents=e.cents;}
     last=k;++hits;level=juce::jmax(level,e.level);
    }
    if(hits<3)continue;
    const auto a=lo+juce::int64(first)*dec,b=lo+juce::int64(last+width)*dec;
    if(b-a<sr*.044||b>hi||a<lo)continue;
    const int vel=juce::jlimit(1,127,juce::roundToInt(127*std::sqrt(level/1000.0)));
    extra.push_back({double(a),double(b),double(a),double(b),left.pitch,vel,0,0,cents,false,-1,0});
   }
  }
  if(result.notes.size()+extra.size()>1024)return false;
  if(extra.empty()){result.shortRecovered=0;return true;}
  auto combined=result.notes;combined.reserve(result.notes.size()+extra.size());combined.insert(combined.end(),extra.begin(),extra.end());
  std::sort(combined.begin(),combined.end(),[](const auto& a,const auto& b){return a.start<b.start;});
  double end=0;for(const auto& n:combined){if(n.start<end||n.end<=n.start||n.end>total)return false;end=n.end;}
  result.notes=std::move(combined);result.shortRecovered=int(extra.size());return true;
 }
 static at_timeline::Notes atDenseNativeNotes(const ATDenseResult& result){
  at_timeline::Notes nativeNotes;
  for(const auto& n:result.notes)nativeNotes.push_back({std::llround(n.start*256.0),std::llround(n.end*256.0),n.pitch,n.velocity,int(nativeNotes.size()+1),n.clipped,-1,n.contextHint,n.contextScore});
  return nativeNotes;
 }
#endif
#ifdef STYLE_UI_QA
 // QA-only adaptive resolution. Overlapping source regions are analysed through
 // the existing native pruned hybrid; disjoint cores own the exported times.
 // No persistent/UI state migration or production editing changes.
 bool qaExportDenseAcoustic(const juce::File& file,juce::String& report,bool guarded=false,bool fast=false,bool articulationEvidence=false){
  if(!file.hasFileExtension("wav;aif;aiff;flac")||file.getSize()<=0||file.getSize()>64*1024*1024)return false;
  juce::AudioFormatManager fm;fm.registerBasicFormats();
  std::unique_ptr<juce::AudioFormatReader> reader(fm.createReaderFor(file));
  if(!reader||!std::isfinite(reader->sampleRate)||reader->sampleRate<8000||reader->sampleRate>192000||reader->numChannels<1||reader->numChannels>2||reader->lengthInSamples<256||reader->lengthInSamples>reader->sampleRate*30.0)return false;
  const double sr=reader->sampleRate;const auto total=reader->lengthInSamples;
  const auto beginTime=std::chrono::steady_clock::now();const double cpuStart=qaProcessCpuMs();
  ATDenseResult dense;if(!atAnalyseDense(*reader,file.getFileName(),guarded,fast,true,dense))return false;
  const auto& notes=dense.notes;const int blocks=dense.blocks,seams=dense.seams,ambiguous=dense.ambiguous,frames=dense.frames,supported=dense.supported,vetoEnergy=dense.vetoEnergy,vetoContext=dense.vetoContext;const double maxBin=dense.maxBin;
  at_timeline::Timeline timeline;auto nativeNotes=atDenseNativeNotes(dense);
  if(!timeline.reset(total*256,nativeNotes,juce::roundToInt(sr))||!at_timeline::selfTest())return false;
  // Exercise actual imported notes through versioned JSON, edited state and history.
  auto edit=nativeNotes;if(!edit.empty()){edit[0].velocity=edit[0].velocity==127?126:edit[0].velocity+1;edit[0].manualArt=15;if(!timeline.apply(edit))return false;}
  auto state=timeline.save();juce::Array<juce::var> stateWords;for(auto v:state)stateWords.add(juce::var(juce::int64(v)));
  auto encoded=juce::JSON::toString(juce::var(stateWords),true);auto decoded=juce::JSON::parse(encoded);auto* arr=decoded.getArray();if(!arr||size_t(arr->size())!=state.size())return false;
  at_timeline::Timeline::State parsed;for(const auto& v:*arr){if(!v.isInt()&&!v.isInt64())return false;parsed.push_back(juce::int64(v));}
  at_timeline::Timeline restored;if(!restored.restore(parsed)||restored.save()!=state||restored.source()!=nativeNotes||restored.current()!=edit)return false;
  if(!edit.empty()&&(!restored.step(false)||restored.current()!=nativeNotes||!restored.step(true)||restored.current()!=edit))return false;
  bool viewOk=true;for(int z=0;z<=8;++z){auto view=restored.viewport(z,total*128);for(double width:{775.5,1034.0,1292.5})for(auto tick:{view.start,view.start+(view.end-view.start)/2,view.end})viewOk=viewOk&&at_timeline::Timeline::fromPixel(at_timeline::Timeline::toPixel(tick,view,width),view,width)==tick;}if(!viewOk)return false;
  std::vector<at_timeline::Timeline::MidiNote> midi;const bool transferable=restored.quantize(120,4,1,midi);EditNotes bridge;
  if(transferable){for(const auto& n:midi){EditNote item{n.start,n.length,n.pitch,n.velocity,n.art,editorStringForPitch(n.pitch)};if(!validEditNote(item))return false;bridge.push_back(item);}}else if(!midi.empty())return false;
  // Real Song Track and editor roundtrip for every compatible imported file.
  bool transferVerified=false;
  if(transferable){
   const auto previous=trackState();const int previousBar=selectedBar;
   editorDetach();trackClips={};undoTrack.clear();redoTrack.clear();selectedBar=0;
   const double steps=double(restored.length())*120/(double(restored.rate())*256*15);
   TrackClip clip{u("Audio transcrit HD"),steps<=32?2:steps<=64?4:8};clip.tempo=120;clip.customNotes=true;clip.notes=bridge;
   const bool added=putClip(0,clip);const bool loaded=added&&editorLoadSelectedClip();
   // Replacing a clip at its own start is intentionally supported by putClip.
   // Test a genuinely overlapping placement at a different bar instead.
   const auto inserted=trackClips[0];
   const auto historySize=undoTrack.size();
   const bool overlapRejected=added&&!putClip(1,clip);
   transferVerified=loaded&&inserted.notes==bridge&&editorNotes==bridge&&overlapRejected
       &&trackClips[0]==inserted&&clipAt(trackClips,1)==0&&undoTrack.size()==historySize;
   editorDetach();undoArrangement();transferVerified=transferVerified&&clipAt(trackClips,0)<0;
   redoArrangement();transferVerified=transferVerified&&trackClips[0].notes==bridge;
   editorDetach();restoreTrack(previous);undoTrack.clear();redoTrack.clear();selectedBar=previousBar;
   if(!transferVerified)return false;
  }
  juce::Array<juce::var> rows;
  for(const auto& n:notes){auto row=std::make_unique<juce::DynamicObject>();
   row->setProperty("start_ms",1000.0*n.start/sr);row->setProperty("end_ms",1000.0*n.end/sr);row->setProperty("pitch",n.pitch);row->setProperty("velocity",n.velocity);
   row->setProperty("boundary_clipped",n.clipped);
   if(!n.clipped){row->setProperty("hint",n.hint);row->setProperty("score",n.score);row->setProperty("median_cents",n.cents);}
   rows.add(juce::var(row.release()));
  }
  const double cpuEnd=qaProcessCpuMs();
  auto root=std::make_unique<juce::DynamicObject>();root->setProperty("analysis_mode",fast?"adaptive_blocks_fast_qa":guarded?"adaptive_blocks_guarded_qa":"adaptive_blocks_qa");root->setProperty("duration_ms",1000.0*total/sr);root->setProperty("sample_rate",juce::roundToInt(sr));
  juce::Array<juce::var> qaCoreBoundaries;for(auto boundary:dense.qaCoreBoundaries)qaCoreBoundaries.add(juce::var(juce::int64(boundary)));
  root->setProperty("qa_quiet_partition",dense.qaQuietPartition);root->setProperty("qa_core_boundaries_samples",qaCoreBoundaries);
  root->setProperty("blocks",blocks);root->setProperty("frames",frames);root->setProperty("max_bin_ms",maxBin);root->setProperty("seam_merges",seams);root->setProperty("ambiguous_seam_merges",ambiguous);root->setProperty("supported_seam_merges",supported);root->setProperty("seam_energy_vetoes",vetoEnergy);root->setProperty("seam_context_vetoes",vetoContext);
  root->setProperty("analysis_wall_ms",std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-beginTime).count());
  root->setProperty("analysis_process_cpu_ms",cpuStart>=0&&cpuEnd>=cpuStart?juce::var(cpuEnd-cpuStart):juce::var());
  root->setProperty("peak_process_resident_bytes",qaPeakResidentBytes());root->setProperty("notes",rows);
  juce::Array<juce::var> model;for(size_t k=0;k<timeline.source().size();++k){const auto& n=timeline.source()[k];auto row=std::make_unique<juce::DynamicObject>();row->setProperty("start_tick",juce::int64(n.start));row->setProperty("end_tick",juce::int64(n.end));row->setProperty("pitch",n.pitch);row->setProperty("velocity",n.velocity);row->setProperty("origin",n.origin);row->setProperty("ambiguous",n.ambiguous);row->setProperty("manual_art",n.manualArt);row->setProperty("context_hint",n.contextHint);row->setProperty("context_score",n.contextScore);model.add(juce::var(row.release()));}root->setProperty("timeline_ticks_per_sample",256);root->setProperty("timeline_duration_ticks",juce::int64(total*256));root->setProperty("timeline_notes",model);root->setProperty("timeline_self_test",true);root->setProperty("timeline_state_roundtrip",true);root->setProperty("timeline_state_bytes",juce::var(juce::int64(encoded.getNumBytesAsUTF8())));root->setProperty("timeline_viewport_verified",true);root->setProperty("timeline_midi_bridge_eligible",transferable);root->setProperty("timeline_midi_bridge_notes",int(bridge.size()));root->setProperty("timeline_song_editor_verified",transferVerified);
  if(fast){
   // Paired experiment on the same input and base detections. No baseline mutation.
   auto experiment=dense;
   const auto recoveryBegin=std::chrono::steady_clock::now();const double recoveryCpu=qaProcessCpuMs();
   if(!atRecoverDenseShort(*reader,experiment))return false;
   const double recoveryCpuEnd=qaProcessCpuMs();
   at_timeline::Timeline trial;if(!trial.reset(total*256,atDenseNativeNotes(experiment),juce::roundToInt(sr)))return false;
   juce::Array<juce::var> recoveredRows;
   for(const auto& n:experiment.notes){auto row=std::make_unique<juce::DynamicObject>();row->setProperty("start_ms",1000.0*n.start/sr);row->setProperty("end_ms",1000.0*n.end/sr);row->setProperty("pitch",n.pitch);row->setProperty("velocity",n.velocity);recoveredRows.add(juce::var(row.release()));}
   root->setProperty("short_recovery_notes",recoveredRows);
   root->setProperty("short_recovered_count",experiment.shortRecovered);
   root->setProperty("short_recovery_wall_ms",std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-recoveryBegin).count());
   root->setProperty("short_recovery_cpu_ms",recoveryCpu>=0&&recoveryCpuEnd>=recoveryCpu?juce::var(recoveryCpuEnd-recoveryCpu):juce::var());
   root->setProperty("short_recovery_peak_resident_bytes",qaPeakResidentBytes());
   // QA-only paired timing refinement; keep the validated base and recovery immutable.
   auto timing=experiment;
   {
    auto& notes=timing.notes;
    const int blocks=timing.blocks;
  // Timing-only experiment: local silence-to-voice evidence at an existing edge.
  // Never create a note or change its pitch. Preserve separation and minimum length.
  if(blocks>=1){
   const auto hop=juce::int64(juce::jmax(1,juce::roundToInt(sr*.002)));
   const auto radius=juce::int64(juce::roundToInt(sr*.045));
   for(size_t i=0;i<notes.size();++i){
    auto& n=notes[i];if(n.clipped||n.pitch<23||n.end-n.start<sr*.050)continue;
    for(bool onset:{true,false}){
     // Multi-block refinement is onset-only; leave offsets and deep bass unchanged.
     if(blocks>1&&(!onset||n.pitch<40))continue;
     const auto edge=juce::int64(std::llround(onset?n.start:n.end));
     const auto lower=juce::int64(std::ceil(i?notes[i-1].end:0.0));
     const auto upper=juce::int64(std::floor(i+1<notes.size()?notes[i+1].start:double(total)));
     const auto lo=juce::jmax(lower,edge-radius),hi=juce::jmin(upper,edge+radius);
     if(hi-lo<12*hop)continue;
     const int count=int(hi-lo);juce::AudioBuffer<float> data(int(reader->numChannels),count);data.clear();
     if(!reader->read(&data,0,count,lo,true,reader->numChannels>1))continue;
     std::vector<double> power(size_t(count)+1,0.0);bool finite=true;
     for(int k=0;k<count;++k){double v=0;for(int ch=0;ch<data.getNumChannels();++ch){const double x=data.getSample(ch,k);if(!std::isfinite(x))finite=false;v+=x*x;}power[size_t(k)+1]=power[size_t(k)]+v;}
     if(!finite)continue;
     auto rms2=[&](int a,int b){return (power[size_t(b)]-power[size_t(a)])/double(b-a);};
     double best=0;juce::int64 chosen=-1;const int h=int(hop);
     for(int k=6*h;k+6*h<=count;k+=h){
      const double l=rms2(k-6*h,k-2*h),rr=rms2(k+2*h,k+6*h);
      const double voiced=onset?rr:l,silent=onset?l:rr;
      if(voiced<.0004||silent>voiced*.025)continue;
      const double score=voiced/(silent+voiced*.02);
      const auto at=lo+k;if(std::abs(double(at-edge))>sr*.038)continue;
      if(onset?n.end-at<sr*.035:at-n.start<sr*.035)continue;
      if(score>best){best=score;chosen=at;}
     }
     if(blocks>1&&chosen>=0){
      // The flank score saturates on silence; estimate the first local
      // energy rise instead of using the earliest flank-score maximum.
      const int centre=int(chosen-lo),h2=juce::jmax(1,h/2);
      const int a=juce::jmax(h2,centre-5*h),b=juce::jmin(count-3*h2,centre+7*h);
      const int peakA=juce::jmin(count-h,centre+3*h),peakB=juce::jmin(count,centre+6*h);
      if(peakB<=peakA){chosen=-1;}else{
       const double level=rms2(peakA,peakB);
       juce::int64 crossing=-1;
       if(level>.0004)for(int k=a;k<=b;k+=h2){
        if(rms2(k-h2,k)<level*.10&&rms2(k,k+2*h2)>=level*.10&&rms2(k+2*h2,k+3*h2)>=level*.06){crossing=lo+k;break;}
       }
       // Only correct a substantial late onset. Do not disturb near-aligned notes.
       chosen=crossing>=0&&edge-crossing>=sr*.018&&edge-crossing<=sr*.038?crossing:-1;
      }
     }
     if(chosen>=0){if(onset){n.start=n.contextStart=double(chosen);}else{n.end=n.contextEnd=double(chosen);}}
    }
   }
  }
  // Timing-only experiment: distinguish two already detected pitches across
  // a narrow uncovered transition using one-period prediction errors.
  if(blocks==1&&notes.size()>1){
   for(size_t i=1;i<notes.size();++i){
    auto& a=notes[i-1];auto& b=notes[i];
    if(a.clipped||b.clipped||a.pitch<40||b.pitch<40||std::abs(a.pitch-b.pitch)<2||
       std::abs(a.pitch-b.pitch)%12==0||b.start-a.end<sr*.012||b.start-a.end>sr*.080)continue;
    const auto lo=juce::int64(std::ceil(a.end-sr*.025)),hi=juce::int64(std::floor(b.start+sr*.025));
    if(lo<a.start||hi>b.end||lo<0||hi>total)continue;
    const int count=int(hi-lo),step=juce::jmax(1,juce::roundToInt(sr*.002));
    const auto lagFor=[&](int cents){return juce::jmax(1,juce::roundToInt(sr/(440.0*std::pow(2.0,(cents/100.0-69)/12.0))));};
    const int la=lagFor(a.cents),lb=lagFor(b.cents),lag=juce::jmax(la,lb);
    const int width=juce::jmax(lag,juce::roundToInt(sr*.012));
    juce::AudioBuffer<float> data(int(reader->numChannels),count);data.clear();
    if(!reader->read(&data,0,count,lo,true,reader->numChannels>1))continue;
    auto err=[&](int from,int to,int d){
     double e=0,p=0;for(int ch=0;ch<data.getNumChannels();++ch)for(int j=from;j<to;++j){
      const double x=data.getSample(ch,j),y=data.getSample(ch,j-d);
      if(!std::isfinite(x)||!std::isfinite(y))return 2.0;e+=(x-y)*(x-y);p+=x*x+y*y;}
     return p>1e-4?e/p:2.0;
    };
    double best=0;juce::int64 chosen=-1;
    for(int k=lag+width;k+lag+width<=count;k+=step){
     const auto at=lo+k;if(at<a.end||at>b.start)continue;
     const double aa=err(k-width,k,la),ab=err(k-width,k,lb);
     const double ba=err(k+lag,k+lag+width,la),bb=err(k+lag,k+lag+width,lb);
     const double score=juce::jmin(ab-aa,ba-bb);
     if(aa<.16&&bb<.16&&score>.10&&score>best){best=score;chosen=at;}
    }
    if(chosen>=0){a.end=a.contextEnd=double(chosen);b.start=b.contextStart=double(chosen);}
   }
  }
  // Refine an existing same-pitch boundary using a local phase residual.
  // Search only within +/-35 ms of the current event; never add a note.
  if(blocks==1&&notes.size()>1){
   for(size_t i=1;i<notes.size();++i){
    auto& a=notes[i-1];auto& b=notes[i];
    if(a.clipped||b.clipped||a.pitch!=b.pitch||a.pitch<40||b.start-a.end<0||b.start-a.end>sr*.045)continue;
    const auto mid=juce::int64(std::llround((a.end+b.start)*.5));
    const auto lo=juce::int64(std::ceil(juce::jmax(a.start, double(mid)-sr*.060))),hi=juce::int64(std::floor(juce::jmin(b.end,double(mid)+sr*.060)));
    const int count=int(hi-lo),lag=juce::jmax(1,juce::roundToInt(sr/(440.0*std::pow(2.0,(a.cents/100.0-69)/12.0)))),half=juce::jmax(1,lag/2),step=juce::jmax(1,juce::roundToInt(sr*.001));
    if(count<6*lag)continue;
    juce::AudioBuffer<float> data(int(reader->numChannels),count);data.clear();
    if(!reader->read(&data,0,count,lo,true,reader->numChannels>1))continue;
    std::vector<double> err(size_t(count)+1,0.0),power(size_t(count)+1,0.0);bool finite=true;
    for(int k=0;k<count;++k){double e=0,p=0;for(int ch=0;ch<data.getNumChannels();++ch){const double x=data.getSample(ch,k),y=k>=lag?data.getSample(ch,k-lag):x;if(!std::isfinite(x)||!std::isfinite(y))finite=false;e+=(x-y)*(x-y);p+=x*x+y*y;}err[size_t(k)+1]=err[size_t(k)]+e;power[size_t(k)+1]=power[size_t(k)]+p;}
    if(!finite)continue;
    auto ratio=[&](int l,int h){const double p=power[size_t(h)]-power[size_t(l)];return p>1e-6?(err[size_t(h)]-err[size_t(l)])/p:0.;};
    double best=0;juce::int64 chosen=-1;
    for(int k=3*lag;k+2*lag<count;k+=step){
     const auto at=lo+k-half;if(std::abs(double(at-mid))>sr*.035||at-a.start<sr*.035||b.end-at<sr*.035)continue;
     const double center=ratio(k-half,k+half),left=ratio(k-2*lag,k-lag),right=ratio(k+lag,k+2*lag),score=center-juce::jmax(left,right);
     if(center>.20&&score>.16&&score>best){best=score;chosen=at;}
    }
    if(chosen>=0){a.end=a.contextEnd=double(chosen);b.start=b.contextStart=double(chosen);}
   }
  }

  // QA-only residual reattack: only adjust existing notes with positive acoustic evidence.
  for(size_t i=1;i<notes.size();++i){
   auto& a=notes[i-1];auto& b=notes[i];
   const double gap=b.start-a.end;
   if(a.clipped||b.clipped||a.pitch!=b.pitch||a.pitch<28||gap<sr*.018||gap>sr*.105)continue;
   const auto lo=juce::int64(std::ceil(juce::jmax(a.start,a.end-sr*.055))),hi=juce::int64(std::floor(juce::jmin(b.end,b.start+sr*.045)));
   const int count=int(hi-lo),step=juce::jmax(1,juce::roundToInt(sr*.001));
   if(count<=0||lo<0||hi>total)continue;
   juce::AudioBuffer<float> data(int(reader->numChannels),count);data.clear();
   if(!reader->read(&data,0,count,lo,true,reader->numChannels>1))continue;
   const int lag=juce::jmax(1,juce::roundToInt(sr/(440.0*std::pow(2.0,(a.cents/100.0-69)/12.0)))),half=juce::jmax(1,lag/2);
   if(count<6*lag)continue;
   std::vector<double> err(size_t(count)+1,0.0),power(size_t(count)+1,0.0);bool finite=true;
   for(int k=0;k<count;++k){double e=0,p=0;for(int ch=0;ch<data.getNumChannels();++ch){const double x=data.getSample(ch,k),y=k>=lag?data.getSample(ch,k-lag):x;if(!std::isfinite(x)||!std::isfinite(y))finite=false;e+=(x-y)*(x-y);p+=x*x+y*y;}err[size_t(k)+1]=err[size_t(k)]+e;power[size_t(k)+1]=power[size_t(k)]+p;}
   if(!finite)continue;
   auto ratio=[&](int l,int h){const double p=power[size_t(h)]-power[size_t(l)];return p>1e-6?(err[size_t(h)]-err[size_t(l)])/p:0.;};
   auto level=[&](int l,int h){return (power[size_t(h)]-power[size_t(l)])/double(h-l);};
   double best=.18;juce::int64 chosen=-1;
   for(int k=3*lag;k+2*lag<count;k+=step){
    const auto at=lo+k-half;if(at<a.end||at>b.start-sr*.012||at-a.start<sr*.035||b.end-at<sr*.035)continue;
    const double left=ratio(k-2*lag,k-lag),right=ratio(k+lag,k+2*lag),centre=ratio(k-half,k+half);
    if(left>.18||right>.18||centre<.25||juce::jmin(level(k-2*lag,k-lag),level(k+lag,k+2*lag))<.0004)continue;
    const double score=centre-juce::jmax(left,right);if(score>best){best=score;chosen=at;}
   }
   if(chosen>=0){a.end=a.contextEnd=double(chosen);b.start=b.contextStart=double(chosen);}
  }

  // Remaining transition gaps: compare periodic evidence on separate sides
  // of a candidate change point, including octave transitions.
  for(size_t i=1;i<notes.size();++i){
   auto& a=notes[i-1];auto& b=notes[i];const double gap=b.start-a.end;
   if(a.clipped||b.clipped||a.pitch==b.pitch||a.pitch<23||b.pitch<23||gap<sr*.018||gap>sr*.090)continue;
   const auto period=[&](int pitch){return juce::jmax(1,juce::roundToInt(sr/(440.0*std::pow(2.0,(pitch-69)/12.0))));};
   const int la=period(a.pitch),lb=period(b.pitch),lag=juce::jmax(la,lb);
   const int width=juce::jmax(juce::roundToInt(sr*.010),lag),step=juce::jmax(1,juce::roundToInt(sr*.001));
   const auto lo=juce::int64(std::ceil(juce::jmax(a.start,a.end-double(2*lag+width)))),hi=juce::int64(std::floor(juce::jmin(b.end,b.start+double(2*lag+width))));
   const int count=int(hi-lo);if(count<2*(lag+width)||lo<0||hi>total)continue;
   juce::AudioBuffer<float> data(int(reader->numChannels),count);data.clear();
   if(!reader->read(&data,0,count,lo,true,reader->numChannels>1))continue;
   auto error=[&](int from,int to,int d){
    double e=0,p=0;for(int ch=0;ch<data.getNumChannels();++ch)for(int k=from;k<to;++k){const double x=data.getSample(ch,k),y=data.getSample(ch,k-d);if(!std::isfinite(x)||!std::isfinite(y))return 2.;e+=(x-y)*(x-y);p+=x*x+y*y;}
    return p>1e-4?e/p:2.;
   };
   double best=1e9;juce::int64 chosen=-1;
   for(int k=lag+width;k+lag+width<=count;k+=step){
    const auto at=lo+k;if(at<a.end||at>b.start-sr*.012||at-a.start<sr*.035||b.end-at<sr*.035)continue;
    const double aa=error(k-width,k,la),ab=error(k-width,k,lb),ba=error(k+lag,k+lag+width,la),bb=error(k+lag,k+lag+width,lb);
    if(aa>.18||bb>.18)continue;
    const bool octave=std::abs(a.pitch-b.pitch)%12==0;
    if(octave?(a.pitch<b.pitch?ab-aa<.22:ba-bb<.22):(ab-aa<.12||ba-bb<.12))continue;
    // Favor the point where both same-pitch residuals remain low.
    const double score=aa+bb+.002*std::abs(double(at-(a.end+b.start)*.5))*1000./sr;
    if(score<best){best=score;chosen=at;}
   }
   if(chosen>=0){
    // Leave the preceding note's offset intact if acoustic silence separates it.
    const int k=int(chosen-lo),h=juce::jmax(1,juce::roundToInt(sr*.003));
    double energy=0;for(int ch=0;ch<data.getNumChannels();++ch)for(int j=k-h;j<k+h;++j){const double x=data.getSample(ch,j);energy+=x*x;}
    if(energy/(2*h*data.getNumChannels())>.0004){a.end=a.contextEnd=double(chosen);b.start=b.contextStart=double(chosen);}
   }
  }
  // Very low isolated notes: estimate an actual sustained energy onset
  // in the uncovered region; short phase valleys are not silence.
  for(size_t i=0;i<notes.size();++i){
   auto& n=notes[i];if(n.clipped||n.pitch<23||n.pitch>=40||n.end-n.start<sr*.030)continue;
   const auto edge=juce::int64(std::llround(n.start)),lower=juce::int64(std::ceil(i?notes[i-1].end:0.));
   const auto lo=juce::jmax(lower,edge-juce::int64(std::llround(sr*.060))),hi=juce::int64(std::floor(juce::jmin(n.end,n.start+sr*.030)));
   const int count=int(hi-lo),h=juce::jmax(1,juce::roundToInt(sr*.002)),step=juce::jmax(1,h/2);
   if(count<16*h||lo<0||hi>total)continue;
   juce::AudioBuffer<float> data(int(reader->numChannels),count);data.clear();
   if(!reader->read(&data,0,count,lo,true,reader->numChannels>1))continue;
   std::vector<double> power(size_t(count)+1,0.0);bool finite=true;
   for(int k=0;k<count;++k){double e=0;for(int ch=0;ch<data.getNumChannels();++ch){const double x=data.getSample(ch,k);if(!std::isfinite(x))finite=false;e+=x*x;}power[size_t(k)+1]=power[size_t(k)]+e;}
   if(!finite)continue;
   auto rms=[&](int l,int h){return (power[size_t(h)]-power[size_t(l)])/double(h-l);};
   const double level=rms(count-8*h,count);if(level<.0004)continue;
   juce::int64 chosen=-1;
   for(int k=6*h;k+8*h<=count;k+=step){
    const auto at=lo+k;if(edge-at<sr*.018||edge-at>sr*.050)continue;
    if(rms(k-6*h,k)<level*.035&&rms(k,k+2*h)>level*.08&&rms(k,k+8*h)>level*.20){chosen=at;break;}
   }
   if(chosen>=0)n.start=n.contextStart=double(chosen);
  }

  // QA: refine early onsets only when a sustained silent interval precedes an energy rise.
  for(size_t i=0;i<notes.size();++i){
   auto& n=notes[i];if(n.clipped||n.pitch<40||n.end-n.start<sr*.050)continue;
   const auto edge=juce::int64(std::llround(n.start)),lower=juce::int64(std::ceil(i?notes[i-1].end:0.));
   const auto lo=juce::jmax(lower,edge-juce::int64(std::llround(sr*.024))),hi=juce::int64(std::floor(juce::jmin(n.end,n.start+sr*.045)));
   const int count=int(hi-lo),h=juce::jmax(1,juce::roundToInt(sr*.002)),step=juce::jmax(1,juce::roundToInt(sr*.0005));
   if(count<18*h||lo<0||hi>total)continue;
   juce::AudioBuffer<float> data(int(reader->numChannels),count);data.clear();
   if(!reader->read(&data,0,count,lo,true,reader->numChannels>1))continue;
   std::vector<double> power(size_t(count)+1,0.0);bool finite=true;
   for(int k=0;k<count;++k){double e=0;for(int ch=0;ch<data.getNumChannels();++ch){const double v=data.getSample(ch,k);if(!std::isfinite(v))finite=false;e+=v*v;}power[size_t(k)+1]=power[size_t(k)]+e;}
   if(!finite)continue;
   auto rms=[&](int a,int b){return (power[size_t(b)]-power[size_t(a)])/double(b-a);};
   const double level=rms(count-8*h,count);if(level<.0004)continue;
   for(int k=6*h;k+8*h<=count;k+=step){
    const auto at=lo+k;if(at-edge<sr*.006||at-edge>sr*.018||n.end-at<sr*.035)continue;
    if(rms(k-6*h,k)<level*.035&&rms(k,k+2*h)>level*.08&&rms(k,k+8*h)>level*.20){
     n.start=n.contextStart=double(at);break;
    }
   }
  }
  // QA: separate a genuine intervening rest from a merged same-pitch boundary.
  for(size_t i=1;i<notes.size();++i){
   auto& a=notes[i-1];auto& b=notes[i];
   if(a.clipped||b.clipped||a.pitch!=b.pitch||a.pitch<40||b.start-a.end<0||b.start-a.end>sr*.012)continue;
   const auto lo=juce::int64(std::ceil(juce::jmax(a.start,a.end-sr*.055))),hi=juce::int64(std::floor(juce::jmin(b.end,b.start+sr*.025)));
   const int count=int(hi-lo),h=juce::jmax(1,juce::roundToInt(sr*.002)),step=juce::jmax(1,h/2);
   if(count<20*h||lo<0||hi>total)continue;
   juce::AudioBuffer<float> data(int(reader->numChannels),count);data.clear();
   if(!reader->read(&data,0,count,lo,true,reader->numChannels>1))continue;
   std::vector<double> power(size_t(count)+1,0.0);bool finite=true;
   for(int k=0;k<count;++k){double e=0;for(int ch=0;ch<data.getNumChannels();++ch){const double v=data.getSample(ch,k);if(!std::isfinite(v))finite=false;e+=v*v;}power[size_t(k)+1]=power[size_t(k)]+e;}
   if(!finite)continue;
   auto rms=[&](int l,int r){return (power[size_t(r)]-power[size_t(l)])/double(r-l);};
   const double level=juce::jmin(rms(0,5*h),rms(count-5*h,count));if(level<.0004)continue;
   int first=-1,last=-1,bestFirst=-1,bestLast=-1;
   for(int k=3*h;k+3*h<=count;k+=step){
    if(rms(k-h,k+h)<level*.015){if(first<0)first=k;last=k;if(bestFirst<0||last-first>bestLast-bestFirst){bestFirst=first;bestLast=last;}}
    else{first=last=-1;}
   }
   if(bestFirst<0||bestLast-bestFirst<sr*.014)continue;
   const double off=double(lo+bestFirst-h);
   if(a.end-off>=sr*.012&&a.end-off<=sr*.045&&off-a.start>=sr*.035&&lo+bestLast<=b.start+sr*.006){
    a.end=a.contextEnd=off;
   }
  }

  // QA: recover a delayed ascending onset from forward periodic evidence.
  // Leave the previous offset unchanged: only search the already uncovered interval.
  for(size_t i=1;i<notes.size();++i){
   auto& a=notes[i-1];auto& b=notes[i];const double gap=b.start-a.end;
   if(a.clipped||b.clipped||a.pitch<28||b.pitch<a.pitch+2||std::abs(a.pitch-b.pitch)%12==0||gap<sr*.020||gap>sr*.060)continue;
   const auto period=[&](int cents){return juce::jmax(1,juce::roundToInt(sr/(440.0*std::pow(2.0,(cents/100.0-69)/12.0))));};
   const int la=period(a.cents),lb=period(b.cents),lag=juce::jmax(la,lb);
   const int width=juce::jmax(lb,juce::roundToInt(sr*.008)),step=juce::jmax(1,juce::roundToInt(sr*.0005));
   const auto lo=juce::int64(std::ceil(a.end)),hi=juce::int64(std::floor(juce::jmin(b.end,b.start+sr*.045)));
   const int count=int(hi-lo);if(count<lag+2*width||lo<0||hi>total)continue;
   juce::AudioBuffer<float> data(int(reader->numChannels),count);data.clear();
   if(!reader->read(&data,0,count,lo,true,reader->numChannels>1))continue;
   auto residual=[&](int from,int to,int d){
    double e=0,p=0;for(int ch=0;ch<data.getNumChannels();++ch)for(int k=from;k<to;++k){const double u=data.getSample(ch,k),v=data.getSample(ch,k+d);if(!std::isfinite(u)||!std::isfinite(v))return 2.;e+=(u-v)*(u-v);p+=u*u+v*v;}return p>1e-4?e/p:2.;
   };
   for(int k=0;k+lag+2*width<=count;k+=step){
    const auto at=lo+k;if(b.start-at<sr*.018||b.end-at<sr*.035)continue;
    const double b1=residual(k,k+width,lb),b2=residual(k+width,k+2*width,lb),a1=residual(k,k+width,la);
    if(b1<.14&&b2<.14&&a1-b1>.16){b.start=b.contextStart=double(at);break;}
   }
  }

   }
   at_timeline::Timeline timingTrial;
   if(!timingTrial.reset(total*256,atDenseNativeNotes(timing),juce::roundToInt(sr)))return false;
   juce::Array<juce::var> timingRows;
   for(const auto& n:timing.notes){auto row=std::make_unique<juce::DynamicObject>();row->setProperty("start_ms",1000.0*n.start/sr);row->setProperty("end_ms",1000.0*n.end/sr);row->setProperty("pitch",n.pitch);row->setProperty("velocity",n.velocity);timingRows.add(juce::var(row.release()));}
   root->setProperty("timing_experiment_notes",timingRows);
   // G3.2 explicit test-only route. Read the original mono PCM only after
   // timing refinement, never modify the notes or trigger a manual articulation.
   if(articulationEvidence){
    juce::Array<juce::var> evidenceRows,slideRows,legatoRows,reattackRows,unpitchedRows,fusionRows;
    bool fusionIncomplete=false;
    bool slideTruncated=false,legatoTruncated=false,reattackTruncated=false,unpitchedTruncated=false;
    int reattackRegions=0,reattackUnavailable=0,unpitchedGaps=0,unpitchedUnavailable=0;
    juce::String evidenceStatus;
    if(reader->numChannels!=1)evidenceStatus="unsupported_channels";
    else if(sr<44100||sr!=double(timingTrial.rate()))evidenceStatus="unsupported_rate";
    else{
     const auto stable=timingTrial.save();
     juce::AudioBuffer<float> pcm(1,int(total));pcm.clear();
     if(!reader->read(&pcm,0,int(total),0,true,false))return false;
     // This table lives only for this individual QA export; it is never cached
     // or persisted between imports. Thus its local session ID cannot collide.
     constexpr std::uint64_t analysisSession=1;
     const auto evidence=at_evidence::OriginEvidence::analyse(timingTrial,analysisSession,pcm.getReadPointer(0),std::size_t(total),timingTrial.rate());
     if(!evidence||evidence->size()!=timingTrial.source().size()||timingTrial.save()!=stable)return false;
     for(const auto& n:timingTrial.source()){
      const auto* entry=evidence->original(timingTrial,analysisSession,n.origin);
      if(!entry||entry->source!=n)return false;
      const auto& v=entry->vibrato;
      using at_evidence::Reason;using at_evidence::Kind;
      const char* reason=entry->reason==Reason::analysed?"analysed":entry->reason==Reason::ambiguousBoundary?"ambiguous_boundary":entry->reason==Reason::unsupportedPitch?"unsupported_pitch":"short_region";
      const char* kind=v.kind==Kind::vibrato?"vibrato":v.kind==Kind::noVibratoEvidence?"no_vibrato_evidence":"unavailable";
      auto row=std::make_unique<juce::DynamicObject>();
      row->setProperty("origin",n.origin);row->setProperty("start_tick",juce::int64(n.start));row->setProperty("end_tick",juce::int64(n.end));
      row->setProperty("pitch",n.pitch);row->setProperty("velocity",n.velocity);row->setProperty("ambiguous",n.ambiguous);row->setProperty("manual_art",n.manualArt);
      row->setProperty("reason",juce::String(reason));row->setProperty("kind",juce::String(kind));row->setProperty("rate_hz",v.rateHz);
      row->setProperty("excursion_cents",v.excursionCents);row->setProperty("coverage",v.coverage);row->setProperty("frames",v.frames);
      evidenceRows.add(juce::var(row.release()));
     }
     // G3.3: scan immutable source note groups without rewriting any note.
     const auto slides=at_evidence::scanSourceSlides(timingTrial,pcm.getReadPointer(0),std::size_t(total),timingTrial.rate());
     if(!slides||timingTrial.save()!=stable)return false;
     slideTruncated=slides->truncated;
     for(const auto& item:slides->candidates){
      const auto& v=item.evidence;using at_evidence::SlideKind;
      const char* kind=v.kind==SlideKind::ascending?"ascending":v.kind==SlideKind::descending?"descending":v.kind==SlideKind::noSlideEvidence?"no_slide_evidence":"unavailable";
      auto row=std::make_unique<juce::DynamicObject>();
      row->setProperty("first_origin",item.firstOrigin);row->setProperty("last_origin",item.lastOrigin);
      row->setProperty("from_pitch",item.fromPitch);row->setProperty("to_pitch",item.toPitch);
      row->setProperty("start_tick",juce::int64(item.startTick));row->setProperty("end_tick",juce::int64(item.endTick));
      row->setProperty("kind",juce::String(kind));row->setProperty("excursion_cents",v.excursionCents);
      row->setProperty("transition_ms",v.transitionMs);row->setProperty("coverage",v.coverage);row->setProperty("frames",v.frames);
      slideRows.add(juce::var(row.release()));
     }
     // G3.4: conservative low-attack pitch links between original notes.
     // Known continuous slide groups veto a conflicting pair-level hypothesis.
     const auto legato=at_evidence::scanSourceLegato(timingTrial,pcm.getReadPointer(0),std::size_t(total),timingTrial.rate(),&*slides);
     if(!legato||timingTrial.save()!=stable)return false;
     legatoTruncated=legato->truncated;
     for(const auto& item:legato->candidates){
      const auto& v=item.evidence;using at_evidence::LegatoKind;using at_evidence::LegatoReason;
      const char* kind=v.kind==LegatoKind::ascendingLink?"ascending_link":v.kind==LegatoKind::descendingLink?"descending_link":v.kind==LegatoKind::noLinkEvidence?"no_link_evidence":"unavailable";
      const char* reason="insufficient_evidence";
      switch(v.reason){
       case LegatoReason::insufficientEvidence:break;
       case LegatoReason::smoothGlide:reason="smooth_glide";break;
       case LegatoReason::separated:reason="separated";break;
       case LegatoReason::newAttack:reason="new_attack";break;
       case LegatoReason::unstablePitch:reason="unstable_pitch";break;
       case LegatoReason::linked:reason="linked";break;
       case LegatoReason::slideOverlap:reason="slide_overlap";break;
      }
      auto row=std::make_unique<juce::DynamicObject>();
      row->setProperty("first_origin",item.firstOrigin);row->setProperty("last_origin",item.lastOrigin);
      row->setProperty("from_pitch",item.fromPitch);row->setProperty("to_pitch",item.toPitch);
      row->setProperty("start_tick",juce::int64(item.startTick));row->setProperty("end_tick",juce::int64(item.endTick));
      row->setProperty("boundary_tick",juce::int64(item.boundaryTick));row->setProperty("kind",juce::String(kind));row->setProperty("reason",juce::String(reason));
      row->setProperty("transition_ms",v.transitionMs);row->setProperty("coverage",v.coverage);row->setProperty("frames",v.frames);
      row->setProperty("attack_ratio",v.attackRatio);row->setProperty("energy_ratio",v.energyRatio);
      legatoRows.add(juce::var(row.release()));
     }
     if(timingTrial.save()!=stable)return false;
     // G3.5: renewed excitation at a constant pitch, including interior
     // events not segmented into distinct notes. This export cannot edit timing.
     const auto reattacks=at_evidence::scanSourceReattacks(timingTrial,pcm.getReadPointer(0),std::size_t(total),timingTrial.rate());
     if(!reattacks||timingTrial.save()!=stable)return false;
     reattackTruncated=reattacks->truncated;reattackRegions=reattacks->scannedRegions;
     reattackUnavailable=reattacks->unavailableRegions;
     for(const auto& item:reattacks->candidates){
      const auto& v=item.evidence;auto row=std::make_unique<juce::DynamicObject>();
      row->setProperty("first_origin",item.firstOrigin);row->setProperty("last_origin",item.lastOrigin);
      row->setProperty("pitch",item.pitch);
      row->setProperty("start_tick",juce::int64(item.startTick));row->setProperty("end_tick",juce::int64(item.endTick));
      row->setProperty("event_tick",juce::int64(item.eventTick));
      row->setProperty("kind",juce::String("renewed_attack"));
      row->setProperty("scope",juce::String(item.firstOrigin==item.lastOrigin?"interior":"boundary"));
      row->setProperty("energy_ratio",v.energyRatio);row->setProperty("period_contrast",v.periodContrast);
      row->setProperty("roughness_ratio",v.roughnessRatio);row->setProperty("pre_residual",v.preResidual);
      row->setProperty("post_residual",v.postResidual);
      reattackRows.add(juce::var(row.release()));
     }
     if(timingTrial.save()!=stable)return false;
     // G3.6: isolated non-tonal transients in source gaps. Never assign
     // pitch, alter note segmentation or write a MIDI articulation.
     const auto unpitched=at_evidence::scanSourceUnpitched(timingTrial,pcm.getReadPointer(0),std::size_t(total),timingTrial.rate());
     if(!unpitched||timingTrial.save()!=stable)return false;
     unpitchedTruncated=unpitched->truncated;unpitchedGaps=unpitched->scannedGaps;
     unpitchedUnavailable=unpitched->unavailableGaps;
     for(const auto& item:unpitched->candidates){
      using at_evidence::UnpitchedKind;
      const char* kind=item.kind==UnpitchedKind::ghostLike?"ghost_like":item.kind==UnpitchedKind::deadLike?"dead_like":"percussive_candidate";
      auto row=std::make_unique<juce::DynamicObject>();
      row->setProperty("previous_origin",item.previousOrigin);row->setProperty("next_origin",item.nextOrigin);
      row->setProperty("start_tick",juce::int64(item.startTick));row->setProperty("peak_tick",juce::int64(item.peakTick));
      row->setProperty("end_tick",juce::int64(item.endTick));row->setProperty("kind",juce::String(kind));
      row->setProperty("peak_rms",item.peakRms);row->setProperty("noise_rms",item.noiseRms);
      row->setProperty("roughness",item.roughness);row->setProperty("periodicity",item.periodicity);
      row->setProperty("decay_ratio",item.decayRatio);row->setProperty("reference_rms",item.referenceRms);
      unpitchedRows.add(juce::var(row.release()));
     }
     if(timingTrial.save()!=stable)return false;
     // G3.7: arbitrate positive evidence without re-running detectors or
     // touching source notes, manual marks, timings or the MIDI bridge.
     const auto fusion=at_evidence::fuseSourceArticulations(timingTrial,analysisSession,*evidence,*slides,*legato,*reattacks,*unpitched);
     if(!fusion||timingTrial.save()!=stable)return false;
     fusionIncomplete=fusion->incomplete;
     for(const auto& item:fusion->items){
      using at_evidence::FusionKind;using at_evidence::FusionDetector;using at_evidence::FusionReason;
      const char* kind="vibrato";switch(item.kind){
       case FusionKind::vibrato:break;
       case FusionKind::slideUp:kind="slide_up";break;case FusionKind::slideDown:kind="slide_down";break;
       case FusionKind::linkUp:kind="link_up";break;case FusionKind::linkDown:kind="link_down";break;
       case FusionKind::reattack:kind="reattack";break;case FusionKind::ghostLike:kind="ghost_like";break;
       case FusionKind::deadLike:kind="dead_like";break;case FusionKind::percussive:kind="percussive_candidate";break;
      }
      const char* detector="vibrato";switch(item.detector){
       case FusionDetector::vibrato:break;case FusionDetector::slide:detector="slide";break;
       case FusionDetector::legato:detector="legato";break;case FusionDetector::reattack:detector="reattack";break;
       case FusionDetector::unpitched:detector="unpitched";break;
      }
      const char* reason="retained";switch(item.reason){
       case FusionReason::retained:break;case FusionReason::incompleteInput:reason="incomplete_input";break;
       case FusionReason::slideConflict:reason="slide_conflict";break;case FusionReason::reattackConflict:reason="reattack_conflict";break;
       case FusionReason::linkConflict:reason="link_conflict";break;case FusionReason::duplicate:reason="duplicate";break;
      }
      auto row=std::make_unique<juce::DynamicObject>();
      row->setProperty("kind",juce::String(kind));row->setProperty("detector",juce::String(detector));
      row->setProperty("source_index",int(item.sourceIndex));row->setProperty("first_origin",item.firstOrigin);row->setProperty("last_origin",item.lastOrigin);
      row->setProperty("start_tick",juce::int64(item.startTick));row->setProperty("end_tick",juce::int64(item.endTick));row->setProperty("event_tick",juce::int64(item.eventTick));
      row->setProperty("strength",item.strength);row->setProperty("reason",juce::String(reason));row->setProperty("retained",item.reason==FusionReason::retained);
      fusionRows.add(juce::var(row.release()));
     }
     if(timingTrial.save()!=stable)return false;
     evidenceStatus="mono_offline";
    }
    root->setProperty("articulation_evidence_status",evidenceStatus);
    root->setProperty("articulation_evidence",evidenceRows);
    root->setProperty("slide_evidence_status",evidenceStatus);
    root->setProperty("slide_evidence_truncated",slideTruncated);
    root->setProperty("slide_evidence",slideRows);
    root->setProperty("legato_evidence_status",evidenceStatus);
    root->setProperty("legato_evidence_truncated",legatoTruncated);
    root->setProperty("legato_evidence",legatoRows);
    root->setProperty("reattack_evidence_status",evidenceStatus);
    root->setProperty("reattack_evidence_truncated",reattackTruncated);
    root->setProperty("reattack_evidence_scanned_regions",reattackRegions);
    root->setProperty("reattack_evidence_unavailable_regions",reattackUnavailable);
    root->setProperty("reattack_evidence",reattackRows);
    root->setProperty("unpitched_evidence_status",evidenceStatus);
    root->setProperty("unpitched_evidence_truncated",unpitchedTruncated);
    root->setProperty("unpitched_evidence_scanned_gaps",unpitchedGaps);
    root->setProperty("unpitched_evidence_unavailable_gaps",unpitchedUnavailable);
    root->setProperty("unpitched_evidence",unpitchedRows);
    root->setProperty("fusion_evidence_status",evidenceStatus);
    root->setProperty("fusion_evidence_incomplete",fusionIncomplete);
    root->setProperty("fusion_evidence_strength_calibrated",false);
    root->setProperty("fusion_evidence",fusionRows);
   }

  }
  report=juce::JSON::toString(juce::var(root.release()),true);atReset();return true;
 }
 bool qaExportAcoustic(const juce::File& file,juce::String& report,int windowMs){
  if(windowMs==6||windowMs==7||windowMs==8||windowMs==9)return qaExportDenseAcoustic(file,report,windowMs>=7,windowMs>=8,windowMs==9);
  const bool defaultImport=windowMs==-1;if(defaultImport)windowMs=atDefaultImportMode;
  if(windowMs!=120&&windowMs!=100&&windowMs!=0&&windowMs!=1&&windowMs!=2&&windowMs!=3&&windowMs!=4&&windowMs!=5)return false;
  atQAShortFrames=atQAShortEvaluated=atQARescuedFrames=atQARecoveryTried=atQARecoveryAccepted=0;atQARecovered.fill(false);atReset();const auto timeStart=std::chrono::steady_clock::now();const double cpuStart=qaProcessCpuMs();if(!(defaultImport?atImport(file):atImport(file,windowMs)))return false;
  auto root=std::make_unique<juce::DynamicObject>();root->setProperty("duration_ms",atDuration);root->setProperty("bin_ms",atDuration/256.0);root->setProperty("pitch_window_ms",windowMs);root->setProperty("analysis_mode",windowMs==0?"adaptive_120_80_qa":windowMs==1?"adaptive_100_80_qa":windowMs==2?"adaptive_100_80_pruned_qa":windowMs==3?"adaptive_100_80_recovery_qa":windowMs==4?"adaptive_100_80_recovery50_qa":windowMs==5?"adaptive_100_80_recovery40_qa":"fixed");root->setProperty("short_frames_selected",atQAShortFrames);root->setProperty("short_frames_evaluated",atQAShortEvaluated);root->setProperty("rescued_frames",atQARescuedFrames);root->setProperty("recovery_tried_frames",atQARecoveryTried);root->setProperty("recovery_accepted_frames",atQARecoveryAccepted);juce::Array<juce::var> bins;for(int j=0;j<256;++j){juce::Array<juce::var> bin;bin.add(atPitch[size_t(j)]);bin.add(atConfidence[size_t(j)]);bin.add(atPitchLevel[size_t(j)]);bins.add(juce::var(bin));}root->setProperty("pitch_bins",bins);root->setProperty("sample_rate",atRate);
  juce::Array<juce::var> rows,events;
  for(const auto& n:atDetectedNotes()){
   auto row=std::make_unique<juce::DynamicObject>();row->setProperty("start_ms",n.start*atDuration/256.0);row->setProperty("end_ms",n.end*atDuration/256.0);row->setProperty("pitch",n.pitch);row->setProperty("velocity",atNoteVelocity(n));
   std::vector<int> cents;for(int i=n.start;i<n.end;++i)if(atPitchVisible(i))cents.push_back(atPitch[size_t(i)]);std::sort(cents.begin(),cents.end());if(!cents.empty())row->setProperty("median_cents",cents[cents.size()/2]);
   auto hint=atArticulation(n);row->setProperty("hint",int(hint.kind));row->setProperty("score",hint.score);rows.add(juce::var(row.release()));
  }
  for(const auto& event:atUnpitchedEvents()){auto row=std::make_unique<juce::DynamicObject>();row->setProperty("start_ms",event.start*atDuration/256.0);row->setProperty("end_ms",event.end*atDuration/256.0);row->setProperty("score",event.score);events.add(juce::var(row.release()));}
  const double cpuEnd=qaProcessCpuMs();const double elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-timeStart).count();root->setProperty("analysis_wall_ms",elapsed);root->setProperty("peak_process_resident_bytes",qaPeakResidentBytes());if(cpuStart>=0&&cpuEnd>=cpuStart)root->setProperty("analysis_process_cpu_ms",cpuEnd-cpuStart);else root->setProperty("analysis_process_cpu_ms",juce::var());root->setProperty("notes",rows);root->setProperty("unpitched_candidates",events);report=juce::JSON::toString(juce::var(root.release()),true);atReset();return true;
 }
 void qaBassAudition(){chooseNote(28);}
 bool qaLocalAudioClick(int action){
  stopLocal();closePresets();collapsed=false;allArts=false;mode=0;
  if(action==0||action==1||action==2||action==8)setTab(action==1?6:0);
  if(action==3||action==11){setTab(1);resetGrooveFilters();selectGroove(action==3?0:grooveCount-1);}
  if(action==4||action==7)setTab(2);
  if(action==5)setTab(3);
  if(action==6){setTab(4);atReset();}
  if(action==8)openPresets();if(action==9)setTab(7);if(action==10)setTab(8);
  if(!createComponentSnapshot(getLocalBounds(),true,1.f).isValid())return false;
  juce::Point<float> pt;
  if(action==0){int index=0,white=0;for(int n=12;n<=72;++n){const int k=n%12;if(k==1||k==3||k==6||k==8||k==10)continue;if(n==28)index=white;++white;}pt={34.f+1116.f*(index+.5f)/white,670.f};}
  else if(action==1)pt={1290,535};
  else if(action==2||action==4)pt={807,911};
  else if(action==3||action==11)pt={1474,261};
  else if(action==5)pt={1299,210};
  else if(action==6)pt={974,265};
  else if(action==7)pt={75,368};
  else if(action==8)pt={1205,547};else if(action==9)pt={710,299};else if(action==10)pt={316,502};
  else return false;
  dispatchClick(pt);publishUi();return true;
 }
 bool qaSongArtClick(int id){
  setTab(0);allArts=false;
  if(!createComponentSnapshot(getLocalBounds(),true,1.f).isValid())return false;
  if(id<6)dispatchClick({1239.f+(id%3)*103.f,271.f+(id/3)*36.f});
  else {dispatchClick({1340,345});if(!createComponentSnapshot(getLocalBounds(),true,1.f).isValid())return false;dispatchClick({1270.f+(id%2)*151.f,241.f+(id/2)*39.f});}
  publishUi();return songUsesActiveArt&&art==id;
 }
 bool qaSongArtSetup(int mode,int id){
  stopLocal();closePresets();setTab(0);allArts=false;collapsed=false;loop=false;bpm=120;beatsPerBar=4;art=0;songUsesActiveArt=false;trackClips={};
  int a=id==14?60:id==3?40:28,b=id==14?62:id==3?43:33;
  TrackClip c{"QA song articulation",2};c.customNotes=true;
  const int first=mode==0||mode==3?id:0,second=mode==0||mode==3||mode==4?id:0;
  c.notes={{0,2,a,100,first,editorStringForPitch(a)},{4,2,b,90,second,editorStringForPitch(b)}};if(!putClip(0,c))return false;
  if(mode==1&&!qaSongArtClick(id))return false;
  if(mode==2&&!qaSongArtClick(0))return false;
  if(mode==3){if(!qaSongArtClick(id==0?1:0))return false;if(!createComponentSnapshot(getLocalBounds(),true,1.f).isValid())return false;dispatchClick({1070,911});if(songUsesActiveArt)return false;}
  if(!createComponentSnapshot(getLocalBounds(),true,1.f).isValid())return false;
  dispatchClick({807,911});publishUi();return play;
 }
 void qaLocalAudioStop(){stopLocal();uiStore.stopAudition();publishUi();}

 bool qaBassTone(int id){
  if(id<0||id>4)return false;
  setTab(6);if(!createComponentSnapshot(getLocalBounds(),true,1.f).isValid())return false;
  dispatchClick({340.f+235.f*id,219});publishUi();
  const bool selected=toneSettings.pack()==ToneSettings::preset(id).pack();
  setTab(5);const bool mixer=createComponentSnapshot(getLocalBounds(),true,1.f).isValid();
  return selected&&mixer;
 }
 bool qaBassMix(int id,int mute=-1){
  if(id<0||id>4)return false;
  setTab(5);if(!createComponentSnapshot(getLocalBounds(),true,1.f).isValid())return false;
  dispatchClick({340.f+235.f*id,219});publishUi();
  if(mixerSettings.pack()!=MixerSettings::preset(id).pack()||toneSettings.pack()!=ToneSettings::preset(id).pack())return false;
  if(mute>=0&&mute<3){if(!createComponentSnapshot(getLocalBounds(),true,1.f).isValid())return false;
   dispatchClick({85.f+366.f*mute,580});publishUi();return mixerSettings.mute==(1u<<mute);}
  return true;
 }
 void qaBassArtSelect(int id){art=juce::jlimit(0,21,id);publishUi();}
 void qaBassArtPreview(int id){uiStore.audition(id==14?60:id==3?40:28,100,id);}
 bool qaBassArtClip(int id){
  editorLiveDisarm();editorDetach();editorNotes={{0,4,id==14?60:id==3?40:28,100,id,0}};editorCapacity=64;editorMeter=0;
  editorAutomationClear();editorProfile={};editorExportHumanize=false;art=0;publishUi();
  const bool armed=editorLiveArm();publishUi();return armed;
 }
 bool qaArmLiveMidi(){
  qaState(8);editorDetach();editorNotes=demoEditorNotes();editorCapacity=64;editorMeter=0;editorAutomationClear();editorExportHumanize=false;
  editorAutomationView=false;editorAutomationLane=liberty::piano::bend;editorAutomationSet(0,8192);editorAutomationSet(20,12288);
  if(!createComponentSnapshot(getLocalBounds(),true,1.0f).isValid())return false;
  dispatchClick({1210,165});publishUi();return editorLiveArmed;
 }
 void qaDisarmLiveMidi(){editorLiveDisarm();publishUi();}
 bool qaProfileState(){
  qaState(8);editorDetach();editorNotes=demoEditorNotes();editorCapacity=64;editorMeter=0;editorAutomationClear();editorProfile={};editorProfileView=false;editorAutomationView=false;
  editorAutomationLane=liberty::piano::bend;editorAutomationSet(0,8192);editorAutomationSet(20,12288);
  editorExportHumanize=true;editorProfile.normal=24;editorProfile.switches[5]=25;
  if(!createComponentSnapshot(getLocalBounds(),true,1.0f).isValid())return false;
  dispatchClick({840,165});if(!editorProfileView||!createComponentSnapshot(getLocalBounds(),true,1.0f).isValid())return false;
  dispatchClick({165,322});publishUi();
  return editorProfile.enabled&&editorProfile.switches[5]==25&&!editorAutomation.empty();
 }
 liberty::piano::Result qaProfileMidi()const{return editorRenderMidi();}
 bool qaProfileIsArmed()const{return editorLiveArmed;}
 bool qaProfileArm(){return editorLiveArm();}

 bool qaInteractions(juce::String& report){
  report="width,test,result\n";int failures=0,checks=0;
  auto record=[&](int w,const juce::String& name,bool ok){++checks;if(!ok)++failures;report<<w<<","<<name<<","<<(ok?"PASS":"FAIL")<<"\n";};
  auto paintNow=[&]{return createComponentSnapshot(getLocalBounds(),true,1.0f).isValid();};
  const int widths[]={1157,1542,1928};
  for(int w:widths){
   setSize(w,juce::roundToInt(w*960.0/1542.0));qaState(0);
   for(int a=0;a<22;++a){
    allArts=true;art=(a+1)%22;if(!paintNow())return false;
    dispatchClick({1270.0f+(a%2)*151,241.0f+(a/2)*39});
    record(w,"articulation-"+juce::String(a),art==a&&!allArts);
   }
   for(int i=0;i<int(presets.size());++i){
    openPresets();if(!paintNow())return false;
    dispatchClick({500,397.0f+39*i});if(!paintNow())return false;
    dispatchClick({1270,742});
    record(w,"preset-"+juce::String(i),preset==i&&!presetOpen);
   }
   openPresets();search.setText("Pocket",false);if(!paintNow())return false;
   record(w,"search",visiblePreset(2)&&!visiblePreset(0));
   dispatchClick({500,397});if(!paintNow())return false;dispatchClick({1270,742});
   record(w,"filtered-selection",preset==2&&!presetOpen);
   qaState(0);if(!paintNow())return false;dispatchClick({1410,383});
   record(w,"performance-tab",mode==1);
  }
  for(int percent:{75,100,125}){
   qaState(0);applyScale(percent);int w=getWidth();if(!paintNow())return false;
   record(w,"scale",getWidth()==juce::roundToInt(1542*percent/100.0)&&getHeight()==juce::roundToInt(960*percent/100.0));
   auto vr=velocityBounds();dispatchClick({vr.getX()+1,vr.getCentreY()});dragTo({vr.getRight()+10,vr.getCentreY()});
   record(w,"velocity-max",velocity==127);dragTo({vr.getX()-10,vr.getCentreY()});record(w,"velocity-min",velocity==1);activeDrag=-1;
   if(!paintNow())return false;auto original=values;dispatchClick({1240,435});dragTo({1240,400});
   record(w,"knob-independent",values[0]>original[0]&&std::equal(values.begin()+1,values.end(),original.begin()+1));values=defaults;activeDrag=-1;
   dispatchClick({1204,629});dragTo({1485,629});record(w,"balance-bridge-independent",values[12]<.01f&&values[11]==defaults[11]);dragTo({1195,629});record(w,"balance-neck-independent",values[12]>.99f&&values[11]==defaults[11]);dragTo({1342,629});record(w,"balance-centre",std::abs(values[12]-.5f)<.001f&&values[11]==defaults[11]);values=defaults;activeDrag=-1;
  }
  qaState(0);setSize(1542,960);selectPreset(0);selectFret(1,12);velocity=96;hover={-100,-100};
  for(int w:{1157,1542,1928}){setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;bpm=108;dispatchClick({217,917});record(w,"tempo-plus",bpm==109);dispatchClick({144,917});record(w,"tempo-minus",bpm==108);beatsPerBar=4;dispatchClick({295,912});record(w,"meter",beatsPerBar==3);beatPosition=8;dispatchClick({725,910});record(w,"rewind",beatPosition==0);beatsPerBar=4;}setSize(1542,960);hover={-100,-100};
  for(int w:{1157,1542,1928}){
   qaState(0);setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   std::vector<int> whites;auto isBlack=[](int n){int p=n%12;return p==1||p==3||p==6||p==8||p==10;};
   for(int n=12;n<=72;++n)if(!isBlack(n))whites.push_back(n);
   const float keyWidth=1116.0f/float(whites.size());
   for(int n=12;n<=72;++n){
    selectFret(1,12);art=21;const int oldNote=note;float x=0,y=0;
    if(isBlack(n)){auto it=std::find(whites.begin(),whites.end(),n-1);if(it==whites.end())return false;x=34+keyWidth*(float(it-whites.begin())+.99f);y=634;}
    else {auto it=std::find(whites.begin(),whites.end(),n);if(it==whites.end())return false;x=34+keyWidth*(float(it-whites.begin())+.5f);y=670;}
    dispatchClick({x,y});
    record(w,"keyboard-"+juce::String(n),n<28?(art==n-12&&note==oldNote):n<=64?(note==n&&art==21):(note==oldNote&&art==21));
   }
  }
  qaState(0);setSize(1542,960);selectPreset(0);selectFret(1,12);hover={-100,-100};
  const auto initialTrack=trackState();
  for(int w:{1157,1542,1928}){
   qaState(0);setSize(w,juce::roundToInt(w*960.0/1542.0));
   restoreTrack(initialTrack);undoTrack.clear();redoTrack.clear();
   editTrack(0,12,"Pocket Motif");editTrack(1,12,"Outro");editTrack(2,12,"Dm7");
   record(w,"arrangement-edit",trackClips[12].name=="Pocket Motif"&&sectionNames[3]=="Outro"&&chordNames[12]=="Dm7");
   if(!paintNow())return false;dispatchClick({1022,38});
   record(w,"undo-chord",chordNames[12]==initialTrack.chords[12]&&sectionNames[3]=="Outro");
   if(!paintNow())return false;dispatchClick({1022,38});
   record(w,"undo-section",sectionNames[3]==initialTrack.sections[3]&&trackClips[12].name=="Pocket Motif");
   if(!paintNow())return false;dispatchClick({1022,38});
   record(w,"undo-clip",trackClips[12].name==initialTrack.clips[12].name&&undoTrack.empty());
   if(!paintNow())return false;dispatchClick({1060,38});
   record(w,"redo-clip",trackClips[12].name=="Pocket Motif"&&sectionNames[3]==initialTrack.sections[3]);
   if(!paintNow())return false;dispatchClick({1060,38});
   record(w,"redo-section",sectionNames[3]=="Outro");
   if(!paintNow())return false;dispatchClick({1060,38});
   record(w,"redo-chord",chordNames[12]=="Dm7"&&redoTrack.empty());
   undoArrangement();editTrack(2,12,"G7");
   record(w,"redo-invalidated",redoTrack.empty()&&chordNames[12]=="G7");
   auto size=undoTrack.size();editTrack(2,12,"G7");
   record(w,"no-op-history",undoTrack.size()==size);
  }
  restoreTrack(initialTrack);undoTrack.clear();redoTrack.clear();
  for(int w:{1157,1542,1928}){
   qaState(0);setSize(w,juce::roundToInt(w*960.0/1542.0));
   // Conservative top edge of headstock mechanics in the 1149x389 supplied crop.
   // Bounds check, not a pixel-based visual equivalence test.
   for(int c=0;c<2;++c){collapsed=c!=0;auto fitted=juce::RectanglePlacement(juce::RectanglePlacement::centred).appliedTo(R(0,0,1149,389),artworkBounds());const float headTop=fitted.getY()+30.0f*fitted.getHeight()/389.0f;record(w,c?"subtitle-clearance-collapsed":"subtitle-clearance-expanded",headTop-subtitleBounds().getBottom()>=3.0f);}
   qaState(0);openPresets();search.setText("Pocket",false);if(!paintNow())return false;dispatchClick({970,694});
   bool allVisible=search.getText().isEmpty();for(int i=0;i<int(presets.size());++i)allVisible=allVisible&&visiblePreset(i);
   record(w,"preset-reset-filters",allVisible);closePresets();
  }
  qaState(0);setSize(1542,960);hover={-100,-100};
  for(int w:{1157,1542,1928}){
   qaState(0);setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   for(int a=0;a<6;++a){art=(a+1)%6;dispatchClick({1239.0f+(a%3)*103,271.0f+(a/3)*36});record(w,"primary-articulation-"+juce::String(a),art==a);}
   dispatchClick({1340,345});record(w,"all-articulations-open",allArts);qaState(0);if(!paintNow())return false;
   follow=true;dispatchClick({1087,170});record(w,"fret-follow-off",!follow);dispatchClick({1087,170});record(w,"fret-follow-on",follow);
  }
  qaState(0);setSize(1542,960);selectedBar=0;beatPosition=0;selectPreset(0);hover={-100,-100};
  auto savedTrack=trackState();auto savedFavourites=grooveFavourites;
  for(int w:{1157,1542,1928}){
   qaState(5);setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   record(w,"grooves-tab",tab==1&&grooveSearch.isVisible());int visible=0;for(int i=0;i<grooveCount;++i)if(grooveVisible(i))++visible;record(w,"grooves-expanded",visible==grooveCount);
   dispatchClick({1109,637});record(w,"groove-next-page",groovePage==1);if(!paintNow())return false;dispatchClick({400,330});record(w,"groove-expanded-select",grooveSelected==9);auto tempClips=trackClips;trackClips={};selectGroove(grooveCount-1);record(w,"groove-last-insert",insertGroove(grooveCount-1,0));auto lastClip=trackClips;auto lastJson=serializeClips();trackClips={};record(w,"groove-last-roundtrip",restoreClips(juce::var(lastJson))&&trackClips==lastClip);trackClips=tempClips;undoTrack.clear();redoTrack.clear();resetGrooveFilters();selectGroove(0);if(!paintNow())return false;
   dispatchClick({400,330+34*2});record(w,"groove-select",grooveSelected==2&&grooveTempo==122);
   grooveSearch.setText("Velvet",false);refreshGrooveSelection();record(w,"groove-search",grooveSelected==1&&!grooveVisible(0));
   grooveSearch.setText("impossible",false);refreshGrooveSelection();record(w,"groove-empty",grooveSelected==-1);
   resetGrooveFilters();selectGroove(0);if(!paintNow())return false;dispatchClick({1040,330});record(w,"groove-favourite",grooveFavourites[0]!=savedFavourites[0]);grooveFavourites=savedFavourites;
   grooveGenre=7;refreshGrooveSelection();record(w,"groove-genre",grooveVisible(0)&&!grooveVisible(1));resetGrooveFilters();
   selectGroove(0);if(!paintNow())return false;dispatchClick({1474,261});record(w,"groove-preview",groovePlaying);dispatchClick({1474,261});record(w,"groove-preview-stop",!groovePlaying);
   setGrooveSlider(0,1480);record(w,"groove-tempo-max",grooveTempo==240);setGrooveSlider(1,1190);record(w,"groove-swing-min",grooveSwing==0);
   selectedBar=12;insertGroove(0,selectedBar);record(w,"groove-insert",trackClips[12].name=="Midnight Pocket");undoArrangement();record(w,"groove-undo",trackClips[12].name==savedTrack.clips[12].name);
   record(w,"groove-length-guard",!grooveCanPlace(3,12)&&grooveCanPlace(5,12));
   if(!paintNow())return false;dispatchClick({400,330});dragTo({1250,840});finishGrooveDrag({1250,840});record(w,"groove-drop",trackClips[12].name=="Midnight Pocket");restoreTrack(savedTrack);undoTrack.clear();redoTrack.clear();grooveFavourites=savedFavourites;
   openPresets();record(w,"groove-modal-hide",!grooveSearch.isVisible());closePresets();setTab(0);record(w,"groove-leave",!grooveSearch.isVisible()&&!groovePlaying);
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  for(int w:{1157,1542,1928}){
   qaState(5);setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   record(w,"groove-preview-defaults",grooveSwing==16&&grooveHuman==12&&grooveVariation==0);
   dispatchClick({85,323});record(w,"groove-all-genre",grooveGenre==0);
   grooveTechnique=3;refreshGrooveSelection();record(w,"groove-technique-filter",grooveVisible(4)&&grooveVisible(8)&&!grooveVisible(0));
   resetGrooveFilters();grooveSignature=2;refreshGrooveSelection();record(w,"groove-signature-filter",grooveSelected==3&&!grooveVisible(0));
   resetGrooveFilters();grooveTempoFilter=1;refreshGrooveSelection();record(w,"groove-tempo-filter",grooveVisible(1)&&grooveVisible(5)&&!grooveVisible(0));
   resetGrooveFilters();grooveSection=3;refreshGrooveSelection();record(w,"groove-section-filter",grooveVisible(2)&&grooveVisible(4)&&!grooveVisible(0));
   resetGrooveFilters();selectGroove(0);similarGrooves();record(w,"groove-similar-genre",grooveGenre==7&&grooveVisible(0)&&!grooveVisible(1));
   resetGrooveFilters();selectGroove(0);if(!paintNow())return false;dispatchClick({1111,330});record(w,"groove-inline-preview",groovePlaying);dispatchClick({1111,330});record(w,"groove-inline-stop",!groovePlaying);
   selectedBar=12;if(!paintNow())return false;dispatchClick({1391,631});record(w,"groove-add-button",trackClips[12].name=="Midnight Pocket");restoreTrack(savedTrack);undoTrack.clear();redoTrack.clear();
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  for(int w:{1157,1542,1928}){
   qaState(5);setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   dispatchClick({1310,210});record(w,"rhythm-open",rhythmOpen);if(!paintNow())return false;dispatchClick({658,210});record(w,"rhythm-step",rhythmMask==1u);
   rhythmMask=0;for(int j=0;j<16;++j)if(grooveVisualNote(2,j,0))rhythmMask|=1u<<j;refreshGrooveSelection();record(w,"rhythm-match",grooveVisible(2)&&!grooveVisible(0));
   clearRhythm();record(w,"rhythm-clear",rhythmMask==0&&grooveVisible(0)&&grooveVisible(2));
   trackClips={};undoTrack.clear();redoTrack.clear();selectGroove(5);grooveVariation=2;grooveSwing=63;grooveHuman=41;grooveTempo=111;
   record(w,"clip-two-bars",insertGroove(5,1)&&trackClips[1].bars==2&&clipAt(trackClips,2)==1);
   record(w,"clip-parameters",trackClips[1].variation==2&&trackClips[1].swing==63&&trackClips[1].human==41&&trackClips[1].tempo==111);
   selectGroove(0);record(w,"clip-four-bars",insertGroove(0,3)&&trackClips[3].bars==4&&clipAt(trackClips,6)==3);
   selectGroove(3);record(w,"clip-eight-bars",insertGroove(3,8)&&trackClips[8].bars==8&&clipAt(trackClips,15)==8);
   auto before=trackClips;auto hist=undoTrack.size();record(w,"clip-overlap-guard",!insertGroove(3,4)&&trackClips==before&&undoTrack.size()==hist);
   record(w,"clip-end-guard",!insertGroove(3,9)&&trackClips==before);
   undoArrangement();record(w,"clip-undo-eight",clipAt(trackClips,15)==-1);redoArrangement();record(w,"clip-redo-eight",trackClips==before);
   auto json=juce::var(serializeClips());trackClips={};record(w,"clip-roundtrip",restoreClips(json)&&trackClips==before);
   removeClip(2);record(w,"clip-remove-covered-bar",clipAt(trackClips,1)==-1&&clipAt(trackClips,2)==-1);undoArrangement();record(w,"clip-undo-remove",trackClips==before);
   juce::Array<juce::var> legacy;legacy.add("Legacy A");legacy.add("");legacy.add("Legacy B");legacy.add("");migrateLegacyClips(juce::var(legacy));record(w,"clip-legacy-migration",trackClips[0].name=="Legacy A"&&trackClips[8].bars==4&&clipAt(trackClips,7)==-1);
   trackClips={};resetGrooveFilters();selectGroove(5);if(!paintNow())return false;dispatchClick({400,330+34*5});dragTo({159+84.7f*10+10,840});finishGrooveDrag({159+84.7f*10+10,840});record(w,"clip-drop-two",trackClips[10].bars==2&&trackClips[10].groove==5);
   restoreTrack(savedTrack);undoTrack.clear();redoTrack.clear();
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  for(int w:{1157,1542,1928}){
   qaState(5);setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   rhythmMask=0;for(int j=0;j<16;++j)if(grooveVisualNote(2,j,0))rhythmMask|=1u<<j;refreshGrooveSelection();
   record(w,"rhythm-perfect-score",rhythmBestDistance()==0&&rhythmStepCount()>0);
   grooveGenre=4;grooveSearch.setText("impossible",false);refreshGrooveSelection();record(w,"rhythm-no-candidate",rhythmBestDistance()==17&&grooveSelected==-1);
   resetGrooveFilters();record(w,"rhythm-reset-combined",rhythmMask==0&&grooveGenre==0);
   record(w,"humanisation-step-offset",grooveVisualOffset(0,2,0,100)!=grooveVisualOffset(0,4,0,100));
   trackClips={};undoTrack.clear();redoTrack.clear();selectGroove(5);grooveVariation=2;grooveSwing=63;grooveHuman=41;grooveTempo=111;insertGroove(5,0);
   auto before=trackClips;auto arr=serializeClips();arr.add(arr[0]);record(w,"clip-invalid-duplicate",!restoreClips(juce::var(arr))&&trackClips==before);
   arr=serializeClips();auto* ob=arr.getReference(0).getDynamicObject();if(!ob)return false;ob->setProperty("bars",3);record(w,"clip-invalid-length",!restoreClips(juce::var(arr))&&trackClips==before);
   arr=serializeClips();ob=arr.getReference(0).getDynamicObject();if(!ob)return false;ob->setProperty("swing",101);record(w,"clip-invalid-swing",!restoreClips(juce::var(arr))&&trackClips==before);
   selectedBar=4;selectGroove(3);record(w,"clip-eight-free",grooveCanInsert(3)&&insertGroove(3,4));
   before=trackClips;if(!paintNow())return false;dispatchClick({400,330+34*3});dragTo({159+84.7f*11+10,840});finishGrooveDrag({159+84.7f*11+10,840});record(w,"clip-invalid-drop-no-change",trackClips==before);
   qaState(7);record(w,"clip-snapshot-lengths",trackClips[0].bars==2&&trackClips[2].bars==4&&trackClips[6].bars==8);qaState(5);record(w,"clip-snapshot-restored",trackClips==before);
   restoreTrack(savedTrack);undoTrack.clear();redoTrack.clear();
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  auto savedEditor=editorNotes;
  for(int w:{1157,1542,1928}){
   qaState(8);editorNotes=demoEditorNotes();editorUndo.clear();editorRedo.clear();editorSelected=3;setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   editorExportHumanize=false;editorExportNotice.clear();
   const auto beforeExport=editorNotes;const auto exactMidi=editorRenderMidi();
   juce::MemoryInputStream midiStream(exactMidi.bytes.data(),exactMidi.bytes.size(),false);juce::MidiFile exported;
   record(w,"g45-native-midi-read",exactMidi.error.empty()&&exported.readFrom(midiStream)&&exported.getTimeFormat()==9600&&exported.getNumTracks()==1);
   dispatchClick({1035,207});
   const auto nuancedMidi=editorRenderMidi();
   record(w,"g45-native-humanization-toggle",editorExportHumanize&&nuancedMidi.error.empty()&&nuancedMidi.bytes==editorRenderMidi().bytes&&editorNotes==beforeExport);
   if(!paintNow())return false;dispatchClick({1035,207});
   record(w,"g45-native-exact-restore",!editorExportHumanize&&editorRenderMidi().bytes==exactMidi.bytes&&editorNotes==beforeExport);
   editorAutomationClear();editorAutomationView=false;if(!paintNow())return false;
   dispatchClick({840,207});record(w,"g46-automation-view",editorAutomationView);if(!paintNow())return false;
   dispatchClick({300,420});record(w,"g46-bend-point",editorAutomation.lanes[liberty::piano::bend].size()==1&&editorAutomationMatches());
   if(!paintNow())return false;dispatchClick({305,322});if(!paintNow())return false;dispatchClick({450,445});
   if(!paintNow())return false;dispatchClick({470,322});if(!paintNow())return false;dispatchClick({600,480});
   record(w,"g46-cc-points",editorAutomation.lanes[liberty::piano::modulation].size()==1&&editorAutomation.lanes[liberty::piano::expression].size()==1);
   const auto curveMidi=editorRenderMidi();juce::MemoryInputStream curveStream(curveMidi.bytes.data(),curveMidi.bytes.size(),false);juce::MidiFile curveFile;
   bool bendFound=false,cc1Found=false,cc11Found=false;const bool curveRead=curveMidi.error.empty()&&curveFile.readFrom(curveStream);
   if(curveRead&&curveFile.getNumTracks()==1)for(int e=0;e<curveFile.getTrack(0)->getNumEvents();++e){
    const auto& m=curveFile.getTrack(0)->getEventPointer(e)->message;
    bendFound|=m.isPitchWheel();cc1Found|=m.isController()&&m.getControllerNumber()==1;cc11Found|=m.isController()&&m.getControllerNumber()==11;
   }
   record(w,"g46-native-midi-curves",curveRead&&bendFound&&cc1Found&&cc11Found&&curveMidi.bytes==editorRenderMidi().bytes&&editorNotes==beforeExport);
   editorNotes[0].vel=editorNotes[0].vel==127?126:editorNotes[0].vel+1;
   record(w,"g46-stale-guard",!editorAutomationMatches()&&!editorRenderMidi().error.empty());editorNotes=beforeExport;
   if(!paintNow())return false;dispatchClick({975,322});dispatchClick({1365,207});
   record(w,"g46-clear-exact",editorAutomation.empty()&&!editorAutomationView&&editorRenderMidi().bytes==exactMidi.bytes&&editorNotes==beforeExport);
   if(!paintNow())return false;

   record(w,"editor-default-phrase",editorNotes.size()==15&&std::all_of(editorNotes.begin(),editorNotes.end(),validEditNote));
   auto bounds=editorNoteBounds(editorNotes[3]);dispatchClick(bounds.getCentre());record(w,"editor-select-note",editorSelected==3);
   auto before=editorNotes;editorChange(0,46);record(w,"editor-pitch",editorNotes[3].pitch==46);
   editorUndoAction();record(w,"editor-undo",editorNotes==before);editorRedoAction();record(w,"editor-redo",editorNotes[3].pitch==46);
   editorChange(4,121);record(w,"editor-velocity",editorNotes[3].vel==121);
   editorChange(2,5);record(w,"editor-articulation",editorNotes[3].art==5);
   editorSelected=3;editorGrid=4;editorNotes[3].start=13;editorQuantize();record(w,"editor-quantize",editorNotes[3].start==12);
   editorDuplicate();record(w,"editor-duplicate",editorNotes.size()==16&&editorNotes.back().start==15);
   editorAdd(60,40);record(w,"editor-pencil",editorNotes.size()==17&&editorNotes.back().start==60);
   editorErase(int(editorNotes.size())-1);record(w,"editor-erase",editorNotes.size()==16);
   editorSelected=0;record(w,"editor-split",editorSplit(0,2)&&editorNotes[0].length==2&&editorNotes.back().start==2);
   editorFretSelect(2,7);record(w,"editor-fret",editorNotes.back().pitch==45&&editorNotes.back().string==2);
   auto data=juce::var(serializeEditorNotes());before=editorNotes;editorNotes.clear();record(w,"editor-restore",restoreEditorNotes(data)&&editorNotes==before);
   juce::Array<juce::var> invalid;invalid.add(1);record(w,"editor-invalid-atomic",!restoreEditorNotes(juce::var(invalid))&&editorNotes==before);
   qaState(9);record(w,"editor-fret-view",editorFretboard&&tab==2);editorNotes=savedEditor;editorUndo.clear();editorRedo.clear();
  }
  qaState(0);setSize(1542,960);hover={-100,-100};
  auto savedEditorTrack=trackState();
  for(int w:{1157,1542,1928}){
   qaState(8);editorDetach();editorNotes=demoEditorNotes();editorUndo.clear();editorRedo.clear();trackClips={};undoTrack.clear();redoTrack.clear();setSize(w,juce::roundToInt(w*960.0/1542.0));
   trackClips[0]={u(grooveBank[0].name),4,0};trackClips[4]={u(grooveBank[5].name),2,5};trackClips[8]={u(grooveBank[3].name),8,3};
   selectedBar=4;record(w,"editor-link-two",editorLoadSelectedClip()&&editorCapacity==32);selectedBar=8;record(w,"editor-link-eight",editorLoadSelectedClip()&&editorCapacity==128);
   selectedBar=1;if(!paintNow())return false;dispatchClick({825,263});record(w,"editor-link-load",editorBoundBar==0&&editorBindingValid()&&!editorNotes.empty());
   auto original=trackClips;auto notes=editorNotes;editorSelected=0;editorChange(4,127);record(w,"editor-link-draft",editorDraftDirty()&&trackClips==original);
   record(w,"editor-link-dirty-guard",!editorLoadSelectedClip());
   if(!paintNow())return false;dispatchClick({942,263});record(w,"editor-link-apply",trackClips[0].customNotes&&trackClips[0].notes==editorNotes&&!editorDraftDirty());
   record(w,"editor-link-neighbours",trackClips[4]==original[4]&&trackClips[8]==original[8]);
   auto encoded=juce::var(serializeClips());auto edited=trackClips;trackClips={};record(w,"editor-link-restore",restoreClips(encoded)&&trackClips==edited);
   undoArrangement();record(w,"editor-link-undo",trackClips==original&&!editorBindingValid());redoArrangement();record(w,"editor-link-redo",trackClips==edited&&editorBindingValid());
   editorErase(0);removeClip(0);auto afterDelete=trackClips;record(w,"editor-link-stale-guard",!editorApplyClip()&&trackClips==afterDelete);
   auto draft=editorNotes;editorDetach();record(w,"editor-link-detach",editorBoundBar==-1&&editorNotes==draft);
   editorCapacity=64;editorNotes=demoEditorNotes();editorSelected=3;editorGrid=1;editorH=editorV=editorStart=0;editorTop=52;editorTool=0;if(!paintNow())return false;auto r=editorNoteBounds(editorNotes[3]);dispatchClick(r.getCentre());dragTo({r.getCentreX()+editorGridBounds().getWidth()/64,r.getCentreY()});record(w,"editor-drag-move",editorNotes[3].start==13);
   if(!paintNow())return false;r=editorNoteBounds(editorNotes[3]);dispatchClick({r.getRight()-2,r.getCentreY()});dragTo({r.getRight()-2+editorGridBounds().getWidth()/64,r.getCentreY()});record(w,"editor-drag-resize",editorNotes[3].length==4);
   editorDragging=false;editorDragIndex=-1;editorNotes=savedEditor;editorUndo.clear();editorRedo.clear();restoreTrack(savedEditorTrack);undoTrack.clear();redoTrack.clear();
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  for(int w:{1157,1542,1928}){
   qaState(8);editorDetach();editorCapacity=64;editorNotes=demoEditorNotes();editorSelected=3;editorUndo.clear();editorRedo.clear();trackClips={};undoTrack.clear();redoTrack.clear();setSize(w,juce::roundToInt(w*960.0/1542.0));trackClips[0]={u(grooveBank[5].name),2,5};trackClips[4]={u(grooveBank[3].name),8,3};
   selectedBar=0;record(w,"editor-two-viewport",editorLoadSelectedClip()&&editorSteps()==32);editorSelected=0;editorChange(4,127);record(w,"editor-two-apply",editorApplyClip()&&trackClips[0].customNotes);
   selectedBar=4;record(w,"editor-eight-viewport",editorLoadSelectedClip()&&editorSteps()==128);editorAdd(127,40);record(w,"editor-eight-last-step",editorNotes.back().start==127&&editorNotes.back().length==1);record(w,"editor-eight-apply",editorApplyClip()&&trackClips[4].notes.back().start==127);
   auto all=trackClips;auto encoded=juce::var(serializeClips());trackClips={};record(w,"editor-variable-roundtrip",restoreClips(encoded)&&trackClips==all);
   editorDetach();editorCapacity=64;editorNotes=demoEditorNotes();editorSelected=3;editorMulti=false;editorSelection.clear();editorUndo.clear();editorRedo.clear();if(!paintNow())return false;
   dispatchClick({1122,263});record(w,"editor-multi-mode",editorMulti&&editorSelection.size()==1);
   if(!paintNow())return false;dispatchClick(editorNoteBounds(editorNotes[0]).getCentre());record(w,"editor-multi-select",editorSelection.size()==2);
   auto before=editorNotes;editorChange(4,127);record(w,"editor-multi-velocity",editorNotes[0].vel==127&&editorNotes[3].vel==127&&editorNotes[1]==before[1]);editorUndoAction();record(w,"editor-multi-undo",editorNotes==before);
   editorSelection={0,3};editorSelected=3;editorChange(2,7);record(w,"editor-multi-articulation",editorNotes[0].art==7&&editorNotes[3].art==7&&editorNotes[1]==before[1]);
   if(!paintNow())return false;dispatchClick({1195,263});record(w,"editor-select-all",editorSelection.size()==editorNotes.size());
   editorMulti=false;editorSelection.clear();editorCapacity=64;editorNotes=savedEditor;editorUndo.clear();editorRedo.clear();restoreTrack(savedEditorTrack);undoTrack.clear();redoTrack.clear();
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  for(int w:{1157,1542,1928}){
   qaState(8);editorDetach();editorCapacity=64;editorNotes=demoEditorNotes();editorSelected=3;editorMulti=true;editorSelection={0,3};editorUndo.clear();editorRedo.clear();editorGrid=1;editorH=editorV=editorStart=0;editorTop=52;setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   auto before=editorNotes;auto r=editorNoteBounds(editorNotes[3]);dispatchClick(r.getCentre());dragTo({r.getCentreX()+editorGridBounds().getWidth()/64*2,r.getCentreY()});editorFinishDrag();
   record(w,"editor-group-move",editorNotes[0].start==2&&editorNotes[3].start==14&&editorNotes[1]==before[1]&&editorUndo.size()==1);
   editorUndoAction();record(w,"editor-group-move-undo",editorNotes==before);editorRedoAction();record(w,"editor-group-move-redo",editorNotes[0].start==2&&editorNotes[3].start==14);
   if(!paintNow())return false;r=editorNoteBounds(editorNotes[3]);dispatchClick({r.getRight()-2,r.getCentreY()});dragTo({r.getRight()-2+editorGridBounds().getWidth()/64,r.getCentreY()});editorFinishDrag();record(w,"editor-group-resize",editorNotes[0].length==5&&editorNotes[3].length==4);
   editorChange(0,editorNotes[3].pitch+2);record(w,"editor-group-transpose",editorNotes[0].pitch==42&&editorNotes[3].pitch==47&&editorNotes[1]==before[1]);
   editorGrid=4;editorQuantize();record(w,"editor-group-quantize",editorNotes[0].start%4==0&&editorNotes[3].start%4==0);
   auto groupBefore=editorNotes;editorDuplicate();record(w,"editor-group-duplicate",editorNotes.size()==17&&editorSelection.size()==2&&editorNotes[15].start-groupBefore[0].start==editorNotes[16].start-groupBefore[3].start);
   editorUndoAction();record(w,"editor-group-duplicate-undo",editorNotes==groupBefore);
   auto bounded=editorTransform(editorNotes,{0,3},-200,200,false);record(w,"editor-group-bounds",bounded[0].start==0&&bounded[3].pitch==64&&bounded[3].start-bounded[0].start==editorNotes[3].start-editorNotes[0].start);
   trackClips={};undoTrack.clear();redoTrack.clear();editorDetach();editorMulti=false;editorSelection.clear();trackClips[0]={u(grooveBank[5].name),2,5};selectedBar=0;editorLoadSelectedClip();editorSelected=0;editorChange(4,127);
   auto draft=editorNotes;auto binding=encodeClip(editorBoundBar,editorBoundClip);editorDetach();record(w,"editor-binding-restore",restoreEditorBinding(binding)&&editorBindingValid()&&editorDraftDirty()&&editorNotes==draft);
   editorDetach();trackClips[0].swing=77;record(w,"editor-binding-stale",!restoreEditorBinding(binding)&&editorBoundBar==-1&&editorNotes==draft);
   editorDetach();editorCapacity=64;editorNotes=savedEditor;editorUndo.clear();editorRedo.clear();restoreTrack(savedEditorTrack);undoTrack.clear();redoTrack.clear();
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  for(int w:{1157,1542,1928}){
   qaState(8);editorDetach();editorCapacity=64;editorNotes=demoEditorNotes();editorSelected=3;editorMulti=true;editorSelection.clear();editorGrid=1;editorH=editorV=editorStart=0;editorTop=52;setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   auto r0=editorNoteBounds(editorNotes[0]);auto r1=editorNoteBounds(editorNotes[1]);dispatchClick({r0.getX()+1,r0.getY()-2});dragTo({r1.getRight()+1,r1.getBottom()+1});record(w,"editor-marquee",editorMarquee&&editorSelection.size()==2&&editorSelection[0]==0&&editorSelection[1]==1);editorMarquee=false;
   editorCapacity=128;editorH=1;editorStart=0;editorPage(1);record(w,"editor-next-page",editorStart==64&&editorSteps()==64);editorPage(1);record(w,"editor-page-clamp",editorStart==64);editorPage(-1);record(w,"editor-prev-page",editorStart==0);editorPitchPage(1);record(w,"editor-pitch-page",editorTop==64);
   trackClips={};undoTrack.clear();redoTrack.clear();editorDetach();editorMulti=false;editorSelection.clear();trackClips[0]={u(grooveBank[5].name),2,5};selectedBar=0;editorLoadSelectedClip();
   auto first=trackClips[0].uid;record(w,"clip-id-present",first.length()==32);
   editorSelected=0;editorChange(4,127);record(w,"clip-id-edit-stable",editorApplyClip()&&trackClips[0].uid==first);
   auto binding=encodeClip(editorBoundBar,editorBoundClip);auto snapshot=trackClips;auto json=juce::var(serializeClips());trackClips={};record(w,"clip-id-roundtrip",restoreClips(json)&&trackClips==snapshot);
   editorDetach();auto same=trackClips[0];same.uid=juce::Uuid().toString();putClip(0,same);record(w,"clip-id-replacement",trackClips[0].uid!=first&&!restoreEditorBinding(binding));
   undoArrangement();record(w,"clip-id-undo",trackClips[0].uid==first);
   editorDetach();editorCapacity=64;editorNotes=savedEditor;editorUndo.clear();editorRedo.clear();editorMarquee=false;restoreTrack(savedEditorTrack);undoTrack.clear();redoTrack.clear();
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  auto dkTrack=trackState();
  for(int w:{1157,1542,1928}){
   qaState(10);setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   record(w,"dk-native-tab",tab==3&&dkTake==0);auto phrase=dkPhrase();record(w,"dk-valid-phrase",!phrase.empty()&&std::all_of(phrase.begin(),phrase.end(),validEditNote));
   dispatchClick({1475,260});record(w,"dk-take-b",dkTake==1&&dkPhrase()!=phrase);
   if(!paintNow())return false;dispatchClick({620,582});record(w,"dk-slider",dkValues[0]>=48&&dkValues[0]<=51);dragTo({787,582});record(w,"dk-slider-drag",dkValues[0]==100);
   if(!paintNow())return false;dispatchClick({1391,624});record(w,"dk-variation",dkVariation==1);
   auto mask=dkSteps[0];if(!paintNow())return false;dispatchClick({57,397});record(w,"dk-rhythm-edit",dkSteps[0]==(mask^1));
   juce::MidiFile midi;midi.setTicksPerQuarterNote(480);juce::MidiMessageSequence seq;auto m=juce::MidiMessage::noteOn(10,36,juce::uint8(100));m.setTimeStamp(480);seq.addEvent(m);auto k=juce::MidiMessage::noteOn(1,48,juce::uint8(90));k.setTimeStamp(1920);seq.addEvent(k);midi.addTrack(seq);
   record(w,"dk-drum-import",dkAnalyseMidi(midi,0,"drums.mid")&&dkBeatMask(1)==1&&dkBeatMask(0)==0);record(w,"dk-key-import",dkAnalyseMidi(midi,1,"keys.mid")&&dkHarmony[1]==1&&dkRoots[1]==0);
   auto state=encodeDK();auto expected=juce::JSON::toString(state,true);dkReset();record(w,"dk-state-roundtrip",restoreDK(state)&&juce::JSON::toString(encodeDK(),true)==expected);
   trackClips={};undoTrack.clear();redoTrack.clear();selectedBar=0;record(w,"dk-insert",dkAdd()&&trackClips[0].customNotes&&trackClips[0].notes==dkPhrase());auto before=trackClips;record(w,"dk-no-overwrite",!dkAdd()&&trackClips==before);undoArrangement();record(w,"dk-insert-undo",clipAt(trackClips,0)<0);
   restoreTrack(dkTrack);undoTrack.clear();redoTrack.clear();dkReset();
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  for(int w:{1157,1542,1928}){
   qaState(10);setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   record(w,"dk-chord-minor7",dkChordLabel(dkChordMask(4,4),4)=="Em7");
   record(w,"dk-chord-inversion",dkChordLabel(dkChordMask(0,0),4)=="C/E");
   record(w,"dk-chord-fallback",dkChordLabel(1<<2,2)=="D / notes");
   juce::MidiFile midi;midi.setTicksPerQuarterNote(480);juce::MidiMessageSequence seq;
   auto add=[&](juce::MidiMessage m,double t){m.setTimeStamp(t);seq.addEvent(m);};
   add(juce::MidiMessage::noteOn(1,36,juce::uint8(99)),0);add(juce::MidiMessage::noteOn(10,38,juce::uint8(99)),480);add(juce::MidiMessage::noteOn(10,42,juce::uint8(99)),7680);
   add(juce::MidiMessage::noteOn(2,60,juce::uint8(99)),1440);add(juce::MidiMessage::noteOff(2,60),2400);seq.updateMatchedPairs();midi.addTrack(seq);
   record(w,"dk-channel10-priority",dkAnalyseMidi(midi,0,"kit.mid")&&dkBeatMask(0)==0&&dkBeatMask(1)==2);
   record(w,"dk-keys-sustained",dkAnalyseMidi(midi,1,"keys.mid")&&(dkHarmony[0]&1)&&(dkHarmony[1]&1)&&dkRoots[1]==0);
   auto before=juce::JSON::toString(encodeDK(),true);juce::MidiFile empty;empty.setTicksPerQuarterNote(480);record(w,"dk-empty-atomic",!dkAnalyseMidi(empty,0,"empty.mid")&&juce::JSON::toString(encodeDK(),true)==before);
   juce::MemoryOutputStream bytes;bool wrote=midi.writeTo(bytes);juce::MemoryInputStream input(bytes.getData(),bytes.getDataSize(),false);juce::MidiFile decoded;record(w,"dk-midi-file-roundtrip",wrote&&decoded.readFrom(input)&&dkAnalyseMidi(decoded,0,"decoded.mid")&&dkBeatMask(1)==2);
   dkReset();dkTake=1;dkValues[1]=100;dkValues[2]=80;dkValues[0]=0;dkFollow[0]=true;dkSteps.fill(4);auto motif=dkPhrase();record(w,"dk-response-bounded",!motif.empty()&&std::all_of(motif.begin(),motif.end(),validEditNote));dkValues[2]=0;auto off=dkPhrase();dkValues[2]=40;record(w,"dk-response-variation",dkPhrase()!=off);dkReset();
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  for(int w:{1157,1542,1928}){
   qaState(10);setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   dispatchClick({1055,210});record(w,"dk-length-two",dkBars==2&&dkVisibleBars()==2);auto two=dkPhrase();record(w,"dk-two-bounds",!two.empty()&&std::all_of(two.begin(),two.end(),[](const EditNote& n){return validEditNote(n)&&n.start+n.length<=32;}));
   if(!paintNow())return false;dispatchClick({1172,210});record(w,"dk-length-eight",dkBars==8&&dkVisibleBars()==4);if(!paintNow())return false;dispatchClick({344,351});record(w,"dk-page-two",dkPage==1);
   auto mask=dkSteps[64];if(!paintNow())return false;dispatchClick({57,397});record(w,"dk-page-step",dkSteps[64]==(mask^1));
   juce::MidiFile midi;midi.setTicksPerQuarterNote(480);juce::MidiMessageSequence seq;auto note=juce::MidiMessage::noteOn(10,36,juce::uint8(99));note.setTimeStamp(31.75*480);seq.addEvent(note);midi.addTrack(seq);
   record(w,"dk-last-sixteenth",dkAnalyseMidi(midi,0,"eight.mid")&&dkSteps[127]==1&&dkSteps[124]==0);
   record(w,"dk-extended-chord",dkChordLabel(dkChordMask(0,9),0)=="Cm7b5"&&dkChordLabel(dkChordMask(2,7),2)=="Dsus2");
   auto eight=dkPhrase();record(w,"dk-eight-bounds",!eight.empty()&&std::all_of(eight.begin(),eight.end(),[](const EditNote& n){return validEditNote(n)&&n.start+n.length<=128;}));
   auto state=encodeDK();auto expected=juce::JSON::toString(state,true);dkReset();record(w,"dk-extended-state",restoreDK(state)&&dkBars==8&&dkSteps[127]==1&&juce::JSON::toString(encodeDK(),true)==expected);
   trackClips={};undoTrack.clear();redoTrack.clear();selectedBar=8;record(w,"dk-eight-insert",dkAdd()&&trackClips[8].bars==8&&trackClips[8].notes==dkPhrase());editorDetach();record(w,"dk-eight-editor",editorLoadSelectedClip()&&editorCapacity==128&&editorNotes==eight);
   auto saved=trackClips;auto encoded=juce::var(serializeClips());trackClips={};record(w,"dk-eight-clip-restore",restoreClips(encoded)&&trackClips==saved);
   editorDetach();editorCapacity=64;editorNotes=demoEditorNotes();restoreTrack(dkTrack);undoTrack.clear();redoTrack.clear();dkReset();
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  for(int w:{1157,1542,1928}){
   qaState(10);setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   juce::MidiFile midi;midi.setTicksPerQuarterNote(480);juce::MidiMessageSequence seq;
   auto add=[&](juce::MidiMessage m,double t){m.setTimeStamp(t);seq.addEvent(m);};
   add(juce::MidiMessage::noteOn(10,36,juce::uint8(40)),0);add(juce::MidiMessage::noteOn(10,36,juce::uint8(105)),10);add(juce::MidiMessage::noteOn(10,42,juce::uint8(22)),120);midi.addTrack(seq);
   record(w,"dk-velocity-import",dkAnalyseMidi(midi,0,"vel.mid")&&dkVelocities[0]==105&&dkVelocities[5]==22);
   dkValues[3]=100;auto loud=dkPhrase();dkVelocities[0]=20;auto soft=dkPhrase();record(w,"dk-velocity-phrase",!loud.empty()&&!soft.empty()&&loud.front().vel>soft.front().vel);
   auto state=encodeDK();auto expected=juce::JSON::toString(state,true);dkReset();record(w,"dk-velocity-state",restoreDK(state)&&dkVelocities[0]==20&&juce::JSON::toString(encodeDK(),true)==expected);
   auto legacy=encodeDK();legacy.getDynamicObject()->removeProperty("velocities384");legacy.getDynamicObject()->removeProperty("meter");record(w,"dk-legacy-velocity",restoreDK(legacy)&&dkVelocities[0]==96&&dkMeter==0);
   record(w,"dk-complex-chords",dkChordLabel(dkChordMask(0,14),0)=="C9"&&dkChordLabel(dkChordMask(0,16),0)=="Cmaj9");
   record(w,"dk-meter-protect-import",!dkSetMeter(1)&&dkMeter==0);
   dkReset();if(!paintNow())return false;dispatchClick({865,210});record(w,"dk-three-four",dkMeter==1&&dkStepsPerBar()==12&&dkPulseSteps()==4);
   auto three=dkPhrase();record(w,"dk-three-bounds",!three.empty()&&std::all_of(three.begin(),three.end(),[](const EditNote& n){return validEditNote(n)&&n.start+n.length<=48;}));
   {auto savedTrack=trackState();auto savedUndo=undoTrack,savedRedo=redoTrack;trackClips={};trackClips[0]={"Occupied",4};selectedBar=0;auto before=trackClips;record(w,"dk-meter-insertion-guard",!dkCanAdd()&&!dkAdd()&&trackClips==before);restoreTrack(savedTrack);undoTrack=savedUndo;redoTrack=savedRedo;}
   if(!paintNow())return false;dispatchClick({918,210});record(w,"dk-six-eight",dkMeter==2&&dkStepsPerBar()==12&&dkPulseSteps()==6);
   juce::MidiFile invalid;invalid.setTicksPerQuarterNote(480);juce::MidiMessageSequence wrong;wrong.addEvent(juce::MidiMessage::timeSignatureMetaEvent(4,4));wrong.addEvent(juce::MidiMessage::noteOn(10,36,juce::uint8(100)));invalid.addTrack(wrong);auto old=juce::JSON::toString(encodeDK(),true);record(w,"dk-meter-mismatch",!dkAnalyseMidi(invalid,0,"wrong.mid")&&juce::JSON::toString(encodeDK(),true)==old);
   juce::MidiFile six;six.setTicksPerQuarterNote(480);juce::MidiMessageSequence valid;valid.addEvent(juce::MidiMessage::timeSignatureMetaEvent(6,8));auto n=juce::MidiMessage::noteOn(10,36,juce::uint8(81));n.setTimeStamp(11.75*480);valid.addEvent(n);six.addTrack(valid);record(w,"dk-six-import-last",dkAnalyseMidi(six,0,"six.mid")&&dkSteps[47]==1&&dkVelocities[141]==81);
   auto saved=encodeDK();dkReset();record(w,"dk-meter-state",restoreDK(saved)&&dkMeter==2&&dkSteps[47]==1);dkReset();
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  for(int w:{1157,1542,1928}){
   qaState(10);setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   auto priorTrack=trackState();auto priorNotes=editorNotes;auto priorCapacity=editorCapacity,priorMeter=editorMeter;
   editorDetach();trackClips={};undoTrack.clear();redoTrack.clear();selectedBar=0;dkSetMeter(1);dkSetBars(2);auto three=dkPhrase();
   record(w,"dk-three-insert",dkAdd()&&trackClips[0].meter==1&&trackClips[0].capacity()==24&&trackClips[0].notes==three);
   record(w,"dk-three-editor",editorLoadSelectedClip()&&editorMeter==1&&editorCapacity==24&&editorNotes==three);
   editorGrid=1;editorAdd(23,40);record(w,"dk-three-last-step",editorNotes.back().start==23&&editorNotes.back().length==1);
   auto uid=trackClips[0].uid;record(w,"dk-three-apply",editorApplyClip()&&trackClips[0].uid==uid&&trackClips[0].meter==1&&trackClips[0].notes==editorNotes);
   auto good=juce::var(serializeClips());auto saved=trackClips;record(w,"dk-three-roundtrip",restoreClips(good)&&trackClips==saved);
   auto invalid=encodeClip(0,trackClips[0]);invalid.getDynamicObject()->setProperty("meter",9);juce::Array<juce::var> bad;bad.add(invalid);record(w,"dk-invalid-meter-atomic",!restoreClips(juce::var(bad))&&trackClips==saved);
   auto state=captureUi();restoreUi(state);record(w,"dk-meter-binding-state",editorBindingValid()&&editorMeter==1&&editorCapacity==24&&trackClips[0].uid==uid);
   editorDetach();dkReset();dkSetMeter(2);dkSetBars(8);selectedBar=8;auto six=dkPhrase();
   record(w,"dk-six-insert",dkAdd()&&trackClips[8].meter==2&&trackClips[8].capacity()==96&&trackClips[8].notes==six);
   record(w,"dk-six-editor",editorLoadSelectedClip()&&editorMeter==2&&editorCapacity==96&&editorNotes==six);
   editorGrid=1;editorAdd(95,40);record(w,"dk-six-last-step",editorNotes.back().start==95&&editorNotes.back().length==1&&editorApplyClip());
   undoArrangement();record(w,"dk-six-undo",trackClips[8].meter==2&&trackClips[8].notes==six);redoArrangement();record(w,"dk-six-redo",trackClips[8].meter==2&&trackClips[8].notes.back().start==95);
   editorDetach();dkReset();dkValues[3]=90;dkVariation=0;auto base=dkPhrase();dkVariation=1;record(w,"dk-accent-variation",dkPhrase()!=base);
   TrackClip legacy{"Legacy",2};auto old=encodeClip(0,legacy);juce::Array<juce::var> older;older.add(old);record(w,"dk-legacy-clip-meter",restoreClips(juce::var(older))&&trackClips[0].meter==0&&trackClips[0].capacity()==32);
   editorDetach();editorNotes=priorNotes;editorCapacity=priorCapacity;editorMeter=priorMeter;restoreTrack(priorTrack);undoTrack.clear();redoTrack.clear();dkReset();
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  for(int w:{1157,1542,1928}){
   qaState(14);setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   record(w,"at-native-tab",tab==4&&atName.isEmpty()&&atPeaks.size()==256);
   record(w,"at-demo-transients",!atTransients().empty());auto notes=atDemoNotes();record(w,"at-demo-notes",!notes.empty()&&std::all_of(notes.begin(),notes.end(),validEditNote));
   dispatchClick({1240,210});record(w,"at-markers",!atMarkers);if(!paintNow())return false;dispatchClick({1161,265});record(w,"at-zoom",atZoom==1&&atWindow()==128);
   if(!paintNow())return false;dispatchClick({1345,360});dragTo({1484,360});record(w,"at-slider",atValues[0]==100);
   auto state=encodeAT();auto expected=juce::JSON::toString(state,true);atReset();record(w,"at-state",restoreAT(state)&&juce::JSON::toString(encodeAT(),true)==expected);
   auto before=trackState();trackClips={};undoTrack.clear();redoTrack.clear();selectedBar=0;record(w,"at-demo-insert",atAdd()&&trackClips[0].customNotes&&trackClips[0].notes==atDemoNotes());record(w,"at-no-overwrite",!atAdd());
   editorDetach();record(w,"at-editor",editorLoadSelectedClip()&&editorCapacity==64&&editorNotes==atDemoNotes());editorDetach();restoreTrack(before);undoTrack.clear();redoTrack.clear();
   juce::MemoryOutputStream bytes;constexpr int count=4096;bytes.write("RIFF",4);bytes.writeInt(36+count*2);bytes.write("WAVEfmt ",8);bytes.writeInt(16);bytes.writeShort(1);bytes.writeShort(1);bytes.writeInt(44100);bytes.writeInt(88200);bytes.writeShort(2);bytes.writeShort(16);bytes.write("data",4);bytes.writeInt(count*2);for(int i=0;i<count;++i)bytes.writeShort(short(12000*std::sin(i*.1)));juce::WavAudioFormat fmt;std::unique_ptr<juce::AudioFormatReader> reader(fmt.createReaderFor(new juce::MemoryInputStream(bytes.getData(),bytes.getDataSize(),true),true));
   record(w,"at-real-waveform",reader&&atAnalyseReader(*reader,"test.wav")&&atRate==44100&&atName=="test.wav"&&*std::max_element(atPeaks.begin(),atPeaks.end())>200);
   record(w,"at-real-no-fake-notes",atDemoNotes().empty()&&!atCanAdd()&&!atAdd());atReset();
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  for(int w:{1157,1542,1928}){
   qaState(14);setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   record(w,"at-demo-rms",std::equal(atRms.begin(),atRms.end(),atPeaks.begin(),[](int r,int p){return r>=0&&r<=p;}));
   auto baseline=atTransients();atValues[1]=100;atValues[0]=0;record(w,"at-transient-threshold",atTransients().size()<=baseline.size());
   atPeaks.fill(0);atRms.fill(0);record(w,"at-silent-transients",atTransients().empty());atReset();
   auto legacy=encodeAT();legacy.getDynamicObject()->removeProperty("rms");record(w,"at-legacy-rms",restoreAT(legacy)&&std::all_of(atRms.begin(),atRms.end(),[](int v){return v==0;}));atReset();
   auto before=juce::JSON::toString(encodeAT(),true);auto invalid=encodeAT();invalid.getDynamicObject()->setProperty("rms",juce::var(juce::Array<juce::var>{1}));record(w,"at-invalid-state",!restoreAT(invalid)&&juce::JSON::toString(encodeAT(),true)==before);
   atChangeZoom(1);atChangeZoom(1);record(w,"at-zoom-bounds",atWindow()==64&&atStart>=0&&atStart+atWindow()<=256);atReset();
   juce::MemoryOutputStream bytes;constexpr int count=4096;bytes.write("RIFF",4);bytes.writeInt(36+count*4);bytes.write("WAVEfmt ",8);bytes.writeInt(16);bytes.writeShort(1);bytes.writeShort(2);bytes.writeInt(48000);bytes.writeInt(192000);bytes.writeShort(4);bytes.writeShort(16);bytes.write("data",4);bytes.writeInt(count*4);for(int i=0;i<count;++i){bytes.writeShort(0);bytes.writeShort(short(16000*std::sin(i*.2)));}juce::WavAudioFormat fmt;std::unique_ptr<juce::AudioFormatReader> reader(fmt.createReaderFor(new juce::MemoryInputStream(bytes.getData(),bytes.getDataSize(),true),true));
   record(w,"at-stereo-import",reader&&atAnalyseReader(*reader,"stereo.wav")&&atRate==48000&&*std::max_element(atPeaks.begin(),atPeaks.end())>400);
   record(w,"at-stereo-rms",*std::max_element(atRms.begin(),atRms.end())>100&&std::equal(atRms.begin(),atRms.end(),atPeaks.begin(),[](int r,int p){return r>=0&&r<=p;}));
   auto saved=encodeAT();auto expected=juce::JSON::toString(saved,true);atReset();record(w,"at-import-state",restoreAT(saved)&&atName=="stereo.wav"&&juce::JSON::toString(encodeAT(),true)==expected);
   record(w,"at-import-no-transcription",atDemoNotes().empty()&&!atCanAdd());atReset();
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  for(int w:{1157,1542,1928}){
   qaState(14);setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   auto tone=[](double hz){std::vector<float> a(340);for(int i=0;i<340;++i)a[size_t(i)]=float(.5*std::sin(6.283185307179586*hz*i/4000));return a;};
   auto e=atEstimatePitch(tone(82.4069),4000);record(w,"at-fundamental-e2",std::abs(e.cents-4000)<25&&e.confidence>=90);
   auto a=atEstimatePitch(tone(55),4000);record(w,"at-fundamental-a1",std::abs(a.cents-3300)<25);
   auto bent=atEstimatePitch(tone(85),4000);record(w,"at-pitch-inflexion",bent.cents>e.cents+30);
   record(w,"at-silent-pitch",atEstimatePitch(std::vector<float>(340,0),4000).cents==0);
   record(w,"at-dc-rejection",atEstimatePitch(std::vector<float>(340,.3f),4000).cents==0);
   atName="test.wav";atHasAnalysis=true;atDuration=2560;for(int i=10;i<50;++i){atPitch[size_t(i)]=4000;atConfidence[size_t(i)]=100;atPitchLevel[size_t(i)]=500;}for(int i=60;i<100;++i){atPitch[size_t(i)]=4300;atConfidence[size_t(i)]=100;atPitchLevel[size_t(i)]=500;}
   auto notes=atDetectedNotes();record(w,"at-segmented-notes",notes.size()==2&&notes[0].start==10&&notes[0].end==50&&notes[1].pitch==43);
   record(w,"at-silence-gap",!atPitchVisible(55));atConfidence[20]=55;record(w,"at-confidence-filter",!atPitchVisible(20));atConfidence[20]=100;
   auto state=encodeAT();auto expected=juce::JSON::toString(state,true);atReset();record(w,"at-pitch-state",restoreAT(state)&&atHasAnalysis&&atPitch[60]==4300&&juce::JSON::toString(encodeAT(),true)==expected);
   auto legacy=encodeAT();legacy.getDynamicObject()->removeProperty("hasAnalysis");record(w,"at-pitch-legacy",restoreAT(legacy)&&!atHasAnalysis&&atDetectedNotes().empty());
   atReset();juce::MemoryOutputStream bytes;constexpr int count=16000;bytes.write("RIFF",4);bytes.writeInt(36+count*2);bytes.write("WAVEfmt ",8);bytes.writeInt(16);bytes.writeShort(1);bytes.writeShort(1);bytes.writeInt(8000);bytes.writeInt(16000);bytes.writeShort(2);bytes.writeShort(16);bytes.write("data",4);bytes.writeInt(count*2);for(int i=0;i<count;++i)bytes.writeShort(short((i<6000||i>9000)?15000*std::sin(6.283185307179586*82.4069*i/8000):0));juce::WavAudioFormat fmt;std::unique_ptr<juce::AudioFormatReader> reader(fmt.createReaderFor(new juce::MemoryInputStream(bytes.getData(),bytes.getDataSize(),true),true));
   record(w,"at-real-pitch-import",reader&&atAnalyseReader(*reader,"bass.wav")&&atHasAnalysis&&std::abs(atPitch[40]-4000)<25&&atPitch[120]==0);
   record(w,"at-real-note-segments",atDetectedNotes().size()==2&&atDetectedNotes()[0].pitch==40&&atDetectedNotes()[1].pitch==40);atReset();
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  for(int w:{1157,1542,1928}){
   qaState(14);setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   auto tone=[](double hz,double harmonic=0.0){std::vector<float> a(480);for(int i=0;i<480;++i){double x=6.283185307179586*hz*i/4000;a[size_t(i)]=float(.45*std::sin(x)+harmonic*std::sin(2*x));}return a;};
   auto low=atEstimatePitch(tone(30.8677),4000);record(w,"at-low-b",std::abs(low.cents-2300)<25&&low.confidence>=90);
   auto high=atEstimatePitch(tone(440),4000);record(w,"at-six-string-high",std::abs(high.cents-6900)<30);
   auto harmonic=atEstimatePitch(tone(55,.8),4000);record(w,"at-harmonic-fundamental",std::abs(harmonic.cents-3300)<25);
   atName="test.wav";atHasAnalysis=true;atDuration=4000;auto oldBpm=bpm,oldBeats=beatsPerBar;bpm=120;beatsPerBar=4;atValues[5]=20;
   for(int i=0;i<64;++i){atPitch[size_t(i)]=4000;atConfidence[size_t(i)]=100;atPitchLevel[size_t(i)]=500;}for(int i=128;i<192;++i){atPitch[size_t(i)]=4300;atConfidence[size_t(i)]=100;atPitchLevel[size_t(i)]=250;}
   atPitch[25]=4100;record(w,"at-isolated-voiced-glitch",atDetectedNotes().size()==2&&atDetectedNotes()[0].pitch==40);
   auto converted=atTransferNotes();record(w,"at-tempo-quantize",atClipBars()==2&&converted.size()==2&&converted[0].start==0&&converted[0].length==8&&converted[1].start==16&&converted[1].length==8);
   atQuant=2;record(w,"at-grid-quantize",atTransferNotes()==converted);
   record(w,"at-preview-timing",std::abs(atPreviewBin(converted.empty()?0:converted.back().start)-128.0)<0.001);
   beatsPerBar=3;record(w,"at-meter-guard",atTransferNotes().empty()&&!atCanAdd());beatsPerBar=4;
   auto savedPitch=atPitch;for(int i=8;i<16;++i)atPitch[size_t(i)]=4300;atQuant=3;record(w,"at-quantization-collision",atTransferNotes().empty()&&!atCanAdd());atPitch=savedPitch;atQuant=2;
   auto before=trackState();trackClips={};undoTrack.clear();redoTrack.clear();selectedBar=0;record(w,"at-import-insert",atAdd()&&trackClips[0].bars==2&&trackClips[0].tempo==120&&trackClips[0].notes==converted);
   record(w,"at-import-no-overwrite",!atAdd());undoArrangement();record(w,"at-import-undo",clipAt(trackClips,0)<0);redoArrangement();record(w,"at-import-redo",trackClips[0].customNotes&&trackClips[0].notes==converted);editorDetach();record(w,"at-import-editor",editorLoadSelectedClip()&&editorCapacity==32&&editorNotes==converted);editorDetach();restoreTrack(before);undoTrack.clear();redoTrack.clear();
   atPitch.fill(0);atConfidence.fill(0);atPitchLevel.fill(0);for(int i=0;i<64;++i){atPitch[size_t(i)]=2300;atConfidence[size_t(i)]=100;atPitchLevel[size_t(i)]=500;}record(w,"at-low-b-no-transpose",atDetectedNotes().size()==1&&atDetectedNotes()[0].pitch==23&&atTransferNotes().empty());
   auto state=encodeAT();atReset();record(w,"at-extended-pitch-state",restoreAT(state)&&atPitch[0]==2300&&atHasAnalysis);atDuration=30000;record(w,"at-long-transfer-guard",atClipBars()==0&&atTransferNotes().empty());bpm=oldBpm;beatsPerBar=oldBeats;atReset();
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  for(int w:{1157,1542,1928}){
   qaState(14);setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   auto tone=[](double hz,double rate,double fundamental,double second){std::vector<float> a(size_t(juce::roundToInt(rate*.120)),0.0f);for(size_t i=0;i<a.size();++i){double x=6.283185307179586*hz*i/rate;a[i]=float(fundamental*std::sin(x)+second*std::sin(2*x));}return a;};
   record(w,"at-five-string-b0",std::abs(atEstimatePitch(tone(30.8677,4410,.45,.8),4410).cents-2300)<25);
   record(w,"at-six-string-c3",std::abs(atEstimatePitch(tone(130.8128,4000,.45,.8),4000).cents-4800)<25);
   record(w,"at-interpolated-high",std::abs(atEstimatePitch(tone(329.6276,4000,.45,.8),4000).cents-6400)<25);
   record(w,"at-silent-estimator",atEstimatePitch(std::vector<float>(480,0.0f),4000).cents==0);
   atName="reattack.wav";atHasAnalysis=true;atDuration=4000;atValues[5]=20;atRms.fill(0);atPitch.fill(0);atConfidence.fill(0);atPitchLevel.fill(0);
   for(int i=0;i<64;++i){atPitch[size_t(i)]=4000;atConfidence[size_t(i)]=100;atPitchLevel[size_t(i)]=500;atRms[size_t(i)]=500;}
   record(w,"at-sustained-note",atDetectedNotes().size()==1&&!atDetectedNotes()[0].reattack);
   atRms[31]=100;atPitchLevel[31]=100;auto notes=atDetectedNotes();record(w,"at-estimated-reattack",notes.size()==2&&notes[0].end==32&&notes[1].start==32&&notes[1].reattack);
   atValues[4]=0;record(w,"at-reattack-disabled",atDetectedNotes().size()==1);atValues[4]=28;
   atPitch[31]=0;atConfidence[31]=0;notes=atDetectedNotes();record(w,"at-unvoiced-not-reattack",notes.size()==2&&!notes[1].reattack);
   if(!paintNow())return false;atReset();
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  for(int w:{1157,1542,1928}){
   qaState(14);setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   atName="articulation.wav";atHasAnalysis=true;atDuration=2560;atValues[5]=20;atRms.fill(0);atPitch.fill(0);atConfidence.fill(0);atPitchLevel.fill(0);
   auto fill=[&](int a,int b,int p){for(int i=a;i<b;++i){atPitch[size_t(i)]=p;atConfidence[size_t(i)]=100;atPitchLevel[size_t(i)]=500;atRms[size_t(i)]=500;}};
   fill(16,96,4000);ATDetectedNote n{16,96,40,false};
   record(w,"at-art-steady",atArticulation(n).kind==ATArt::none);
   for(int i=16;i<96;++i)atPitch[size_t(i)]=4000+juce::roundToInt(35*std::sin(6.283185307179586*(i-16)*.05));
   record(w,"at-art-vibrato",atArticulation(n).kind==ATArt::vibrato);
   fill(16,96,4000);n.reattack=true;record(w,"at-art-repeat",atArticulation(n).kind==ATArt::reattack);n.reattack=false;
   fill(16,40,4000);fill(40,64,4200);for(int i=37;i<43;++i)atPitch[size_t(i)]=4000+(i-37)*40;
   ATDetectedNote next{40,64,42,false};record(w,"at-art-slide-up",atArticulation(next).kind==ATArt::slideUp);
   fill(16,40,4200);fill(40,64,4000);for(int i=37;i<43;++i)atPitch[size_t(i)]=4200-(i-37)*40;
   next.pitch=40;record(w,"at-art-slide-down",atArticulation(next).kind==ATArt::slideDown);
   fill(16,40,4000);fill(40,64,4200);next.pitch=42;record(w,"at-art-link-up",atArticulation(next).kind==ATArt::linkUp);
   fill(16,40,4200);fill(40,64,4000);next.pitch=40;record(w,"at-art-link-down",atArticulation(next).kind==ATArt::linkDown);
   atConfidence[44]=92;record(w,"at-art-score-bounded",atArticulation(next).score==60);
   atPitch[39]=0;atConfidence[39]=0;record(w,"at-art-no-link-across-gap",atArticulation(next).kind==ATArt::none);
   atPitch.fill(0);atConfidence.fill(0);atPitchLevel.fill(0);atRms.fill(0);fill(100,110,4000);atRms[109]=100;ATDetectedNote shortNote{100,110,40,false};
   record(w,"at-art-short-decay",atArticulation(shortNote).kind==ATArt::shortDecay);
   atRms[109]=450;record(w,"at-art-no-fake-mute",atArticulation(shortNote).kind==ATArt::none);
   if(!paintNow())return false;atReset();
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  for(int w:{1157,1542,1928}){
   qaState(14);setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   atName="precision.wav";atHasAnalysis=true;atDuration=2560;atValues[5]=20;atRms.fill(0);atPeaks.fill(0);atPitch.fill(0);atConfidence.fill(0);atPitchLevel.fill(0);
   auto fill=[&](int a,int b,int p){for(int i=a;i<b;++i){atPitch[size_t(i)]=p;atConfidence[size_t(i)]=100;atPitchLevel[size_t(i)]=500;atRms[size_t(i)]=500;atPeaks[size_t(i)]=700;}};
   fill(16,96,4000);ATDetectedNote n{16,96,40,false};
   for(int i=16;i<96;++i)atPitch[size_t(i)]=4000+juce::roundToInt(35*std::sin(6.283185307179586*(i-16)*.05));
   auto vib=atArticulation(n);record(w,"at-precision-vibrato-rate",vib.kind==ATArt::vibrato&&std::abs(vib.rateHz-5.0)<.5);
   record(w,"at-precision-vibrato-depth",vib.excursionCents==70&&vib.durationMs==800);
   for(int i=16;i<96;++i)atPitch[size_t(i)]=4000+juce::roundToInt(35*double(i-16)/80);
   record(w,"at-precision-drift-not-vibrato",atArticulation(n).kind==ATArt::none);
   fill(16,40,4000);fill(40,64,4200);for(int i=37;i<43;++i)atPitch[size_t(i)]=4000+(i-37)*40;
   ATDetectedNote next{40,64,42,false};auto slide=atArticulation(next);record(w,"at-precision-slide-metrics",slide.kind==ATArt::slideUp&&slide.excursionCents==200&&slide.durationMs==50);
   fill(16,40,4000);fill(40,64,4200);atPeaks[39]=450;atPeaks[40]=700;record(w,"at-precision-attack-not-link",atArticulation(next).kind==ATArt::none);
   atPeaks[39]=700;record(w,"at-precision-link-no-attack",atArticulation(next).kind==ATArt::linkUp);
   atPitch.fill(0);atConfidence.fill(0);atPitchLevel.fill(0);atRms.fill(0);atPeaks.fill(0);
   for(int i=80;i<84;++i){atRms[size_t(i)]=100;atPeaks[size_t(i)]=300;}
   auto events=atUnpitchedEvents();record(w,"at-precision-ghost-candidate",events.size()==1&&events[0].start==80&&events[0].end==84&&events[0].score==45);
   record(w,"at-precision-ghost-no-midi",atDetectedNotes().empty()&&atTransferNotes().empty());
   if(!paintNow())return false;
   for(int i=84;i<100;++i){atRms[size_t(i)]=100;atPeaks[size_t(i)]=300;}
   record(w,"at-precision-sustained-noise-rejected",atUnpitchedEvents().empty());
   atReset();
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  for(int w:{1157,1542,1928}){
   qaState(14);setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   atName="edit.wav";atHasAnalysis=true;atDuration=4000;atValues[5]=20;atPitch.fill(0);atConfidence.fill(0);atPitchLevel.fill(0);
   for(int i=16;i<80;++i){atPitch[size_t(i)]=4000;atConfidence[size_t(i)]=100;atPitchLevel[size_t(i)]=500;}
   auto original=atDetectedNotes();auto pitchBefore=atPitch;atBeginEdit();record(w,"at-edit-copy",atEditing&&atEdited==original&&atEdited.size()==1);
   atSelected=0;record(w,"at-edit-pitch",atEditOperation(1)&&atEdited[0].pitch==41&&atPitch==pitchBefore);
   record(w,"at-edit-start",atEditOperation(3)&&atEdited[0].start==17);
   record(w,"at-edit-end",atEditOperation(5)&&atEdited[0].end==81);
   record(w,"at-edit-split",atEditOperation(6)&&atEdited.size()==2&&atEdited[0].end==atEdited[1].start);
   record(w,"at-edit-merge",atEditOperation(7)&&atEdited.size()==1&&atEdited[0].end==81);
   record(w,"at-edit-art",atEditOperation(9)&&atEdited[0].manualArt==1);
   auto edited=atEdited;record(w,"at-edit-delete",atEditOperation(8)&&atEdited.empty());
   atEditHistory(false);record(w,"at-edit-undo",atEdited==edited);atEditHistory(true);record(w,"at-edit-redo",atEdited.empty());atEditHistory(false);
   auto invalid=atEdited;invalid[0].start=-1;record(w,"at-edit-invalid",!atEditApply(invalid,0)&&atEdited==edited);
   auto saved=encodeAT();atReset();record(w,"at-edit-restore",restoreAT(saved)&&atEditing&&atEdited==edited&&atPitch==pitchBefore);
   auto oldBpm=bpm,oldBeats=beatsPerBar;bpm=120;beatsPerBar=4;auto converted=atTransferNotes();record(w,"at-edit-transfer",converted.size()==1&&converted[0].pitch==41);
   bpm=oldBpm;beatsPerBar=oldBeats;atSelected=0;if(!paintNow())return false;atEditClear();record(w,"at-edit-original",atEffectiveNotes()==original&&atPitch==pitchBefore);atReset();
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  for(int w:{1157,1542,1928}){
   qaState(14);setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   atName="professional.wav";atHasAnalysis=true;atDuration=4000;atValues[5]=20;atPitch.fill(0);atConfidence.fill(0);atPitchLevel.fill(0);
   for(int i=16;i<48;++i){atPitch[size_t(i)]=4000;atConfidence[size_t(i)]=100;atPitchLevel[size_t(i)]=500;}for(int i=80;i<112;++i){atPitch[size_t(i)]=4300;atConfidence[size_t(i)]=100;atPitchLevel[size_t(i)]=500;}
   auto original=atDetectedNotes();atBeginEdit();atSelected=0;
   record(w,"at-pro-move",atMoveNote(0,0,4)&&atEdited[0].start==20&&atEdited[0].end==52);
   record(w,"at-pro-resize-right",atMoveNote(0,2,4)&&atEdited[0].end==56);
   record(w,"at-pro-resize-left",atMoveNote(0,1,-2)&&atEdited[0].start==18);
   auto before=atEdited;record(w,"at-pro-collision",!atMoveNote(0,0,70)&&atEdited==before);
   atMulti=true;atSelection={0,1};atSelected=1;record(w,"at-pro-group-pitch",atGroupEdit(1)&&atEdited[0].pitch==41&&atEdited[1].pitch==44);
   record(w,"at-pro-group-art",atSetManualArt(2)&&atEdited[0].manualArt==2&&atEdited[1].manualArt==2);
   atMulti=false;atSelection.clear();atSelected=0;record(w,"at-pro-restore-one",atRestoreOne()&&atEdited[0]==original[0]&&atEdited[1].pitch==44);
   auto edited=atEdited;record(w,"at-pro-original-transaction",atRestoreOriginal()&&atEdited==original);
   atEditHistory(false);record(w,"at-pro-original-undo",atEdited==edited);
   auto saved=encodeAT();atReset();record(w,"at-pro-persistent-history",restoreAT(saved)&&atEdited==edited&&!atEditUndo.empty()&&!atEditRedo.empty());
   atEditHistory(true);record(w,"at-pro-persistent-redo",atEdited==original);
   atSelected=0;if(!paintNow())return false;float x=148+(original[0].start+8)*1034.0f/atWindow();dispatchClick({x,584});dragTo({x+4*1034.0f/atWindow(),584});atFinishDrag();record(w,"at-pro-native-drag",atEdited[0].start==original[0].start+4);
   atReset();
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  for(int w:{1157,1542,1928}){
   qaState(14);setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   atName="integration.wav";atHasAnalysis=true;atDuration=4000;atValues[5]=20;atPitch.fill(0);atConfidence.fill(0);atPitchLevel.fill(0);
   for(int i=16;i<48;++i){atPitch[size_t(i)]=4000;atConfidence[size_t(i)]=100;atPitchLevel[size_t(i)]=500;}for(int i=80;i<112;++i){atPitch[size_t(i)]=4300;atConfidence[size_t(i)]=100;atPitchLevel[size_t(i)]=500;}
   auto original=atDetectedNotes();atBeginEdit();atSelected=0;bool all=true;for(int i=0;i<22;++i){atSetManualArt(i+8);all=all&&atTransferArt(atEdited[0])==i;}record(w,"at-int-all-art-ids",all);
   auto oldBpm=bpm,oldBeats=beatsPerBar;bpm=120;beatsPerBar=4;atSetManualArt(15);auto converted=atTransferNotes();record(w,"at-int-manual-art-transfer",converted.size()==2&&converted[0].art==7&&converted[1].art==0);
   auto priorTrack=trackState();editorDetach();trackClips={};undoTrack.clear();redoTrack.clear();selectedBar=0;record(w,"at-int-song-art",atAdd()&&trackClips[0].notes==converted);record(w,"at-int-editor-art",editorLoadSelectedClip()&&editorNotes==converted);editorDetach();restoreTrack(priorTrack);undoTrack.clear();redoTrack.clear();
   atMulti=true;atSelection={0,1};atSelected=1;auto before=atEdited;record(w,"at-int-group-move",atMoveGroup(0,4)&&atEdited[0].start==20&&atEdited[1].start==84&&atEdited[0].manualArt==15);
   record(w,"at-int-group-resize",atMoveGroup(2,4)&&atEdited[0].end==56&&atEdited[1].end==120);
   auto group=atEdited;record(w,"at-int-group-collision",!atMoveGroup(2,100)&&atEdited==group);
   atToggleCompare();record(w,"at-int-a-original",atEffectiveNotes()==original&&!atCanAdd());atToggleCompare();record(w,"at-int-b-corrected",atEffectiveNotes()==group);
   atStartMarquee({148,571});atUpdateMarquee({700,598});atMarquee=false;record(w,"at-int-marquee",atSelection.size()==2);
   record(w,"at-int-duplicate",atDuplicate()&&atEdited.size()==4&&atEdited[2].manualArt==15);
   auto saved=encodeAT();auto edited=atEdited;atReset();record(w,"at-int-save",restoreAT(saved)&&atEdited==edited&&atEdited[2].manualArt==15);
   bpm=oldBpm;beatsPerBar=oldBeats;if(!paintNow())return false;atReset();
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  for(int w:{1157,1542,1928}){
   qaState(14);setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   atName="qualification.wav";atHasAnalysis=true;atDuration=4000;atValues[5]=20;atPitch.fill(0);atConfidence.fill(0);atPitchLevel.fill(0);atRms.fill(0);
   for(int i=16;i<32;++i){atPitch[size_t(i)]=4000;atConfidence[size_t(i)]=100;atPitchLevel[size_t(i)]=500;}for(int i=96;i<112;++i){atPitch[size_t(i)]=4300;atConfidence[size_t(i)]=100;atPitchLevel[size_t(i)]=250;}
   auto original=atDetectedNotes();atBeginEdit();atSelected=0;record(w,"at-qual-original-identity",original.size()==2&&original[0].origin==17&&original[1].origin==97&&original[0].vel==90&&original[1].vel==64);
   atSetManualArt(15);record(w,"at-qual-move-properties",atMoveNote(0,0,24)&&atEdited[0].vel==90&&atEdited[0].origin==17&&atEdited[0].manualArt==15);
   auto oldBpm=bpm,oldBeats=beatsPerBar;bpm=120;beatsPerBar=4;auto converted=atTransferNotes();record(w,"at-qual-transfer-velocity",converted.size()==2&&converted[0].vel==90&&converted[0].art==7);
   record(w,"at-qual-velocity-single",atChangeVelocity(10)&&atEdited[0].vel==100);
   atMulti=true;atSelection={0,1};atSelected=1;record(w,"at-qual-velocity-group",atChangeVelocity(5)&&atEdited[0].vel==105&&atEdited[1].vel==69);
   atMulti=false;atSelection.clear();atSelected=0;record(w,"at-qual-duplicate-properties",atDuplicate()&&atEdited.size()==3&&atEdited[1].vel==105&&atEdited[1].origin==17&&atEdited[1].manualArt==15);
   auto edited=atEdited;atEditHistory(false);record(w,"at-qual-undo-duplicate",atEdited.size()==2&&atEdited[0].vel==105);atEditHistory(true);record(w,"at-qual-redo-duplicate",atEdited==edited);
   atSelected=0;record(w,"at-qual-origin-restore",atRestoreOne()&&atEdited[0]==original[0]);
   auto saved=encodeAT();edited=atEdited;atReset();record(w,"at-qual-roundtrip",restoreAT(saved)&&atEdited==edited&&!atEditUndo.empty());
   auto invalid=saved;auto bad=atEdited;bad[0].vel=128;invalid.getDynamicObject()->setProperty("editedNotes",atEncodeNotes(bad));record(w,"at-qual-invalid-state",!restoreAT(invalid)&&atEdited==edited);
   atToggleCompare();record(w,"at-qual-a-readonly",atEffectiveNotes()==original&&!atChangeVelocity(1)&&!atCanAdd());atToggleCompare();
   atSelected=0;bool all=true;for(int i=0;i<22;++i){atSetManualArt(i+8);auto notes=atTransferNotes();all=all&&!notes.empty()&&notes[0].art==i;}record(w,"at-qual-native-art-roundtrip",all);
   bpm=oldBpm;beatsPerBar=oldBeats;if(!paintNow())return false;atReset();
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  for(int w:{1157,1542,1928}){
   qaState(16);setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   auto original=atDetectedNotes();auto edited=atEdited;record(w,"at-final-corrected-snapshot",atEditing&&atEdited.size()==2&&atEdited[0].manualArt==23);
   auto oldBpm=bpm,oldBeats=beatsPerBar;bpm=120;beatsPerBar=4;bool all=true;for(int a=0;a<22;++a){atSelected=0;atSetManualArt(a+8);auto converted=atTransferNotes();ATNotes restored;all=all&&converted.size()==2&&converted[0].art==a&&atDecodeEdited(atEncodeEdited(),restored)&&restored==atEdited;}record(w,"at-final-all-native-art-state",all);
   atMulti=true;atSelection={0,1};atSelected=1;auto group=atEdited;bool repeated=true;for(int i=0;i<80;++i){bool ok=atChangeVelocity((i%2)==0?1:-1);repeated=repeated&&ok;}record(w,"at-final-80-group-edits",repeated&&atEdited==group);
   record(w,"at-final-history-64-cap",atEditUndo.size()==64);
   for(int i=0;i<64;++i)atEditHistory(false);for(int i=0;i<64;++i)atEditHistory(true);record(w,"at-final-128-history-steps",atEdited==group&&atEditRedo.empty());
   atMulti=true;atSelection={0,1};atSelected=1;auto before=atEdited;record(w,"at-final-invalid-group-atomic",!atMoveGroup(0,256)&&atEdited==before&&atEditRedo.empty());
   record(w,"at-final-group-delete",atEditOperation(8)&&atEdited.empty());atEditHistory(false);record(w,"at-final-group-delete-undo",atEdited==before);
   atSelected=0;atMulti=false;atSelection.clear();atChangeVelocity(1000);record(w,"at-final-velocity-max",atEdited[0].vel==127);atChangeVelocity(-1000);record(w,"at-final-velocity-min",atEdited[0].vel==1);
   std::vector<ATNotes> denseHistory;ATNotes dense;for(int i=0;i<256;++i)dense.push_back({i,i+1,40,false,8,90,i+1});for(int i=0;i<70;++i)atEditPush(denseHistory,dense);record(w,"at-final-history-4096-cap",denseHistory.size()==16);
   std::vector<ATNotes> decoded;record(w,"at-final-dense-history-roundtrip",atDecodeHistory(atEncodeHistory(denseHistory),decoded)&&decoded==denseHistory);
   auto saved=encodeAT();auto prior=atEdited;auto bad=juce::JSON::parse(juce::JSON::toString(saved));bad.getDynamicObject()->removeProperty("editedNotes");record(w,"at-final-orphan-history-rejected",!restoreAT(bad)&&atEdited==prior);
   qaState(17);if(!paintNow())return false;record(w,"at-final-original-snapshot",atCompareOriginal&&atEffectiveNotes()==atDetectedNotes()&&!atCanAdd());bpm=oldBpm;beatsPerBar=oldBeats;atReset();
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  for(int w:{1157,1542,1928}){
   qaState(14);setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   atName="certification.wav";atHasAnalysis=true;atDuration=8000;atValues[5]=20;atPitch.fill(0);atConfidence.fill(0);atPitchLevel.fill(0);atPeaks.fill(0);atRms.fill(0);
   for(int i=8;i<16;++i){atPitch[size_t(i)]=4000;atConfidence[size_t(i)]=100;atPitchLevel[size_t(i)]=500;atPeaks[size_t(i)]=600;atRms[size_t(i)]=400;}
   for(int i=24;i<32;++i){atPitch[size_t(i)]=4300;atConfidence[size_t(i)]=100;atPitchLevel[size_t(i)]=250;atPeaks[size_t(i)]=400;atRms[size_t(i)]=200;}
   auto original=atDetectedNotes();atBeginEdit();atSelected=0;atSetManualArt(15);atSelected=1;atSetManualArt(23);atMulti=true;atSelection={0,1};atSelected=1;auto pair=atEdited;
   bool copiesOk=true;for(int i=0;i<5;++i){bool ok=atDuplicate();copiesOk=copiesOk&&ok;}record(w,"at-cert-multiple-duplications",copiesOk&&atEdited.size()==12);
   bool props=atEdited.size()==12;for(size_t i=0;i<atEdited.size();++i){auto n=atEdited[i],src=pair[i%2];props=props&&n.pitch==src.pitch&&n.vel==src.vel&&n.manualArt==src.manualArt&&n.origin==src.origin&&n.end-n.start==src.end-src.start;}record(w,"at-cert-duplicate-properties",props);
   auto many=atEdited;atMulti=false;atSelection.clear();atSelected=2;record(w,"at-cert-origin-collision-atomic",!atRestoreOne()&&atEdited==many);
   atMulti=true;atSelection={0,1};atSelected=1;auto before=atEdited;record(w,"at-cert-group-collision-atomic",!atMoveGroup(0,24)&&atEdited==before);
   bool endurance=true;for(int i=0;i<256;++i){bool ok=atChangeVelocity(i%2==0?1:-1);endurance=endurance&&ok;}record(w,"at-cert-256-group-edits",endurance&&atEdited==many);
   for(int i=0;i<64;++i)atEditHistory(false);for(int i=0;i<64;++i)atEditHistory(true);record(w,"at-cert-endurance-history",atEdited==many&&atEditRedo.empty());
   auto state=encodeAT();atReset();record(w,"at-cert-new-save",restoreAT(state)&&atEdited==many&&atEditUndo.size()==64);
   auto legacy=juce::JSON::parse(juce::JSON::toString(state));juce::Array<juce::var> legacyRows;for(const auto& n:pair){juce::Array<juce::var> row;row.add(n.start);row.add(n.end);row.add(n.pitch);row.add(n.reattack?1:0);row.add(n.manualArt);legacyRows.add(juce::var(row));}auto* legacyObject=legacy.getDynamicObject();legacyObject->setProperty("editedNotes",juce::var(legacyRows));legacyObject->removeProperty("editUndo");legacyObject->removeProperty("editRedo");
   record(w,"at-cert-legacy-save",restoreAT(legacy)&&atEdited.size()==2&&atEdited[0].vel==pair[0].vel&&atEdited[0].origin==0&&atEdited[0].manualArt==15);
   atSelected=0;record(w,"at-cert-legacy-restore",atRestoreOne()&&atEdited[0]==original[0]);
   auto oldBpm=bpm,oldBeats=beatsPerBar;bpm=120;beatsPerBar=4;bool artOk=true;for(int a=0;a<22;++a){atSelected=0;atSetManualArt(a+8);auto converted=atTransferNotes();auto priorTrack=trackState();editorDetach();trackClips={};undoTrack.clear();redoTrack.clear();selectedBar=0;bool ok=converted.size()==2&&converted[0].art==a&&atAdd()&&trackClips[0].notes==converted&&editorLoadSelectedClip()&&editorNotes==converted;artOk=artOk&&ok;editorDetach();restoreTrack(priorTrack);undoTrack.clear();redoTrack.clear();}record(w,"at-cert-all-art-song-editor",artOk);
   auto current=atEdited;atToggleCompare();record(w,"at-cert-compare-write-block",!atDuplicate()&&!atSetManualArt(8)&&!atCanAdd()&&atEdited==current);atToggleCompare();
   atMulti=true;atSelection={0};atSelected=0;bool split=atEditOperation(6);record(w,"at-cert-selection-after-split",split&&atTargets()==std::vector<int>{0}&&atEdited.size()==3);
   bpm=oldBpm;beatsPerBar=oldBeats;if(!paintNow())return false;atReset();
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  // Actual imported PCM -> corrections -> stored clip -> editor, in both builds.
  for(int w:{1157,1542,1928}){
   qaState(14);setSize(w,juce::roundToInt(w*960.0/1542.0));if(!paintNow())return false;
   const auto priorTrack=trackState();const int oldBpm=bpm,oldBeats=beatsPerBar;
   bpm=120;beatsPerBar=4;editorDetach();trackClips={};undoTrack.clear();redoTrack.clear();selectedBar=0;atReset();
   juce::MemoryOutputStream bytes;constexpr int rate=16000,count=rate*4;
   bytes.write("RIFF",4);bytes.writeInt(36+count*2);bytes.write("WAVEfmt ",8);bytes.writeInt(16);bytes.writeShort(1);bytes.writeShort(1);bytes.writeInt(rate);bytes.writeInt(rate*2);bytes.writeShort(2);bytes.writeShort(16);bytes.write("data",4);bytes.writeInt(count*2);
   for(int i=0;i<count;++i){const int pos=i% (rate*2);const bool voiced=pos>=rate/4&&pos<rate*5/4;const double hz=i<rate*2?82.406889:97.998859;const int local=pos-rate/4;const double env=voiced?juce::jlimit(0.0,1.0,juce::jmin(local/(rate*.005),(rate-local)/(rate*.008))):0.0;bytes.writeShort(short(12000*env*std::sin(6.283185307179586*hz*i/rate)));}
   juce::TemporaryFile file(".wav");const bool imported=file.getFile().replaceWithData(bytes.getData(),bytes.getDataSize())&&atImport(file.getFile());
   record(w,"at-e2e-default-wav",imported&&atHasAnalysis&&atRate==rate&&atDuration==4000);
   auto original=atDetectedNotes();const auto bins=atPitch;const bool two=original.size()==2&&original[0].pitch==40&&original[1].pitch==43;
   record(w,"at-e2e-detected-pitches",two);
#ifdef LIBERTY_AT_HYBRID_PREVIEW
   record(w,"hd-import-ready",imported&&atHdReady&&qaHdTimeline.length()==at_timeline::Tick(count)*256&&qaHdTimeline.rate()==rate);
   record(w,"hd-import-provenance",two&&qaHdTimeline.source().size()==2&&qaHdTimeline.source()[0].pitch==40&&qaHdTimeline.source()[1].pitch==43);
   const auto beforeHd=qaHdTimeline.current();const bool hdChanged=qaHdTimeline.drag(0,at_timeline::Timeline::Edge::move,rate*256/100);
   const auto hdSaved=qaHdTimeline.save();auto project=captureUi();
   record(w,"hd-import-edit",hdChanged&&qaHdTimeline.current()!=beforeHd&&atDetectedNotes()==original);
   atReset();restoreUi(project);
   record(w,"hd-project-roundtrip",atHdReady&&qaHdTimeline.save()==hdSaved&&atDetectedNotes()==original);
   record(w,"hd-project-history",atHdReady&&qaHdTimeline.step(false)&&qaHdTimeline.current()==beforeHd&&qaHdTimeline.step(true)&&qaHdTimeline.save()==hdSaved);
   auto legacy=juce::JSON::parse(project);legacy.getDynamicObject()->removeProperty("audioTrackerHD");restoreUi(juce::JSON::toString(legacy,true));
   record(w,"hd-legacy-project",!atHdReady&&atDetectedNotes()==original);
   restoreUi(project);record(w,"hd-restore-again",atHdReady&&qaHdTimeline.save()==hdSaved);
   auto corrupt=juce::JSON::parse(project);auto hd=corrupt.getProperty("audioTrackerHD",juce::var());hd.getDynamicObject()->setProperty("name","mismatch.wav");
   restoreUi(juce::JSON::toString(corrupt,true));
   record(w,"hd-invalid-project-safe",!atHdReady&&atDetectedNotes()==original&&atNotice.isNotEmpty());
   restoreUi(project);atHdOpen=true;atQuant=0;selectedBar=0;qaHdOriginal=false;
   const auto baseline=atHdTransferNotes();auto shifted=qaHdTimeline.current();
   shifted[0].start+=rate*256/8;shifted[0].end+=rate*256/8;
   const bool shiftedOk=qaHdCommit(shifted);const auto hdMidi=atHdTransferNotes();
   record(w,"hd-corrected-quantization",shiftedOk&&baseline.size()==2&&hdMidi.size()==2&&hdMidi[0].start==baseline[0].start+1&&hdMidi[1]==baseline[1]);
   qaHdOriginal=true;record(w,"hd-transfer-a-lock",!atHdCanAdd()&&!atHdAdd());qaHdOriginal=false;
   beatsPerBar=3;record(w,"hd-transfer-meter-lock",!atHdCanAdd()&&!atHdAdd());beatsPerBar=4;
   if(!paintNow())return false;
   dispatchClick({1340,555});
   const bool hdAdded=trackClips[0].customNotes&&trackClips[0].notes==hdMidi&&!hdMidi.empty();
   record(w,"hd-transfer-native-button",hdAdded);
   record(w,"hd-transfer-no-overwrite",hdAdded&&!atHdCanAdd()&&!atHdAdd()&&trackClips[0].notes==hdMidi);
   record(w,"hd-transfer-editor",hdAdded&&editorLoadSelectedClip()&&editorNotes==hdMidi);
   editorDetach();undoArrangement();record(w,"hd-transfer-arrangement-undo",hdAdded&&clipAt(trackClips,0)<0);
   redoArrangement();record(w,"hd-transfer-arrangement-redo",hdAdded&&trackClips[0].notes==hdMidi);
   auto hdProject=captureUi();const auto finalHD=qaHdTimeline.save();atReset();restoreUi(hdProject);
   record(w,"hd-transfer-project",atHdReady&&qaHdTimeline.save()==finalHD&&trackClips[0].notes==hdMidi&&atDetectedNotes()==original);
   editorDetach();trackClips={};undoTrack.clear();redoTrack.clear();selectedBar=0;atHdOpen=false;
#endif
   atBeginEdit();atSelected=0;record(w,"at-e2e-edit-copy",two&&atEditing&&atEdited==original);
   const bool pitchChanged=two&&atEditOperation(1);record(w,"at-e2e-pitch-correction",pitchChanged&&atEdited.size()==2&&atEdited[0].pitch==41&&atPitch==bins);
   const bool velocityChanged=pitchChanged&&atChangeVelocity(-5);record(w,"at-e2e-velocity",velocityChanged&&atEdited[0].vel==juce::jlimit(1,127,original[0].vel-5));
   const bool artChanged=velocityChanged&&atSetManualArt(23);const auto corrected=atEdited;record(w,"at-e2e-articulation",artChanged&&atTransferArt(corrected[0])==15);
   atEditHistory(false);record(w,"at-e2e-correction-undo",artChanged&&atEdited.size()==2&&atEdited[0].manualArt!=23);
   atEditHistory(true);record(w,"at-e2e-correction-redo",artChanged&&atEdited==corrected);
   auto state=encodeAT();atReset();const bool restored=restoreAT(state);record(w,"at-e2e-state-restore",restored&&atEdited==corrected&&atPitch==bins&&!atEditUndo.empty());
   atToggleCompare();record(w,"at-e2e-ab-readonly",restored&&atEffectiveNotes()==original&&!atCanAdd()&&!atSetManualArt(8));atToggleCompare();
   atQuant=0;auto converted=atTransferNotes();record(w,"at-e2e-midi-notes",converted.size()==2&&converted[0].pitch==41&&converted[0].art==15&&converted[0].vel==corrected[0].vel&&converted[1].pitch==43);
   const bool added=atAdd();record(w,"at-e2e-song-track",added&&trackClips[0].customNotes&&trackClips[0].notes==converted&&!atAdd());
   const bool loaded=added&&editorLoadSelectedClip();record(w,"at-e2e-editor",loaded&&editorNotes==converted);editorDetach();
   undoArrangement();record(w,"at-e2e-song-undo",added&&clipAt(trackClips,0)<0);
   redoArrangement();record(w,"at-e2e-song-redo",added&&trackClips[0].notes==converted);
#ifdef LIBERTY_AT_HYBRID_PREVIEW
   atReset();const bool denseImported=atImport(file.getFile(),atDefaultImportMode,true);
   const auto denseSource=qaHdTimeline.source();
   record(w,"hd-dense-import",denseImported&&atHdReady&&atHdOpen&&atHdFrames==768&&qaHdTimeline.length()==at_timeline::Tick(count)*256);
   record(w,"hd-dense-pitches",std::any_of(denseSource.begin(),denseSource.end(),[](const auto& n){return n.pitch==40;})&&std::any_of(denseSource.begin(),denseSource.end(),[](const auto& n){return n.pitch==43;}));
   record(w,"hd-dense-overview",atDetectedNotes()==original&&atPitch==bins&&atDuration==4000);
   record(w,"hd-dense-valid",at_timeline::Timeline::valid(denseSource,qaHdTimeline.length())&&qaHdTimeline.current()==denseSource);
   // Transfer real imported HD notes after splitting a long note. Keep the
   // original analysis and arrangement intact for the rest of the fixture.
   const auto beforeSplit=qaHdTimeline.save();const auto beforeArrangement=trackClips;
   editorDetach();trackClips={};undoTrack.clear();redoTrack.clear();selectedBar=0;atQuant=0;
   bool splitOk=false;if(!denseSource.empty()){const auto& n=denseSource.front();splitOk=qaHdSplitAt(n.start+(n.end-n.start)/2);}
   const auto splitMidi=atHdTransferNotes();const bool splitAdded=splitOk&&atHdAdd();
   record(w,"hd-dense-split-song",splitAdded&&!splitMidi.empty()&&splitMidi.size()==denseSource.size()+1&&trackClips[0].notes==splitMidi);
   record(w,"hd-dense-split-editor",splitAdded&&editorLoadSelectedClip()&&editorNotes==splitMidi);
   editorDetach();undoArrangement();record(w,"hd-dense-split-arrangement-undo",splitAdded&&clipAt(trackClips,0)<0);
   redoArrangement();record(w,"hd-dense-split-arrangement-redo",splitAdded&&trackClips[0].notes==splitMidi);
   editorDetach();trackClips=beforeArrangement;undoTrack.clear();redoTrack.clear();selectedBar=0;qaHdTimeline.restore(beforeSplit);qaHdSelected=-1;
   record(w,"hd-dense-frame-budget",atDenseBlockCount(30*rate,rate)*256==5120);
   auto denseProject=captureUi();auto denseSaved=qaHdTimeline.save();atReset();restoreUi(denseProject);
   record(w,"hd-dense-project",atHdReady&&atHdFrames==768&&qaHdTimeline.save()==denseSaved&&atDetectedNotes()==original);
   auto badDense=juce::JSON::parse(denseProject);badDense.getProperty("audioTrackerHD",juce::var()).getDynamicObject()->setProperty("frames",5376);restoreUi(juce::JSON::toString(badDense,true));
   record(w,"hd-dense-invalid-frames",!atHdReady&&atDetectedNotes()==original&&atNotice.isNotEmpty());
   // Real generated WAV inputs: diagnostic only, never assert an unmeasured recall target.
   for(int ms:{25,50,75,100,150,175,200,275,300}){
    juce::MemoryOutputStream shortBytes;constexpr int sr=16000,total=sr;
    shortBytes.write("RIFF",4);shortBytes.writeInt(36+total*2);shortBytes.write("WAVEfmt ",8);shortBytes.writeInt(16);shortBytes.writeShort(1);shortBytes.writeShort(1);shortBytes.writeInt(sr);shortBytes.writeInt(sr*2);shortBytes.writeShort(2);shortBytes.writeShort(16);shortBytes.write("data",4);shortBytes.writeInt(total*2);
    const int expectedPitch=ms>200?23:ms>100?33:45;const int duration=ms>200?ms-200:ms>100?ms-100:ms;
    const int shortStart=sr/4,shortEnd=shortStart+duration*sr/1000;
    for(int i=0;i<total;++i){
     const bool on=i>=shortStart&&i<shortEnd;const int j=i-shortStart;
     const double env=on?juce::jlimit(0.0,1.0,juce::jmin((j+1)/(sr*.004),(shortEnd-i)/(sr*.006))):0.0;
     shortBytes.writeShort(short(12000*env*std::sin(6.283185307179586*(440.0*std::pow(2.0,(expectedPitch-69)/12.0))*j/sr)));
    }
    juce::TemporaryFile shortFile(".wav");atReset();
    const bool ok=shortFile.getFile().replaceWithData(shortBytes.getData(),shortBytes.getDataSize())&&atImport(shortFile.getFile(),atDefaultImportMode,true);
    const auto& found=qaHdTimeline.source();const bool valid=ok&&atHdReady&&atHdOpen&&atHdFrames==256&&at_timeline::Timeline::valid(found,qaHdTimeline.length());
    const bool heard=std::any_of(found.begin(),found.end(),[&](const auto& n){return n.pitch==expectedPitch;});
    juce::Logger::writeToLog("HD_SHORT_NOTE_DIAGNOSTIC ms="+juce::String(ms)+" pitch45="+juce::String(heard?1:0)+" notes="+juce::String(int(found.size())));
    const auto shortProject=captureUi();const auto shortState=qaHdTimeline.save();atReset();restoreUi(shortProject);
    record(w,"hd-short-"+juce::String(duration)+"-pitch"+juce::String(expectedPitch)+(heard?"-detected":"-missed"),valid&&atHdReady&&qaHdTimeline.save()==shortState);
    const auto baseline=qaHdTimeline.source();atReset();
    const bool recovered=atImport(shortFile.getFile(),atDefaultImportMode,true,true);
    const auto after=qaHdTimeline.source();const bool foundPitch=std::any_of(after.begin(),after.end(),[&](const auto& n){return n.pitch==expectedPitch;});
    const bool preserved=std::all_of(baseline.begin(),baseline.end(),[&](const auto& n){return std::any_of(after.begin(),after.end(),[&](const auto& m){return n.start==m.start&&n.end==m.end&&n.pitch==m.pitch&&n.velocity==m.velocity;});});
    record(w,"hd-short-recovery-"+juce::String(duration)+"-pitch"+juce::String(expectedPitch)+(foundPitch?"-detected":"-missed"),recovered&&atHdReady&&atHdOpen&&preserved&&at_timeline::Timeline::valid(after,qaHdTimeline.length()));
    const auto recoveredState=qaHdTimeline.save();auto recoveredProject=captureUi();const int recoveredCount=atHdRecovered;
    record(w,"hd-recovery-mode-"+juce::String(ms),atHdRecoveryMode&&recoveredCount>=0&&size_t(recoveredCount)==after.size()-baseline.size());
    atReset();restoreUi(recoveredProject);
    record(w,"hd-short-recovery-state-"+juce::String(duration)+"-pitch"+juce::String(expectedPitch),atHdReady&&qaHdTimeline.save()==recoveredState&&atHdRecoveryMode&&atHdRecovered==recoveredCount);
    auto invalid=juce::JSON::parse(recoveredProject);invalid.getProperty("audioTrackerHD",juce::var()).getDynamicObject()->setProperty("recovered",1025);
    restoreUi(juce::JSON::toString(invalid,true));
    record(w,"hd-recovery-invalid-"+juce::String(ms),!atHdReady&&atHasAnalysis&&atNotice.isNotEmpty());
    auto legacy=juce::JSON::parse(recoveredProject);auto* legacyHd=legacy.getProperty("audioTrackerHD",juce::var()).getDynamicObject();
    legacyHd->removeProperty("recoveryMode");legacyHd->removeProperty("recovered");restoreUi(juce::JSON::toString(legacy,true));
    record(w,"hd-recovery-legacy-"+juce::String(ms),atHdReady&&!atHdRecoveryMode&&atHdRecovered==0&&qaHdTimeline.save()==recoveredState);
   }
#endif
   editorDetach();restoreTrack(priorTrack);undoTrack.clear();redoTrack.clear();bpm=oldBpm;beatsPerBar=oldBeats;atReset();
  }
  // Native HD editor projection exercise. The existing production tracker
  // is deliberately untouched; this separate qualification view uses the model.
  for(int w:{1157,1542,1928}){
   qaState(14);setSize(w,juce::roundToInt(w*960.0/1542.0));
   qaHdSnapshot=true;qaHdSetup(false);if(!paintNow())return false;
   auto prior=qaHdTimeline.current();const auto tick=prior[0].start+(prior[0].end-prior[0].start)/2;
   auto view=qaHdTimeline.viewport(qaHdZoom,qaHdCentre);
   const float x=148.0f+float(at_timeline::Timeline::toPixel(tick,view,1034));
   dispatchClick({x,390});record(w,"hd-native-selection",qaHdSelected==0);
   dispatchClick({1020,255});record(w,"hd-native-zoom",qaHdZoom==1&&qaHdTimeline.current()==prior);
   if(!paintNow())return false;
   dispatchClick({1230,330});record(w,"hd-native-move",qaHdTimeline.current()[0].start==prior[0].start+qaHdStep());
   if(!paintNow())return false;
   dispatchClick({1230,375});record(w,"hd-native-resize",qaHdTimeline.current()[0].end==prior[0].end+2*qaHdStep());
   auto corrected=qaHdTimeline.current();
   if(!paintNow())return false;
   dispatchClick({1230,420});record(w,"hd-native-undo",qaHdTimeline.current()[0].end==prior[0].end+qaHdStep());
   if(!paintNow())return false;
   dispatchClick({1230,465});record(w,"hd-native-redo",qaHdTimeline.current()==corrected);
   if(!paintNow())return false;
   dispatchClick({1230,510});record(w,"hd-native-original",qaHdOriginal&&qaHdTimeline.current()==corrected);
   if(!paintNow())return false;
   dispatchClick({1230,330});record(w,"hd-native-original-write-block",qaHdTimeline.current()==corrected);
   dispatchClick({1230,510});record(w,"hd-native-corrected",!qaHdOriginal);
   at_timeline::Timeline restored;record(w,"hd-native-state",restored.restore(qaHdTimeline.save())&&restored.current()==corrected&&restored.source()==prior);
   record(w,"hd-native-nonoverlap",at_timeline::Timeline::valid(corrected,qaHdTimeline.length()));
   record(w,"hd-native-paint",paintNow());
   qaHdSetup(false);if(!paintNow())return false;
   using T=at_timeline::Timeline;const auto initial=qaHdTimeline.current();
   const auto full=qaHdTimeline.viewport(qaHdZoom,qaHdCentre);
   auto px=[&](at_timeline::Tick t){return 148.0f+float(T::toPixel(t,full,1034));};
   const float dx=1034.0f/32;
   const float centre=px((initial[0].start+initial[0].end)/2);
   auto delta=[&](float a,float b){return T::fromPixel(b-148,full,1034)-T::fromPixel(a-148,full,1034);};
   dispatchClick({centre,390});dragTo({centre+dx/2,390});dragTo({centre+dx,390});
   record(w,"hd-drag-preview",qaHdDragging&&qaHdCandidateValid&&qaHdTimeline.current()==initial&&qaHdCandidate[0].start==initial[0].start+delta(centre,centre+dx));
   qaHdFinish({centre+dx,390});auto moved=qaHdTimeline.current();
   record(w,"hd-drag-move",!qaHdDragging&&moved[0].start==initial[0].start+delta(centre,centre+dx)&&moved[0].end-moved[0].start==initial[0].end-initial[0].start);
   record(w,"hd-drag-one-undo",qaHdTimeline.step(false)&&qaHdTimeline.current()==initial&&!qaHdTimeline.step(false));
   record(w,"hd-drag-redo",qaHdTimeline.step(true)&&qaHdTimeline.current()==moved);
   if(!paintNow())return false;
   float left=px(moved[0].start)+2;
   dispatchClick({left,390});dragTo({left-dx,390});qaHdFinish({left-dx,390});
   auto resized=qaHdTimeline.current();
   record(w,"hd-drag-start",resized[0].start==moved[0].start+delta(left,left-dx)&&resized[0].end==moved[0].end);
   if(!paintNow())return false;
   float right=px(resized[0].end)-2;
   dispatchClick({right,390});dragTo({right+dx/2,390});qaHdFinish({right+dx/2,390});
   auto extended=qaHdTimeline.current();
   record(w,"hd-drag-end",extended[0].end==resized[0].end+delta(right,right+dx/2)&&extended[0].start==resized[0].start);
   if(!paintNow())return false;
   right=px(extended[0].end)-2;auto savedHD=qaHdTimeline.save();
   dispatchClick({right,390});dragTo({right+3*dx,390});
   record(w,"hd-drag-collision-preview",qaHdDragging&&!qaHdCandidateValid);
   qaHdFinish({right+3*dx,390});record(w,"hd-drag-collision-veto",qaHdTimeline.save()==savedHD);
   qaHdOriginal=true;if(!paintNow())return false;
   dispatchClick({centre,390});dragTo({centre+dx,390});qaHdFinish({centre+dx,390});
   record(w,"hd-drag-original-lock",!qaHdDragging&&qaHdTimeline.save()==savedHD);
   qaHdOriginal=false;if(!paintNow())return false;
   const float mid=px((extended[0].start+extended[0].end)/2);
   dispatchClick({mid,390});qaHdFinish({mid,390});
   record(w,"hd-drag-noop",qaHdTimeline.save()==savedHD);
   for(int z=0;z<=8;++z){
    qaHdSetup(false);qaHdZoom=z;const auto base=qaHdTimeline.current();
    qaHdCentre=(base[0].start+base[0].end)/2;const auto v=qaHdTimeline.viewport(z,qaHdCentre);
    const float startX=148.0f+float(T::toPixel(qaHdCentre,v,1034));const float endX=startX+1034.0f/32;
    const auto d=T::fromPixel(endX-148,v,1034)-T::fromPixel(startX-148,v,1034);
    if(!paintNow())return false;
    dispatchClick({startX,390});dragTo({endX,390});qaHdFinish({endX,390});
    const auto editedHD=qaHdTimeline.current();
    record(w,"hd-drag-zoom-"+juce::String(z),d>0&&editedHD[0].start==base[0].start+d&&editedHD[0].end==base[0].end+d&&qaHdTimeline.source()==base&&qaHdTimeline.step(false)&&qaHdTimeline.current()==base);
   }
   qaHdSetup(false);qaHdSelected=0;if(!paintNow())return false;
   const auto originalSplit=qaHdTimeline.source();const auto splitTick=originalSplit[0].start+(originalSplit[0].end-originalSplit[0].start)/2;
   dispatchClick({250,590});const auto splitNotes=qaHdTimeline.current();
   record(w,"hd-manual-split",splitNotes.size()==originalSplit.size()+1&&splitNotes[0].end==splitTick&&splitNotes[1].start==splitTick&&splitNotes[0].origin==splitNotes[1].origin&&qaHdTimeline.source()==originalSplit);
   const bool splitUndo=qaHdTimeline.step(false)&&qaHdTimeline.current()==originalSplit;
   record(w,"hd-manual-split-history",splitUndo&&qaHdTimeline.step(true)&&qaHdTimeline.current()==splitNotes);
   qaHdOriginal=true;record(w,"hd-manual-split-a-lock",!qaHdSplitMiddle()&&qaHdTimeline.current()==splitNotes);qaHdOriginal=false;
   for(int z:{0,2,8}){
    qaHdSetup(false);const auto base=qaHdTimeline.current();qaHdZoom=z;qaHdCentre=base[0].start+(base[0].end-base[0].start)/3;
    const auto v=qaHdTimeline.viewport(z,qaHdCentre);const float x=148.0f+float(T::toPixel(qaHdCentre,v,1034));
    const auto cut=T::fromPixel(x-148,v,1034);
    if(!paintNow())return false;dispatchClick({500,590});const bool armed=qaHdSplitArmed;
    dispatchClick({x,390});const auto parts=qaHdTimeline.current();
    record(w,"hd-click-split-"+juce::String(z),armed&&!qaHdSplitArmed&&parts.size()==base.size()+1&&parts[0].end==cut&&parts[1].start==cut&&parts[0].origin==parts[1].origin&&qaHdTimeline.source()==base);
    record(w,"hd-click-split-history-"+juce::String(z),qaHdTimeline.step(false)&&qaHdTimeline.current()==base&&qaHdTimeline.step(true)&&qaHdTimeline.current()==parts);
    auto state=qaHdTimeline.save();at_timeline::Timeline restored;
    record(w,"hd-click-split-save-"+juce::String(z),restored.restore(state)&&restored.current()==parts&&restored.source()==base);
   }
   qaHdSetup(false);const auto stable=qaHdTimeline.save();
   if(!paintNow())return false;dispatchClick({500,590});dispatchClick({149,390});
   record(w,"hd-click-split-empty",!qaHdSplitArmed&&qaHdTimeline.save()==stable);
   if(!paintNow())return false;dispatchClick({500,590});if(!paintNow())return false;dispatchClick({500,590});
   record(w,"hd-click-split-cancel",!qaHdSplitArmed&&qaHdTimeline.save()==stable);
   std::vector<T::MidiNote> midi;qaHdSelected=0;const bool split=qaHdSplitMiddle();
   record(w,"hd-split-midi",split&&qaHdTimeline.quantize(120,4,1,midi)&&midi.size()==4&&midi[0].pitch==midi[1].pitch&&midi[0].start+midi[0].length<=midi[1].start);
   // Exercise actual hit regions and all new corrections at every scale.
   qaHdSetup(false);qaHdSelected=0;const auto beforeAdjust=qaHdTimeline.current();
   if(!paintNow())return false;dispatchClick({390,633});
   record(w,"hd-adjust-pitch-up",qaHdTimeline.current()[0].pitch==beforeAdjust[0].pitch+1&&qaHdTimeline.source()==beforeAdjust);
   if(!paintNow())return false;dispatchClick({225,633});
   record(w,"hd-adjust-pitch-down",qaHdTimeline.current()==beforeAdjust);
   if(!paintNow())return false;dispatchClick({735,633});
   record(w,"hd-adjust-velocity-up",qaHdTimeline.current()[0].velocity==beforeAdjust[0].velocity+5);
   if(!paintNow())return false;dispatchClick({565,633});
   record(w,"hd-adjust-velocity-down",qaHdTimeline.current()==beforeAdjust);
   if(!paintNow())return false;dispatchClick({900,633});
   const auto movedBack=qaHdTimeline.current();
   record(w,"hd-adjust-move-back",movedBack[0].start==beforeAdjust[0].start-qaHdStep()&&movedBack[0].end==beforeAdjust[0].end-qaHdStep());
   if(!paintNow())return false;dispatchClick({1090,633});
   const auto shortened=qaHdTimeline.current();
   record(w,"hd-adjust-shorten",shortened[0].start==movedBack[0].start&&shortened[0].end==movedBack[0].end-qaHdStep());
   record(w,"hd-adjust-history",qaHdTimeline.step(false)&&qaHdTimeline.current()==movedBack&&qaHdTimeline.step(true)&&qaHdTimeline.current()==shortened);
   const auto adjustedState=qaHdTimeline.save();T adjustedRestored;
   record(w,"hd-adjust-roundtrip",adjustedRestored.restore(adjustedState)&&adjustedRestored.current()==shortened&&adjustedRestored.source()==beforeAdjust);
   qaHdOriginal=true;record(w,"hd-adjust-a-lock",!qaHdAdjust(1,0,0,0)&&qaHdTimeline.save()==adjustedState);qaHdOriginal=false;
   record(w,"hd-adjust-invalid",!qaHdAdjust(-100,0,0,0)&&!qaHdAdjust(0,100,0,0)&&!qaHdAdjust(0,0,-1000,0)&&!qaHdAdjust(0,0,0,-1000)&&qaHdTimeline.save()==adjustedState);
   // A deep note is visible in HD, but four-string MIDI export is explicit
   // and blocked until the user intentionally changes its pitch.
   qaHdSetup(false);auto low=qaHdTimeline.current();low[0].pitch=23;
   const bool lowReady=qaHdTimeline.reset(qaHdTimeline.length(),low,qaHdTimeline.rate());qaHdSelected=0;
   std::vector<T::MidiNote> deepMidi;
   record(w,"hd-deep-midi-veto",lowReady&&!qaHdTimeline.quantize(120,4,1,deepMidi)&&deepMidi.empty());
   const bool manual=qaHdAdjust(5,0,0,0);
   record(w,"hd-deep-manual-correction",manual&&qaHdTimeline.source()==low&&qaHdTimeline.current()[0].pitch==28&&qaHdTimeline.quantize(120,4,1,deepMidi)&&!deepMidi.empty()&&deepMidi[0].pitch==28);
   qaHdSetup(false);const auto originalNav=qaHdTimeline.source();
   if(!paintNow())return false;dispatchClick({1090,292});
   record(w,"hd-nav-first",qaHdSelected==0&&qaHdTimeline.current()==originalNav);
   if(!paintNow())return false;dispatchClick({1090,292});
   record(w,"hd-nav-next",qaHdSelected==1&&qaHdCentre==originalNav[1].start+(originalNav[1].end-originalNav[1].start)/2);
   if(!paintNow())return false;dispatchClick({930,292});
   record(w,"hd-nav-prev",qaHdSelected==0&&!qaHdNavigate(-1));
   if(!paintNow())return false;dispatchClick({740,590});
   auto deleted=originalNav;deleted.erase(deleted.begin());
   record(w,"hd-delete-native",qaHdSelected==-1&&qaHdTimeline.current()==deleted&&qaHdTimeline.source()==originalNav);
   record(w,"hd-delete-history",qaHdTimeline.step(false)&&qaHdTimeline.current()==originalNav&&qaHdTimeline.step(true)&&qaHdTimeline.current()==deleted);
   if(!paintNow())return false;dispatchClick({1020,590});
   record(w,"hd-restore-native",qaHdTimeline.current()==originalNav&&qaHdSelected==-1);
   record(w,"hd-restore-history",qaHdTimeline.step(false)&&qaHdTimeline.current()==deleted&&qaHdTimeline.step(true)&&qaHdTimeline.current()==originalNav);
   qaHdSelected=0;qaHdOriginal=true;const auto stableNav=qaHdTimeline.save();
   record(w,"hd-nav-a-lock",!qaHdDeleteSelected()&&!qaHdNavigate(1)&&!qaHdRestoreSource()&&qaHdTimeline.save()==stableNav);qaHdOriginal=false;
   qaHdSetup(false);qaHdSelected=0;const auto originalArt=qaHdTimeline.source();
   const bool artSet=qaHdSetArt(15);std::vector<T::MidiNote> artMidi;
   record(w,"hd-manual-art",artSet&&qaHdTimeline.current()[0].manualArt==15&&qaHdTimeline.source()==originalArt);
   record(w,"hd-art-midi",qaHdTimeline.quantize(120,4,1,artMidi)&&artMidi[0].art==15);
   const auto artState=qaHdTimeline.save();T artRestored;
   record(w,"hd-art-state",artRestored.restore(artState)&&artRestored.current()==qaHdTimeline.current());
   record(w,"hd-art-history",qaHdTimeline.step(false)&&qaHdTimeline.current()==originalArt&&qaHdTimeline.step(true)&&qaHdTimeline.current()[0].manualArt==15);
   record(w,"hd-art-invalid",!qaHdSetArt(22)&&!qaHdSetArt(-2)&&qaHdTimeline.save()==artState);
   qaHdOriginal=true;record(w,"hd-art-a-lock",!qaHdSetArt(0)&&qaHdTimeline.save()==artState);qaHdOriginal=false;
   record(w,"hd-art-clear",qaHdSetArt(-1)&&qaHdTimeline.current()==originalArt);
   qaHdSetup(false);qaHdSelected=0;bool allArts=true;
   for(int art=0;art<22;++art){std::vector<T::MidiNote> mapped;allArts=qaHdSetArt(art)&&qaHdTimeline.quantize(120,4,1,mapped)&&!mapped.empty()&&mapped[0].art==art&&allArts;}
   record(w,"hd-all-articulations",allArts);
   qaHdSetup(false);qaHdSelected=0;const auto beforeArmed=qaHdTimeline.save();qaHdSplitArmed=true;
   record(w,"hd-armed-adjust-veto",!qaHdAdjust(1,0,0,0)&&qaHdTimeline.save()==beforeArmed);
   qaHdSplitArmed=false;
   record(w,"hd-disarmed-adjust",qaHdAdjust(1,0,0,0)&&qaHdTimeline.current()[0].pitch==qaHdTimeline.source()[0].pitch+1);
   qaHdSnapshot=false;
  }
  qaState(0);setSize(1542,960);selectedBar=0;hover={-100,-100};
  // G4.5 adds three, G4.6 six mandatory MIDI checks at each of three widths.
  // G5.11 adds four mandatory expanded-groove checks at each of three widths.
  // Keep the exact-count guard in both configurations.
  #ifdef LIBERTY_AT_HYBRID_PREVIEW
  return checks==1938&&failures==0;
#else
  return checks==1692&&failures==0;
#endif
 }

#endif
private:
 UiStateStore& uiStore; uint64_t uiRevision=0;
 ToneSettings toneSettings{};int toneDrag=-1;R toneDragBounds{};
 MixerSettings mixerSettings{};int mixDrag=-1;R mixDragBounds{};
 int& mixValue(int index){if(index<3)return mixerSettings.level[index];if(index<6)return mixerSettings.pan[index-3];if(index==6)return mixerSettings.master;return mixerSettings.fx;}
 void mixSet(int index,R bounds,float x){
  mixValue(index)=juce::roundToInt(100.f*juce::jlimit(0.f,1.f,(x-bounds.getX())/bounds.getWidth()));
  uiStore.mixerWord.store(mixerSettings.pack(),std::memory_order_release);repaint();
 }
 void mixSlider(juce::Graphics& g,int index,R r,const juce::String& name){
  const int v=mixValue(index);juce::String text=juce::String(v)+" %";
  if(index>=3&&index<6)text=v==50?"C":v<50?"G "+juce::String((50-v)*2):"D "+juce::String((v-50)*2);
  if(index<3||index==6)text=v==0?"-inf dB":juce::String(20.*std::log10(v/80.),1)+" dB";
  label(g,name,{r.getX(),r.getY(),r.getWidth()-86,26},15,ink);
  label(g,text,{r.getRight()-86,r.getY(),86,26},14,copper,true,juce::Justification::centredRight);
  R track(r.getX(),r.getY()+32,r.getWidth(),12);box(g,track,bg,border,4);g.setColour(copper);g.fillRoundedRectangle(track.withWidth(track.getWidth()*v/100.f),3);
  g.setColour(ink);g.fillEllipse(track.getX()+track.getWidth()*v/100.f-5,track.getY()-3,10,18);
  hit(track.expanded(5,10),[this,index,track]{mixDrag=index;mixDragBounds=track;mixSet(index,track,hover.x);});
 }
 void mixMeter(juce::Graphics& g,R r,float peak){
  box(g,r,bg,border,4);g.setColour(peak>=.98f?copper:ice);g.fillRoundedRectangle(r.withWidth(r.getWidth()*juce::jlimit(0.f,1.f,peak)),3);
 }

 void toneSet(int index,R bounds,float x){
  toneSettings.value[std::size_t(index)]=juce::roundToInt(100.f*juce::jlimit(0.f,1.f,(x-bounds.getX())/bounds.getWidth()));
  uiStore.toneWord.store(toneSettings.pack(),std::memory_order_release);repaint();
 }
 void toneSlider(juce::Graphics& g,int index,R r,const juce::String& name){
  const int v=toneSettings.value[std::size_t(index)];label(g,name,{r.getX(),r.getY(),r.getWidth()-80,27},15,ink);
  juce::String display=juce::String(v)+" %";
  if(index==liberty::bass::tone::bass||index==liberty::bass::tone::mid||index==liberty::bass::tone::treble||index==liberty::bass::tone::output){
   const float d=(v-50)*(index==liberty::bass::tone::output?.24f:.18f);
   display=(d>0?juce::String("+"):juce::String())+juce::String(d,1)+" dB";
  }
  label(g,display,{r.getRight()-85,r.getY(),85,27},14,copper,true,juce::Justification::centredRight);
  R track(r.getX(),r.getY()+35,r.getWidth(),13);
  box(g,track,bg,border,4);g.setColour(copper);g.fillRoundedRectangle(track.withWidth(track.getWidth()*v/100.f),3);
  g.setColour(ink);g.fillEllipse(track.getX()+track.getWidth()*v/100.f-5,track.getY()-3,10,19);
  hit(track.expanded(5,12),[this,index,track]{toneDrag=index;toneDragBounds=track;toneSet(index,track,hover.x);});
 }
 void tonePanel(juce::Graphics& g,bool mixer){
  using namespace liberty::bass::tone;
  box(g,{20,138,1500,550});label(g,mixer?"MIXEUR":u("AMPLI & EFFETS"),{44,153,800,43},25,ink,true);
  button(g,{1320,154,176,35},toneSettings.enabled?"AMPLI ACTIF":"AMPLI OFF",toneSettings.enabled,[this]{toneSettings.enabled=!toneSettings.enabled;});
  label(g,u("Presets sonores"),{44,205,170,28},14,copper,true);
  const char* names[]={"DI neutre","Studio clair","Chaleur vintage","Slap moderne","Rock saturé"};
  for(int i=0;i<5;++i)button(g,{230.f+235.f*i,201,220,37},u(names[i]),toneSettings.pack()==ToneSettings::preset(i).pack()&&(!mixer||mixerSettings.pack()==MixerSettings::preset(i).pack()),[this,i,mixer]{toneSettings=ToneSettings::preset(i);if(mixer)mixerSettings=MixerSettings::preset(i);});
  if(mixer){
   const char* tracks[]={ "MIDI hôte","Piano roll","Préécoute" };
   for(int i=0;i<3;++i){
    const float x=44.f+366.f*i;
    box(g,{x,262,346,393});label(g,u(tracks[i]),{x+16,275,314,35},19,ink,true);
    mixSlider(g,i,{x+18,337,310,55},u("Volume"));
    mixSlider(g,i+3,{x+18,422,310,55},u("Panoramique"));
    mixMeter(g,{x+18,510,310,20},float(uiStore.mixerPeak[i].load(std::memory_order_relaxed))/10000.f);
    button(g,{x+18,560,144,40},"MUTE",(mixerSettings.mute&(1u<<i))!=0,[this,i]{mixerSettings.mute^=1u<<i;});
    button(g,{x+178,560,150,40},"SOLO",(mixerSettings.solo&(1u<<i))!=0,[this,i]{mixerSettings.solo^=1u<<i;});
   }
   const float x=1142;box(g,{x,262,354,393});label(g,"MASTER",{x+16,275,320,35},19,ink,true);
   mixSlider(g,6,{x+18,325,318,55},u("Volume master"));
   mixMeter(g,{x+18,390,318,17},float(uiStore.tonePeak.load(std::memory_order_relaxed))/10000.f);
   label(g,u("Ambiance stéréo — routage"),{x+18,418,318,25},14,copper,true);
   const char* routes[]={"Off","Avant ampli","Après ampli","Parallèle"};
   for(int i=0;i<4;++i)button(g,{x+18+(i%2)*160.f,450+(i/2)*37.f,152,32},u(routes[i]),mixerSettings.route==i,[this,i]{mixerSettings.route=i;});
   mixSlider(g,7,{x+18,531,318,45},u("Dosage ambiance"));
   button(g,{x+18,605,318,34},u("Ampli et effets"),false,[this]{setTab(6);});
  }else{
   const char* amps[]={"Clair","Lampe","Saturé"};const char* cabinets[]={"Sans enceinte","1 × 15","4 × 10","8 × 10"};
   label(g,u("Ampli modélisé"),{44,263,165,30},15,copper,true);
   for(int i=0;i<3;++i)button(g,{220.f+205.f*i,258,191,37},u(amps[i]),toneSettings.amp==i,[this,i]{toneSettings.amp=i;toneSettings.enabled=true;});
   label(g,u("Enceinte modélisée"),{44,313,165,30},15,copper,true);
   for(int i=0;i<4;++i)button(g,{220.f+205.f*i,308,191,37},u(cabinets[i]),toneSettings.cab==i,[this,i]{toneSettings.cab=i;toneSettings.enabled=true;});
   label(g,u("Modèles de filtres, sans réponse impulsionnelle mesurée"),{1060,313,435,30},12,muted);
   const char* controls[]={"Drive","Graves","Médiums","Aigus","Compression","Mélange DI / ampli","Sortie"};
   for(int i=0;i<count;++i){const float x=44.f+(i%4)*365.f,y=397.f+(i/4)*112.f;toneSlider(g,i,{x,y,330,60},u(controls[i]));}
   button(g,{1139,514,330,42},u("Écouter la note sélectionnée"),false,[this]{uiStore.audition(note,100,art);});
  }
 }

 juce::String captureUi() const {
  auto object=std::make_unique<juce::DynamicObject>();
  object->setProperty("schema",1);object->setProperty("preset",preset);object->setProperty("articulation",art);if(songUsesActiveArt)object->setProperty("songUsesActiveArt",true);
  object->setProperty("string",stringIndex);object->setProperty("fret",fret);object->setProperty("velocity",velocity);
  object->setProperty("bpm",bpm);object->setProperty("beats",beatsPerBar);object->setProperty("mode",mode);
  object->setProperty("collapsed",collapsed);object->setProperty("follow",follow);object->setProperty("loop",loop);
  juce::Array<juce::var> vals,favs,rec,sections,clips,chords;
  for(float v:values)vals.add(juce::var(double(v)));for(bool v:favourites)favs.add(juce::var(v));for(int v:recent)rec.add(juce::var(v));
  for(const auto& v:sectionNames)sections.add(juce::var(v));for(int i=0;i<4;++i){const auto& c=trackClips[size_t(i*4)];clips.add(juce::var(c.bars==4?c.name:juce::String()));}for(const auto& v:chordNames)chords.add(juce::var(v));
  object->setProperty("tone",encodeTone(toneSettings));object->setProperty("mixer",encodeMixer(mixerSettings));
  object->setProperty("values",juce::var(vals));object->setProperty("favourites",juce::var(favs));object->setProperty("recent",juce::var(rec));
  object->setProperty("sections",juce::var(sections));object->setProperty("clips",juce::var(clips));object->setProperty("trackClips",juce::var(serializeClips()));object->setProperty("chords",juce::var(chords));
  juce::Array<juce::var> gf;for(bool v:grooveFavourites)gf.add(juce::var(v));object->setProperty("grooveFavourites",juce::var(gf));
  object->setProperty("audioTracker",encodeAT());object->setProperty("drumsKeys",encodeDK());object->setProperty("editorNotes",juce::var(serializeEditorNotes()));object->setProperty("editorCapacity",editorCapacity);if(editorMeter!=0)object->setProperty("editorMeter",editorMeter);if(editorBoundBar>=0&&editorBoundBar<16)object->setProperty("editorBinding",encodeClip(editorBoundBar,editorBoundClip));
#ifdef LIBERTY_AT_HYBRID_PREVIEW
  if(atHdReady&&!qaHdSnapshot)object->setProperty("audioTrackerHD",atHdEncode());
#endif
  if(editorMidiHasState())object->setProperty("editorMidi",editorMidiEncode());
  return juce::JSON::toString(juce::var(object.release()),true);
 }
 void restoreUi(const juce::String& json){
  auto root=juce::JSON::parse(json);auto* o=root.getDynamicObject();if(!o||int(o->getProperty("schema"))!=1)return;
  stopLocal();editorLiveArmed=false;editorAutomationClear();editorProfile={};editorExportHumanize=false;editorAutomationView=editorProfileView=false;
  auto number=[&](const char* name,int current,int lo,int hi){const auto v=o->getProperty(name);return v.isInt()||v.isInt64()?juce::jlimit(lo,hi,int(v)):current;};
  auto flag=[&](const char* name,bool current){const auto v=o->getProperty(name);return v.isBool()?bool(v):current;};
  toneSettings=decodeTone(o->getProperty("tone"));mixerSettings=decodeMixer(o->getProperty("mixer"));
  preset=number("preset",preset,0,6);art=number("articulation",art,0,21);songUsesActiveArt=flag("songUsesActiveArt",false);
  selectFret(number("string",stringIndex,0,3),number("fret",fret,0,21));velocity=number("velocity",velocity,1,127);
  bpm=number("bpm",bpm,40,240);beatsPerBar=number("beats",beatsPerBar,3,4);mode=number("mode",mode,0,1);
  collapsed=flag("collapsed",collapsed);follow=flag("follow",follow);loop=flag("loop",loop);
  auto vals=o->getProperty("values");if(auto* a=vals.getArray();a&&a->size()==int(values.size()))for(int i=0;i<a->size();++i){auto v=a->getReference(i);if(v.isDouble()||v.isInt()||v.isInt64()){double d=double(v);if(std::isfinite(d))values[size_t(i)]=float(juce::jlimit(0.0,1.0,d));}}
  auto favs=o->getProperty("favourites");if(auto* a=favs.getArray();a&&a->size()==int(favourites.size()))for(int i=0;i<a->size();++i)if(a->getReference(i).isBool())favourites[size_t(i)]=bool(a->getReference(i));
  auto rec=o->getProperty("recent");if(auto* a=rec.getArray();a&&a->size()<=7){recent.clear();for(const auto& v:*a){int n=int(v);if(v.isInt()&&n>=0&&n<7&&std::find(recent.begin(),recent.end(),n)==recent.end())recent.push_back(n);}if(recent.empty())recent.push_back(preset);}
  auto strings=[&](const char* name,auto& target){auto data=o->getProperty(name);if(auto* a=data.getArray();a&&a->size()==int(target.size()))for(int i=0;i<a->size();++i)if(a->getReference(i).isString())target[size_t(i)]=a->getReference(i).toString().substring(0,80);};
  strings("sections",sectionNames);if(o->hasProperty("trackClips")){restoreClips(o->getProperty("trackClips"));}else migrateLegacyClips(o->getProperty("clips"));strings("chords",chordNames);
  auto gf=o->getProperty("grooveFavourites");if(auto* a=gf.getArray();a&&(a->size()==9||a->size()==grooveCount)){grooveFavourites.fill(false);for(int i=0;i<a->size();++i)if(a->getReference(i).isBool())grooveFavourites[size_t(i)]=bool(a->getReference(i));}refreshGrooveSelection();groovePlaying=false;
  if(o->hasProperty("editorNotes")){int meter=number("editorMeter",0,0,2),spb=meter==0?16:12;int cap=number("editorCapacity",4*spb,24,128);if(cap==2*spb||cap==4*spb||cap==8*spb){auto old=editorCapacity,oldMeter=editorMeter;editorCapacity=cap;editorMeter=meter;if(!restoreEditorNotes(o->getProperty("editorNotes"))){editorCapacity=old;editorMeter=oldMeter;}}}editorStart=editorH=editorV=0;editorTop=52;editorMulti=false;editorSelection.clear();editorUndo.clear();editorRedo.clear();editorDragging=false;editorDragIndex=-1;editorDetach();editorLinkNotice.clear();if(o->hasProperty("editorBinding"))restoreEditorBinding(o->getProperty("editorBinding"));
  if(o->hasProperty("editorMidi")&&!editorMidiRestore(o->getProperty("editorMidi")))editorExportNotice=u("État MIDI invalide : paramètres neutres restaurés.");
  editorLiveRestoreArm();
  const bool trackerRestored=o->hasProperty("audioTracker")&&restoreAT(o->getProperty("audioTracker"));
  if(!o->hasProperty("audioTracker"))atReset();atPlaying=false;atSlider=-1;
#ifdef LIBERTY_AT_HYBRID_PREVIEW
  atHdClear();
  if(o->hasProperty("audioTrackerHD")&&(!trackerRestored||!atHdRestore(o->getProperty("audioTrackerHD"))))atNotice=u("État HD incompatible · analyse classique conservée si valide.");
#else
  juce::ignoreUnused(trackerRestored);
#endif
  if(o->hasProperty("drumsKeys"))restoreDK(o->getProperty("drumsKeys"));dkPlaying=false;dkSlider=-1;
  undoTrack.clear();redoTrack.clear();play=false;beatPosition=0;activeDrag=-1;allArts=false;closePresets();repaint();
 }
 void syncUi(){auto state=uiStore.read();if(state.second==uiRevision)return;uiRevision=state.second;if(state.first.isNotEmpty())restoreUi(state.first);}
 void publishUi(){
  if((localKind==1&&!play)||(localKind==2&&!groovePlaying)||(localKind==3&&!dkPlaying)||(localKind==4&&!atPlaying))stopLocal();
  editorLiveCheck();const auto next=captureUi();
  if(editorMidiHasState()&&next.getNumBytesAsUTF8()>524288){
   const auto previous=uiStore.read();uiRevision=previous.second;if(previous.first.isNotEmpty())restoreUi(previous.first);
   editorExportNotice=u("Limite de sauvegarde atteinte : modification refusée.");repaint();return;
  }
  if(!uiStore.publish(next,uiRevision))syncUi();
  uiStore.bassArt.store(art,std::memory_order_release);uiStore.songArtOverride.store(songUsesActiveArt?art:-1,std::memory_order_release);
  uiStore.setNoiseMix(values[8],values[9]);
  uiStore.toneWord.store(toneSettings.pack(),std::memory_order_release);
  uiStore.mixerWord.store(mixerSettings.pack(),std::memory_order_release);
 }
 struct Hit{R r;std::function<void()> fn;};struct Drag{R r;int index;};
 std::vector<Hit> hits;std::vector<Drag> dragZones;
 static constexpr std::array<const char*,9> tabs={"BASS","GROOVES","ÉDITEUR","DRUMS & KEYS","AUDIO TRACKER","MIXEUR","EFFETS","BIBLIOTHÈQUES","RÉGLAGES"};
 static constexpr std::array<const char*,22> arts={"Jeu aux doigts","Médiator","Slap","Pop","Palm mute","Notes fantômes","Notes mortes","Hammer-on","Pull-off","Legato","Slide montant","Slide descendant","Slide long","Slide court","Harmoniques","Vibrato","Bend","Sustain","Staccato","Notes étouffées","Relâchement","Bruit de frette"};
 static constexpr std::array<float,13> defaults={.75f,.68f,.82f,.62f,.14f,.21f,.70f,.25f,.30f,.50f,.20f,.62f,.62f};
 std::array<float,13> values=defaults;
 juce::Point<float> hover{-100,-100};
 static constexpr std::array<const char*,7> presets={"Classic Fingerstyle","Studio Pick","Pocket Slap","Motown Mute","Modern Studio","Velvet Neck","Night Shift"};
 static constexpr std::array<int,7> presetArt={0,1,2,4,0,0,1};
 std::array<bool,7> favourites{};
 std::vector<int> recent{0};
 bool onlyRecent=false;
 int preset=0,pendingPreset=0;
 int techniqueFilter=-1;
 bool presetOpen=false,onlyFavourites=false;
 std::unique_ptr<juce::FileChooser> artworkChooser;
 void selectSongArt(int i){art=juce::jlimit(0,21,i);songUsesActiveArt=true;}
 void selectPreset(int i){preset=(i+int(presets.size()))%int(presets.size());selectSongArt(presetArt[size_t(preset)]);recent.erase(std::remove(recent.begin(),recent.end(),preset),recent.end());recent.insert(recent.begin(),preset);}
 void resetPresetFilters(){onlyFavourites=false;onlyRecent=false;techniqueFilter=-1;genreFilter=-1;search.clear();repaint();}
 void openPresets(){pendingPreset=preset;resetPresetFilters();presetOpen=true;groovePlaying=false;updateGrooveSearch();search.setVisible(true);resized();}
 void closePresets(){presetOpen=false;search.setVisible(false);updateGrooveSearch();}
 juce::TextEditor search;
 int genreFilter=-1;
 static constexpr std::array<const char*,5> genres={"Soul","Rock","Funk","Pop","Jazz"};
 static constexpr std::array<int,7> presetGenre={0,1,2,0,3,4,1};
 bool visiblePreset(int i) const{return (!onlyRecent||std::find(recent.begin(),recent.end(),i)!=recent.end())&&(!onlyFavourites||favourites[size_t(i)])&&(techniqueFilter<0||presetArt[size_t(i)]==techniqueFilter)&&(genreFilter<0||presetGenre[size_t(i)]==genreFilter)&&(search.getText().isEmpty()||u(presets[size_t(i)]).containsIgnoreCase(search.getText()));}
 void chooseFilter(bool genre){juce::PopupMenu m;m.addItem(1,genre?u("Tous les genres"):u("Toutes les techniques"),true,genre?genreFilter<0:techniqueFilter<0);
  static constexpr int techniques[]={0,1,2,4};
  if(genre){for(int i=0;i<int(genres.size());++i)m.addItem(i+2,u(genres[size_t(i)]),true,genreFilter==i);}
  else for(int i=0;i<4;++i)m.addItem(i+2,u(arts[size_t(techniques[i])]),true,techniqueFilter==techniques[i]);
  m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this),[safe=juce::Component::SafePointer<FoundationEditor>(this),genre](int result){if(safe==nullptr||result==0)return;if(genre)safe->genreFilter=result-2;else {static constexpr int ts[]={0,1,2,4};safe->techniqueFilter=result==1?-1:ts[result-2];}safe->repaint();});
 }
 void movePending(int delta){for(int n=1;n<=int(presets.size());++n){int i=(pendingPreset+delta*n+int(presets.size())*2)%int(presets.size());if(visiblePreset(i)){pendingPreset=i;return;}}}
 void importArtwork(){artworkChooser=std::make_unique<juce::FileChooser>(u("Choisir le visuel Style"),juce::File(),"*.png;*.jpg;*.jpeg");artworkChooser->launchAsync(juce::FileBrowserComponent::openMode|juce::FileBrowserComponent::canSelectFiles,[safe=juce::Component::SafePointer<FoundationEditor>(this)](const juce::FileChooser& f){if(safe!=nullptr){auto img=juce::ImageFileFormat::loadFrom(f.getResult());if(img.isValid()){safe->artwork=img;safe->prepareArtwork();auto dest=juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("Liberty Music Software/LA BASSE/StyleArtwork.png");if(dest.getParentDirectory().createDirectory().wasOk()){juce::MemoryOutputStream bytes;juce::PNGImageFormat png;if(png.writeImageToStream(img,bytes))dest.replaceWithData(bytes.getData(),bytes.getDataSize());}safe->repaint();}}});}
 int tab=0,art=0,mode=0,note=45,stringIndex=1,fret=12,velocity=96,activeDrag=-1,bpm=108;
 bool collapsed=false,allArts=false,follow=true,loop=true,play=false,songUsesActiveArt=false;
 double beatPosition=0;
 int localKind=0;unsigned localGeneration=0;
 int beatsPerBar=4,selectedBar=0;
 std::array<juce::String,4> sectionNames={ "Intro","Couplet","Refrain","" };
 struct EditNote {int start=0,length=1,pitch=40,vel=96,art=0,string=0;bool operator==(const EditNote&)const=default;};
 using EditNotes=std::vector<EditNote>;
 struct TrackClip {
  juce::String name;int bars=0,groove=-1,variation=0,swing=16,human=12,tempo=108;
  bool customNotes=false;EditNotes notes{};juce::String uid=bars>0?juce::Uuid().toString():juce::String();
  int meter=0;
  int stepsPerBar()const{return meter==0?16:12;}
  int capacity()const{return bars*stepsPerBar();}
  juce::String meterLabel()const{return meter==0?"4/4":meter==1?"3/4":"6/8";}
  bool operator==(const TrackClip&) const = default;
 };
 using ClipArray=std::array<TrackClip,16>;
#ifdef STYLE_UI_QA
 ClipArray qaSavedClips{};bool qaClipSnapshot=false;
#endif
 ClipArray trackClips=[] {ClipArray a{};a[0]={"Late Night",4};a[4]={"Pocket Motif",4};a[8]={"Open Lines",4};return a;}();
 static int clipAt(const ClipArray& clips,int bar){if(bar<0||bar>=16)return -1;for(int i=0;i<=bar;++i)if(clips[size_t(i)].bars>0&&i+clips[size_t(i)].bars>bar)return i;return -1;}
 static bool canPlaceClip(const ClipArray& clips,int start,int length){
  if(start<0||start>=16||(length!=2&&length!=4&&length!=8)||start+length>16)return false;
  for(int i=0;i<16;++i){const auto& c=clips[size_t(i)];if(i!=start&&c.bars>0&&i<start+length&&start<i+c.bars)return false;}return true;
 }
 bool putClip(int start,const TrackClip& clip){
  if(!canPlaceClip(trackClips,start,clip.bars)||clip.meter<0||clip.meter>2||(clip.meter!=0&&(!clip.customNotes||clip.groove!=-1))||clip.notes.size()>256||!std::all_of(clip.notes.begin(),clip.notes.end(),[&](const EditNote& n){return validEditNote(n)&&n.start+n.length<=clip.capacity();}))return false;
  if(trackClips[size_t(start)]==clip)return true;
  auto next=clip;if(next.uid.isEmpty())next.uid=juce::Uuid().toString();
  pushTrack(undoTrack);redoTrack.clear();trackClips[size_t(start)]=next;repaint();return true;
 }
 void removeClip(int bar){int start=clipAt(trackClips,bar);if(start<0)return;pushTrack(undoTrack);redoTrack.clear();trackClips[size_t(start)]={};repaint();}
 void migrateLegacyClips(const juce::var& legacy){if(auto* a=legacy.getArray();a&&a->size()==4){ClipArray next{};for(int i=0;i<4;++i){auto v=a->getReference(i);if(v.isString()&&v.toString().isNotEmpty())next[size_t(i*4)]={v.toString().substring(0,80),4};}trackClips=next;}}
 static juce::var encodeClip(int start,const TrackClip& c){
  auto o=std::make_unique<juce::DynamicObject>();o->setProperty("start",start);o->setProperty("name",c.name);o->setProperty("uid",c.uid);o->setProperty("bars",c.bars);o->setProperty("groove",c.groove);o->setProperty("variation",c.variation);o->setProperty("swing",c.swing);o->setProperty("human",c.human);o->setProperty("tempo",c.tempo);if(c.meter!=0)o->setProperty("meter",c.meter);if(c.customNotes)o->setProperty("notes",juce::var(encodeEditNotes(c.notes)));return juce::var(o.release());
 }
 juce::Array<juce::var> serializeClips() const {juce::Array<juce::var> out;for(int i=0;i<16;++i)if(trackClips[size_t(i)].bars)out.add(encodeClip(i,trackClips[size_t(i)]));return out;}
 bool restoreClips(const juce::var& data){
  auto* a=data.getArray();if(!a||a->size()>8)return false;ClipArray next{};
  for(const auto& entry:*a){auto* o=entry.getDynamicObject();if(!o)return false;
   auto n=[&](const char* key,int lo,int hi,int& dst){auto v=o->getProperty(key);if(!v.isInt()&&!v.isInt64())return false;auto x=static_cast<juce::int64>(v);if(x<lo||x>hi)return false;dst=int(x);return true;};
   int start=0;TrackClip c;auto name=o->getProperty("name");if(!name.isString())return false;c.name=name.toString().substring(0,80);
   if(c.name.isEmpty()||!n("start",0,15,start)||!n("bars",2,8,c.bars)||!n("groove",-1,grooveCount-1,c.groove)||!n("variation",0,2,c.variation)||!n("swing",0,100,c.swing)||!n("human",0,100,c.human)||!n("tempo",40,240,c.tempo)||next[size_t(start)].bars||!canPlaceClip(next,start,c.bars))return false;
   if(c.groove>=0&&(c.name!=u(grooveBank[size_t(c.groove)].name)||c.bars!=grooveBank[size_t(c.groove)].bars))return false;
   if(o->hasProperty("meter")&&!n("meter",0,2,c.meter))return false;
   if(o->hasProperty("notes")){if(!decodeEditNotes(o->getProperty("notes"),c.notes,c.capacity()))return false;c.customNotes=true;}if(c.meter!=0&&(!c.customNotes||c.groove!=-1))return false;
   if(o->hasProperty("uid")){auto id=o->getProperty("uid");if(!id.isString())return false;c.uid=id.toString().toLowerCase();if(c.uid.length()!=32||!c.uid.containsOnly("0123456789abcdef"))return false;}else c.uid=juce::Uuid().toString();
   for(const auto& existing:next)if(existing.bars&&existing.uid==c.uid)return false;
   next[size_t(start)]=c;
  }trackClips=next;return true;
 }
 std::array<juce::String,16> chordNames={"Am7","Am7","Dm7","E7","Am7","Cmaj7","Dm7","G7","Fmaj7","G","Am7","Am7","","","",""};
 struct TrackState {
  std::array<juce::String,4> sections;ClipArray clips;
  std::array<juce::String,16> chords;
 };
 std::vector<TrackState> undoTrack,redoTrack;
 TrackState trackState() const {return {sectionNames,trackClips,chordNames};}
 void restoreTrack(const TrackState& state){sectionNames=state.sections;trackClips=state.clips;chordNames=state.chords;}
 void pushTrack(std::vector<TrackState>& history){if(history.size()>=64)history.erase(history.begin());history.push_back(trackState());}
 void editTrack(int kind,int bar,const juce::String& value){
  if(bar<0||bar>=16||kind<0||kind>2)return;
  if(kind==0){if(value.isEmpty())removeClip(bar);else putClip((bar/4)*4,{value,4});return;}
  auto& slot=kind==1?sectionNames[size_t(bar/4)]:chordNames[size_t(bar)];
  if(slot==value)return;
  pushTrack(undoTrack);redoTrack.clear();slot=value;repaint();
 }
 void undoArrangement(){if(undoTrack.empty())return;pushTrack(redoTrack);restoreTrack(undoTrack.back());undoTrack.pop_back();repaint();}
 void redoArrangement(){if(redoTrack.empty())return;pushTrack(undoTrack);restoreTrack(redoTrack.back());redoTrack.pop_back();repaint();}
 void stopLocal(){
  if(localKind){liberty::bass::local::Plan empty;empty.epoch=uiStore.liveMidi.epoch.load(std::memory_order_acquire);empty.generation=localGeneration=uiStore.localGenerationCounter.fetch_add(1,std::memory_order_relaxed)+1;uiStore.localPlayback.publish(empty);}
  localKind=0;play=groovePlaying=dkPlaying=atPlaying=false;
 }
 bool startLocal(const EditNotes& notes,int steps,int tempo,bool cycle,int kind){
  stopLocal();liberty::bass::local::Plan plan;plan.steps=steps;plan.bpm=tempo;plan.loop=cycle;plan.allowArtOverride=(kind==1&&tab!=3&&tab!=4)||kind==2;plan.epoch=uiStore.liveMidi.epoch.load(std::memory_order_acquire);plan.generation=localGeneration=uiStore.localGenerationCounter.fetch_add(1,std::memory_order_relaxed)+1;
  for(const auto& n:notes)if(!plan.add(n.start,n.length,n.pitch,n.vel,n.art))return false;
  if(!plan.count)return false;plan.sort();localKind=kind;play=kind==1;groovePlaying=kind==2;dkPlaying=kind==3;atPlaying=kind==4;
  uiStore.localPosition.store(0,std::memory_order_relaxed);uiStore.localPlayback.publish(plan);return true;
 }
 bool startTransport(){
  beatPosition=0;
  if(tab==2)return startLocal(editorNotes,editorCapacity,bpm,loop,1);
  if(tab==1&&grooveVisible(grooveSelected)){const auto& d=grooveBank[size_t(grooveSelected)];TrackClip c{u(d.name),d.bars,grooveSelected,grooveVariation,grooveSwing,grooveHuman,grooveTempo};return startLocal(notesForClip(c),c.capacity(),grooveTempo,loop,1);}
  if(tab==3)return startLocal(dkPhrase(),dkBars*dkStepsPerBar(),bpm,loop,1);
  if(tab==4)return startLocal(atTransferNotes(),atName.isEmpty()?64:atClipBars()*16,bpm,loop,1);
  EditNotes notes;const int perBar=beatsPerBar*4;
  for(int bar=0;bar<16;++bar){const auto& c=trackClips[size_t(bar)];if(!c.bars)continue;
   for(auto n:notesForClip(c)){const int start=juce::roundToInt(double(n.start)*perBar/c.stepsPerBar()),end=juce::roundToInt(double(n.start+n.length)*perBar/c.stepsPerBar());n.start=bar*perBar+start;n.length=juce::jmax(1,end-start);if(n.start+n.length<=16*perBar)notes.push_back(n);}
  }
  return startLocal(notes,16*perBar,bpm,loop,1);
 }
 void timerCallback() override {
  syncUi();if(localKind&&uiStore.localFinished.load(std::memory_order_acquire)==localGeneration){localKind=0;play=groovePlaying=dkPlaying=atPlaying=false;repaint();}
  if(play){beatPosition=uiStore.localPosition.load(std::memory_order_relaxed)/4000.;repaint();}
  if((localKind==2&&!groovePlaying)||(localKind==3&&!dkPlaying)||(localKind==4&&!atPlaying))stopLocal();
  if(tab==5||tab==6||(atPlaying&&tab==4)||(dkPlaying&&tab==3)||(groovePlaying&&tab==1))repaint();
 }
 juce::String positionText() const {int measure=int(beatPosition/beatsPerBar)+1,beat=int(beatPosition)%beatsPerBar+1,part=int((beatPosition-std::floor(beatPosition))*4)+1;return juce::String(measure).paddedLeft('0',3)+"."+juce::String(beat)+"."+juce::String(part).paddedLeft('0',2);}
 void chooseTrack(int kind){juce::PopupMenu m;juce::StringArray names;if(kind==0)names=juce::StringArray{"Late Night","Pocket Motif","Open Lines"};else if(kind==1)names=juce::StringArray{"Intro","Couplet",u("Pré-refrain"),"Refrain","Pont","Solo","Outro"};else names=juce::StringArray{"Am7","Cmaj7","Dm7","E7","Fmaj7","G","G7","Am","C","Dm","Em"};for(int i=0;i<names.size();++i)m.addItem(i+1,names[i]);m.addSeparator();m.addItem(100,u("Effacer"));int bar=selectedBar;m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this),[safe=juce::Component::SafePointer<FoundationEditor>(this),kind,bar,names](int result){if(safe==nullptr||result==0)return;juce::String v=result==100?juce::String():names[result-1];safe->syncUi();safe->editTrack(kind,bar,v);safe->publishUi();});}
 float dragStart=0,dragValue=0;
 juce::Image artwork,displayArtwork;
 void prepareArtwork(){
  displayArtwork={};if(!artwork.isValid())return;
  displayArtwork=artwork.convertedToFormat(juce::Image::ARGB).createCopy();
  const int w=displayArtwork.getWidth(),h=displayArtwork.getHeight();
  const bool originalGeometry=w==1149&&h==389;
  auto smooth=[](float v){v=juce::jlimit(0.0f,1.0f,v);return v*v*(3.0f-2.0f*v);};
  for(int y=0;y<h;++y)for(int x=0;x<w;++x){
   auto pixel=artwork.getPixelAt(x,y);
   float a=smooth(juce::jmin(float(x)/22.0f,float(w-1-x)/55.0f,float(y)/31.0f,float(h-1-y)/28.0f));
   if(originalGeometry){
    // Local exposure correction of the dim headstock and neck in the supplied crop.
    // Preserve the pixel coordinates, source file, dark background and original body.
    const float r=pixel.getFloatRed(),g=pixel.getFloatGreen(),b=pixel.getFloatBlue();
    const float l=.2126f*r+.7152f*g+.0722f*b;
    const float wood=smooth((l-.115f)/.145f)*smooth((r-b-.015f)/.085f);
    const float head=smooth((190.0f-x)/42.0f)*smooth((y-20.0f)/16.0f)*smooth((186.0f-y)/20.0f)*smooth((l-.115f)/.095f);
    const float neck=smooth((690.0f-x)/490.0f);
    const float gain=1.0f+1.85f*head+.40f*wood*neck*(1.0f-head);
    const auto grade=[gain](float c){const float v=c*gain+.013f;return v<=.75f?v:.75f+.25f*(1.0f-std::exp(-(v-.75f)/.25f));};
    if(head>.05f)a=juce::jmax(a,smooth(float(x)/5.0f)*head);
    displayArtwork.setPixelAt(x,y,juce::Colour::fromFloatRGBA(grade(r),grade(g),grade(b),pixel.getFloatAlpha()*a));
   }else displayArtwork.setPixelAt(x,y,pixel.withMultipliedAlpha(a));
  }
 }
 juce::Point<float> point(const juce::MouseEvent& e) const {return {e.position.x*1542.0f/getWidth(),e.position.y*960.0f/getHeight()};}
 void hit(R r,std::function<void()> fn){hits.push_back({r,std::move(fn)});}
 static void label(juce::Graphics& g,const juce::String& s,R r,float size=13,juce::Colour c=ink,bool bold=false,juce::Justification align=juce::Justification::centredLeft){
  g.setColour(c);g.setFont(juce::Font(juce::FontOptions("Arial",size,bold?juce::Font::bold:juce::Font::plain)));g.drawFittedText(s,r.toNearestInt(),align,1);
 }
 static void tracked(juce::Graphics& g,const juce::String& s,R r,float size,juce::Colour c,juce::Justification align=juce::Justification::centredLeft){
  g.setColour(c);g.setFont(juce::Font(juce::FontOptions("Arial",size,juce::Font::bold)).withExtraKerningFactor(.085f));g.drawFittedText(s,r.toNearestInt(),align,1);
 }
 static void box(juce::Graphics& g,R r,juce::Colour fill=panel,juce::Colour edge=border,float radius=5){
  if(fill==panel){juce::ColourGradient surface(fill.brighter(.06f),r.getX(),r.getY(),fill.darker(.13f),r.getX(),r.getBottom(),false);g.setGradientFill(surface);}else g.setColour(fill);g.fillRoundedRectangle(r,radius);g.setColour(edge);g.drawRoundedRectangle(r,radius,1);
 }
 void button(juce::Graphics& g,R r,const juce::String& s,bool active,std::function<void()> fn){
  const auto base=active?panel.overlaidWith(copper.withAlpha(.16f)):(fn&&r.contains(hover)?panel.brighter(.08f):panel.darker(.06f));
  box(g,r,base,active?copper.darker(.35f):border,4);
  g.setGradientFill(juce::ColourGradient(base.brighter(active?.09f:.045f),r.getX(),r.getY(),base.darker(.10f),r.getX(),r.getBottom(),false));g.fillRoundedRectangle(r.reduced(1),3);
  const auto tint=!fn?muted.withAlpha(.48f):active?copper.brighter(.22f):ink;
  const float x=r.getCentreX(),y=r.getCentreY();g.setColour(tint);
  if(s==u("▦")){for(int j=0;j<2;++j)for(int i=0;i<2;++i)g.drawRoundedRectangle(R(x-7+i*8,y-7+j*8,6,6),1,1.3f);}
  else if(s==u("□")){for(int i:{-1,1})for(int j:{-1,1}){g.drawLine(x+i*7,y+j*7,x+i*3,y+j*7,1.3f);g.drawLine(x+i*7,y+j*7,x+i*7,y+j*3,1.3f);}}
  else if(s==u("▶")){juce::Path a;a.addTriangle(x-4,y-6,x-4,y+6,x+6,y);g.fillPath(a);}
  else if(s==u("■"))g.fillRect(R(x-4,y-4,8,8));
  else if(s==u("↔")){g.drawLine(x-7,y-3,x+7,y-3,1.4f);g.drawLine(x+7,y-3,x+3,y-7,1.4f);g.drawLine(x+7,y+3,x-7,y+3,1.4f);g.drawLine(x-7,y+3,x-3,y+7,1.4f);}
  else if(s==u("↶")||s==u("↷")){const float d=s==u("↶")?-1.0f:1.0f;juce::Path a;a.startNewSubPath(x+d*5,y-3);a.cubicTo(x-d*7,y-7,x-d*8,y+5,x-d*1,y+5);g.strokePath(a,juce::PathStrokeType(1.35f));g.drawLine(x+d*5,y-3,x+d*1,y-7,1.35f);g.drawLine(x+d*5,y-3,x+d*1,y+1,1.35f);}
  else if(s==u("⚙")){g.drawEllipse(x-4,y-4,8,8,1.4f);g.drawEllipse(x-1.6f,y-1.6f,3.2f,3.2f,1.1f);for(int i=0;i<8;++i){const float a=float(i)*juce::MathConstants<float>::pi/4;g.drawLine(x+4*std::cos(a),y+4*std::sin(a),x+6.6f*std::cos(a),y+6.6f*std::sin(a),1.6f);}}
  else if(s=="|<"){g.drawLine(x-6,y-5,x-6,y+5,1.4f);juce::Path a;a.addTriangle(x+5,y-6,x+5,y+6,x-3,y);g.fillPath(a);}
  else if(s=="II"){g.fillRoundedRectangle(R(x-4,y-6,2.6f,12),.7f);g.fillRoundedRectangle(R(x+1.4f,y-6,2.6f,12),.7f);}
  else if(s==u("★")||s==u("☆")){juce::Path star;star.addStar({x,y},5,3.2f,7.2f,-juce::MathConstants<float>::halfPi);if(s==u("★"))g.fillPath(star);else g.strokePath(star,juce::PathStrokeType(1.2f));}
  else label(g,s,r.reduced(5,1),12,tint,active,juce::Justification::centred);
  if(fn)hit(r,std::move(fn));
 }
 void field(juce::Graphics& g,R r,const juce::String& title,const juce::String& value){
  box(g,r,bg.brighter(.025f),border,4);tracked(g,title,r.reduced(10,4).removeFromTop(15),9.5f,muted);label(g,value,r.reduced(10,3).withTrimmedTop(16),14,ink,true);
 }
 static void drawTabIcon(juce::Graphics& g,int kind,float x,float y){
  if(kind==0){g.drawEllipse(x-5,y,6,6,1.3f);g.drawLine(x,y+1,x+6,y-6,1.7f);g.drawLine(x+4,y-6,x+7,y-3,1.3f);}
  else if(kind==1){for(int i=0;i<3;++i)g.drawLine(x-6,y-4+i*4,x+5-i*2,y-4+i*4,1.3f);}
  else if(kind==2||kind==7){g.drawRect(R(x-6,y-6,12,12),1.0f);for(int i=-2;i<=2;i+=4){g.drawLine(x+i,y-6,x+i,y+6,1.0f);if(kind==2)g.drawLine(x-6,y+i,x+6,y+i,1.0f);}}
  else if(kind==3){g.drawRect(R(x-6,y-4,12,8),1.2f);for(int i=-4;i<=4;i+=4)g.drawLine(x+i,y-4,x+i,y,1.0f);}
  else if(kind==4){juce::Path a;a.startNewSubPath(x-7,y);a.lineTo(x-4,y);a.lineTo(x-2,y-5);a.lineTo(x+1,y+5);a.lineTo(x+4,y);a.lineTo(x+7,y);g.strokePath(a,juce::PathStrokeType(1.2f));}
  else if(kind==5){for(int i=0;i<3;++i){float xx=x-5+i*5,yy=y-3+i*3;g.drawLine(xx,y-6,xx,y+6,1.1f);g.drawRect(R(xx-2,yy-2,4,4),1.0f);}}
  else {g.drawEllipse(x-4,y-4,8,8,1.2f);for(int i=0;i<8;++i){float a=float(i)*juce::MathConstants<float>::pi/4;g.drawLine(x+4*std::cos(a),y+4*std::sin(a),x+7*std::cos(a),y+7*std::sin(a),1.1f);}}
 }
 void chooseScale(){juce::PopupMenu m;const int scales[]={75,100,125,150};for(int i=0;i<4;++i)m.addItem(i+1,juce::String(scales[i])+"%",true,std::abs(getWidth()-1542*scales[i]/100)<=1);
  m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this),[safe=juce::Component::SafePointer<FoundationEditor>(this)](int result){if(safe!=nullptr&&result>=1&&result<=4){const int scales[]={75,100,125,150};safe->applyScale(scales[result-1]);}});
 }
 void applyScale(int percent){setSize(juce::roundToInt(1542*percent/100.0),juce::roundToInt(960*percent/100.0));repaint();}
 void header(juce::Graphics& g){
  box(g,{0,0,1542,73},bg,border,0);box(g,{22,17,42,42},panel,copper,5);
  g.setColour(copper);juce::Path monogram;monogram.startNewSubPath(35,30);monogram.lineTo(35,47);monogram.lineTo(47,47);monogram.startNewSubPath(40,26);monogram.lineTo(40,42);monogram.lineTo(51,42);monogram.lineTo(51,35);monogram.lineTo(45,35);monogram.lineTo(45,26);g.strokePath(monogram,juce::PathStrokeType(1.7f,juce::PathStrokeType::curved,juce::PathStrokeType::rounded));
  g.setColour(ink);g.setFont(juce::Font(juce::FontOptions("Georgia",29,juce::Font::bold)));g.drawFittedText("LA BASSE",juce::Rectangle<int>(76,10,172,40),juce::Justification::centredLeft,1);tracked(g,"LIBERTY MUSIC SOFTWARE",{78,47,175,15},9,muted);
  field(g,{259,17,133,43},"BANQUE","Factory Bank");field(g,{400,17,106,43},"INSTRUMENT","Style");
  box(g,{545,17,176,43},bg.brighter(.025f),border,4);tracked(g,u("PRÉRÉGLAGE"),{555,21,151,15},9.5f,muted);label(g,u(presets[size_t(preset)]),{555,36,143,21},13.5f,ink,true);g.setColour(muted);g.drawLine(702,37,706,41,1.1f);g.drawLine(706,41,710,37,1.1f);hit({545,17,176,43},[this]{openPresets();});
  button(g,{513,17,31,43},"<",false,[this]{selectPreset(preset-1);});button(g,{722,17,31,43},">",false,[this]{selectPreset(preset+1);});
  button(g,{760,22,32,32},favourites[size_t(preset)]?u("★"):u("☆"),favourites[size_t(preset)],[this]{favourites[size_t(preset)]=!favourites[size_t(preset)];});
  button(g,{800,22,32,32},u("▦"),false,[this]{openPresets();});label(g,u("APERÇU UI"),{860,25,126,25},12,muted,true);
  button(g,{1006,22,33,32},u("↶"),false,undoTrack.empty()?std::function<void()>{}:std::function<void()>{[this]{undoArrangement();}});button(g,{1044,22,33,32},u("↷"),false,redoTrack.empty()?std::function<void()>{}:std::function<void()>{[this]{redoArrangement();}});
  button(g,{1093,22,33,32},"MIDI",false,{});button(g,{1132,22,33,32},u("⚙"),tab==8,[this]{setTab(8);});
  button(g,{1170,22,33,32},"?",false,{});
  label(g,"MASTER",{1260,18,70,15},10,muted,true);
  for(int i=0;i<18;++i){g.setColour(border);g.fillRect(1260.0f+i*5.7f,39.0f,4.0f,5.0f);g.fillRect(1260.0f+i*5.7f,46.0f,4.0f,5.0f);}
  label(g,u("CPU —"),{1380,19,45,38},11,muted);button(g,{1425,22,54,32},juce::String(juce::roundToInt(getWidth()*100.0/1542.0))+"%",false,[this]{chooseScale();});button(g,{1487,22,32,32},u("□"),false,{});
  box(g,{0,74,1542,50},bg,border,0);const std::array<float,9> widths={92,119,112,154,163,108,102,161,125};
  float x=22;for(size_t i=0;i<tabs.size();++i){R r(x,75,widths[i],48);const bool active=int(i)==tab;box(g,r,active?panel.overlaidWith(copper.withAlpha(.13f)):(r.contains(hover)?panel.brighter(.06f):bg.brighter(.015f)),active?copper.darker(.35f):border,3);auto tint=active?copper:muted;g.setColour(tint);drawTabIcon(g,int(i),x+14,99);tracked(g,u(tabs[i]),r.withTrimmedLeft(26).withTrimmedRight(5),11.5f,active?copper:muted,juce::Justification::centred);if(active){g.setColour(copper);g.fillRect(r.withTrimmedTop(r.getHeight()-2));}hit(r,[this,i]{setTab(int(i));});x+=widths[i];}
  box(g,{1378,87,140,24},panel.overlaidWith(copper.withAlpha(.06f)),copper.darker(.6f),3);tracked(g,u("BANQUE YAMAHA RBX"),{1384,87,128,24},10,copper,juce::Justification::centred);
 }
 void chooseNote(int n){
  if(n<28||n>64)return;note=n;
  static constexpr std::array<int,4> open={28,33,38,43};
  int best=-1;if(n>=open[size_t(stringIndex)]&&n-open[size_t(stringIndex)]<=21)best=stringIndex;
  else for(int s=0;s<4;++s)if(n>=open[size_t(s)]&&n-open[size_t(s)]<=21)best=s;
  if(best>=0){stringIndex=best;fret=n-open[size_t(best)];}
  uiStore.audition(note,velocity,art);
 }
 juce::String noteName(int n) const {
  static constexpr std::array<const char*,12> names={"Do","Do#","Ré","Ré#","Mi","Fa","Fa#","Sol","Sol#","La","La#","Si"};
  return u(names[size_t(n%12)])+juce::String(n/12-1);
 }
 static constexpr std::array<float,22> fretWires={180,224,267,309,346,382,417,449,479,506,533,559,582,605,627,647,666,683,699,714,730,745};
 static constexpr std::array<int,4> openNotes={28,33,38,43};
 R velocityBounds() const {return R(427,collapsed?680.0f:540.0f,76,16);}
 void setVelocity(float x){auto r=velocityBounds();velocity=1+juce::roundToInt(126*juce::jlimit(0.0f,1.0f,(x-r.getX())/r.getWidth()));}
 R artworkBounds() const {return collapsed?R(78,246,1060,454):R(58,246,1040,326);}
 static R subtitleBounds(){return R(50,248,435,19);}
 static juce::Point<float> fretPoint(R fitted,int str,int fr){
  const float centre=fr==0?170.0f:(fretWires[size_t(fr-1)]+fretWires[size_t(fr)])*.5f;
  const float t=(centre-180)/565.0f;
  // Four individually calibrated string lines in original 1149x389 artwork.
  static constexpr float leftY[]={110,121,132,142},rightY[]={162,181,201,218};
  const float x=centre+(1.5f-float(str))*2.0f;
  const float y=leftY[str]+(rightY[str]-leftY[str])*t;
  return {fitted.getX()+fitted.getWidth()*x/1149.0f,fitted.getY()+fitted.getHeight()*y/389.0f};
 }
 void selectFret(int str,int fr){stringIndex=juce::jlimit(0,3,str);fret=juce::jlimit(0,21,fr);note=openNotes[size_t(stringIndex)]+fret;}
 void pickFret(R fitted,juce::Point<float> pos){
  float distance=1.0e9f;int bestString=0,bestFret=0;
  for(int str=0;str<4;++str)for(int fr=0;fr<22;++fr){const auto candidate=fretPoint(fitted,str,fr);const float d=pos.getDistanceFrom(candidate);if(d<distance){distance=d;bestString=str;bestFret=fr;}}
  if(distance<=fitted.getWidth()*0.023f){selectFret(bestString,bestFret);uiStore.audition(note,velocity,art);}
 }
 void bass(juce::Graphics& g){
  const float bottom=collapsed?828.0f:688.0f;
  const float keyboardY=bottom-101;
  R stage(20,138,1144,keyboardY-150);box(g,stage,juce::Colour(0xff211e1d),border);g.setGradientFill(juce::ColourGradient(juce::Colour(0xff352e29),950,150,juce::Colour(0xff171b20),70,570,false));g.fillRoundedRectangle(stage.reduced(1),5);

  R artBounds=artworkBounds();
  if(artwork.isValid()){
   {juce::Graphics::ScopedSaveState saved(g);g.reduceClipRegion(stage.reduced(1).toNearestInt());g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);g.drawImage(displayArtwork.isValid()?displayArtwork:artwork,artBounds,juce::RectanglePlacement::centred);}
   auto fitted=juce::RectanglePlacement(juce::RectanglePlacement::centred).appliedTo(artwork.getBounds().toFloat(),artBounds);
   // The original library artwork includes a cut-off caption. Cover only that caption
   // with a deliberately rendered native identity plate; keep source asset unchanged.
   if(artwork.getWidth()==1149&&artwork.getHeight()==389){
    const float scale=fitted.getWidth()/1149.0f;
    R plate(fitted.getX()+1009*scale,fitted.getY()+326*scale,140*scale,41*scale);
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xff17191b),plate.getX(),plate.getY(),juce::Colour(0xff29231e),plate.getRight(),plate.getBottom(),false));g.fillRoundedRectangle(plate,3);
    label(g,"LB / 001",plate.reduced(5,2).removeFromTop(plate.getHeight()*.49f),10,copper,true,juce::Justification::centredRight);
    label(g,"LIBERTY MUSIC SOFTWARE",plate.reduced(5,2).withTrimmedTop(plate.getHeight()*.49f),8,ink,true,juce::Justification::centredRight);
   }
   // Calibration applies only to the supplied reference crop, not arbitrary photographs.
   const bool calibrated=artwork.getWidth()==1149&&artwork.getHeight()==389;
   if(calibrated){
    auto start=fretPoint(fitted,0,0),end=fretPoint(fitted,3,21);
    R neck(start.x,start.y,end.x-start.x,end.y-start.y);neck=neck.expanded(14);
    if(neck.contains(hover)){float d=1.0e9f;juce::Point<float> nearest;
     for(int str=0;str<4;++str)for(int fr=0;fr<22;++fr){auto pt=fretPoint(fitted,str,fr);auto dd=pt.getDistanceFrom(hover);if(dd<d){d=dd;nearest=pt;}}
     if(d<=fitted.getWidth()*.023f){g.setColour(ice.withAlpha(.45f));g.drawEllipse(nearest.x-4,nearest.y-4,8,8,1.3f);}
    }
    hit(neck,[this,fitted]{pickFret(fitted,hover);});
    if(follow&&note>=28&&note<=64){
     auto pt=fretPoint(fitted,stringIndex,fret);float px=pt.x,py=pt.y;
     g.setColour(ice.withAlpha(.15f));g.fillEllipse(px-10,py-10,20,20);
     g.setColour(ice);g.fillEllipse(px-5,py-5,10,10);g.setColour(ink);g.drawEllipse(px-5,py-5,10,10,1);
     box(g,{px-20,py+10,40,19},bg,ice,3);label(g,noteName(note),{px-20,py+10,40,19},11,ice,true,juce::Justification::centred);
    }

   }
  }else{
   box(g,artBounds.withTrimmedTop(31).withTrimmedBottom(45),bg,border);
   label(g,u("Visuel Style original à intégrer"),artBounds.withHeight(40).withY(artBounds.getCentreY()-28),20,copper,true,juce::Justification::centred);
   button(g,{artBounds.getCentreX()-105,artBounds.getCentreY()+12,210,32},u("Importer le visuel Style"),false,[this]{importArtwork();});
  }
  g.setColour(copper);juce::Path diamond;diamond.addTriangle(49,166,53,162,57,166);diamond.addTriangle(49,166,53,170,57,166);g.fillPath(diamond);tracked(g,"FACTORY BANK / NO. 01",{65,155,384,21},12,copper);
  g.setColour(juce::Colour(0xfff4ead7));g.setFont(juce::Font(juce::FontOptions("Georgia",76,juce::Font::italic)));g.drawFittedText("Style",juce::Rectangle<int>(46,174,330,82),juce::Justification::centredLeft,1);const float titleWidth=g.getCurrentFont().getStringWidthFloat("Style");g.setColour(copper);g.fillEllipse(46+titleWidth+3,234,10,10);
  tracked(g,u("BASSE ÉLECTRIQUE VINTAGE"),subtitleBounds().withWidth(207),11,ink);label(g,u("|   4 cordes   ·   Finition tabac   ·   34 pouces"),subtitleBounds().withTrimmedLeft(211),11.5f,muted);
  {R r(1030,155,115,31);box(g,r,bg,border,4);g.setColour(follow?ice:muted.withAlpha(.45f));g.fillEllipse(1039,168,5,5);label(g,u("Suivi du manche"),{1050,155,90,31},11.5f,follow?ink:muted);hit(r,[this]{follow=!follow;});}
  float yy=stage.getBottom()-42;
  box(g,{40,yy-1,177,33},bg,border,3);box(g,{223,yy-1,326,33},bg,border,3);
  label(g,"CORDES",{42,yy,49,31},11,muted,true);
  static constexpr std::array<const char*,4> strings={"Mi","La","Ré","Sol"};
  for(int i=0;i<4;++i)button(g,{91.0f+31*i,yy,30,31},u(strings[size_t(i)]),stringIndex==i,[this,i]{stringIndex=i;static constexpr int opens[]={28,33,38,43};fret=juce::jlimit(0,21,note-opens[i]);note=opens[i]+fret;});
  button(g,{225,yy,24,31},"-",false,[this]{selectFret(stringIndex,fret-1);});label(g,"CASE "+juce::String(fret).paddedLeft('0',2),{250,yy,70,31},12,ink,true,juce::Justification::centred);button(g,{321,yy,24,31},"+",false,[this]{selectFret(stringIndex,fret+1);});
  label(g,u("VÉLOCITÉ"),{350,yy,72,31},10,muted,true);
  auto vr=velocityBounds();
  label(g,juce::String(velocity),{509,yy,38,31},12,ice,true,juce::Justification::centred);
  g.setColour(bg);g.fillRoundedRectangle(vr.withSizeKeepingCentre(vr.getWidth(),6),3);float xx=vr.getX()+vr.getWidth()*float(velocity-1)/126.0f;g.setColour(ice);g.fillRoundedRectangle(R(vr.getX(),vr.getCentreY()-3,xx-vr.getX(),6),3);g.setColour(ink);g.fillEllipse(xx-6,vr.getCentreY()-6,12,12);
  keyboard(g,keyboardY);
  side(g,bottom);
 }
 void keyboard(juce::Graphics& g,float y){
  box(g,{20,y,1144,101});label(g,"CLAVIER",{34,y+5,75,24},12,copper,true);
  g.setColour(copper);g.fillRoundedRectangle(R(120,y+15,7,7),1);label(g,"Articulations (16 touches)",{132,y+5,167,24},11,muted);g.setColour(ice);g.fillRoundedRectangle(R(312,y+15,7,7),1);label(g,"Plage jouable",{324,y+5,139,24},11,muted);
  label(g,noteName(note)+"  MIDI "+juce::String(note),{995,y+5,152,24},12,ice,true,juce::Justification::centredRight);
  R k(34,y+34,1116,56);std::vector<int> white;
  g.setColour(juce::Colour(0xff080c0f));g.fillRoundedRectangle(k.expanded(2),3);
  auto key=[&](R r,juce::Colour base,bool dark,bool selected){
   juce::ColourGradient grad(base.darker(dark?.50f:.36f),r.getX(),r.getY(),base.brighter(dark?.08f:.16f),r.getX(),r.getBottom(),false);
   grad.addColour(.17,base);grad.addColour(.73,base.brighter(.06f));grad.addColour(.92,base.darker(dark?.18f:.04f));
   if(dark){g.setColour(juce::Colours::black.withAlpha(.36f));g.fillRoundedRectangle(r.translated(1.0f,2.0f),2);}
   g.setGradientFill(grad);g.fillRoundedRectangle(r,2);
   if(dark){
    auto cap=r.reduced(2.0f,1.5f).withTrimmedBottom(3.0f);
    juce::ColourGradient satin(base.brighter(.12f),cap.getX(),cap.getY(),base.darker(.27f),cap.getRight(),cap.getBottom(),false);
    g.setGradientFill(satin);g.fillRoundedRectangle(cap,1.5f);
    g.setColour(juce::Colours::white.withAlpha(.13f));g.drawLine(cap.getX()+1,cap.getY()+1,cap.getRight()-1,cap.getY()+1,.8f);
    g.setColour(juce::Colours::black.withAlpha(.38f));g.fillRoundedRectangle(r.withTrimmedTop(r.getHeight()-4).reduced(1,0),1);
   }else{
    auto lip=r.withTrimmedTop(r.getHeight()-5).reduced(1,0);
    g.setGradientFill(juce::ColourGradient(base.darker(.05f),lip.getX(),lip.getY(),base.darker(.32f),lip.getX(),lip.getBottom(),false));g.fillRoundedRectangle(lip,1);
    g.setColour(juce::Colours::white.withAlpha(.31f));g.drawVerticalLine(int(r.getX()+2),r.getY()+3,r.getBottom()-5);
    g.setColour(juce::Colours::black.withAlpha(.16f));g.drawVerticalLine(int(r.getRight()-2),r.getY()+3,r.getBottom()-4);
   }
   g.setColour(selected?ice:juce::Colour(0xff080d12));g.drawRoundedRectangle(r,2,selected?1.35f:1.0f);
  };
  auto black=[](int n){int p=n%12;return p==1||p==3||p==6||p==8||p==10;};
  auto selected=[this](int n){return n<28?art==n-12:n==note;};
  for(int n=12;n<=72;++n)if(!black(n))white.push_back(n);
  const float w=k.getWidth()/float(white.size());
  for(size_t i=0;i<white.size();++i){int n=white[i];R r(k.getX()+w*float(i),k.getY(),w-1,k.getHeight());key(r,selected(n)?(n<28?copper.brighter(.65f):ice):n<28?copper.brighter(.27f):n<=64?juce::Colour(0xffd4dedf):juce::Colour(0xff717b80),false,selected(n));if(n%12==0)label(g,noteName(n),r.withTrimmedTop(40),9,bg,false,juce::Justification::centred);hit(r,[this,n]{if(n<28){selectSongArt(n-12);uiStore.audition(note,velocity,art);}else chooseNote(n);});}
  for(size_t i=0;i+1<white.size();++i){int n=white[i]+1;if(!black(n))continue;R r(k.getX()+w*(float(i)+.69f),k.getY(),w*.61f,34);key(r,selected(n)?(n<28?copper.brighter(.45f):ice):n<28?copper.darker(.7f):n>64?juce::Colour(0xff16191c):juce::Colour(0xff24272a),true,selected(n));hit(r,[this,n]{if(n<28){selectSongArt(n-12);uiStore.audition(note,velocity,art);}else chooseNote(n);});}
 }
 void knob(juce::Graphics& g,float x,float y,int idx,const juce::String& name,const juce::String& suffix="%"){
  R r(x-24,y-24,48,48);
  const float value=values[size_t(idx)];
  // Layered vector material: contact shadow, machined bezel, recessed ring and satin cap.
  g.setColour(juce::Colours::black.withAlpha(.28f));g.fillEllipse(r.expanded(3).translated(0,2));
  g.setColour(juce::Colours::black.withAlpha(.70f));g.fillEllipse(r.expanded(1).translated(0,2));
  juce::ColourGradient bezel(juce::Colour(0xff767d80),x-19,y-22,juce::Colour(0xff0a0e12),x+20,y+23,false);
  bezel.addColour(.30,juce::Colour(0xff3d464a));bezel.addColour(.65,juce::Colour(0xff22282d));
  g.setGradientFill(bezel);g.fillEllipse(r);
  g.setColour(juce::Colour(0xff090d11));g.drawEllipse(r,1.0f);
  auto inset=r.reduced(3);g.setColour(juce::Colour(0xff101519));g.fillEllipse(inset);
  auto face=r.reduced(5);juce::ColourGradient cap(juce::Colour(0xff51585b),x-11,y-13,juce::Colour(0xff171c20),x+17,y+18,true);
  cap.addColour(.46,juce::Colour(0xff353c40));cap.addColour(.85,juce::Colour(0xff242a2e));g.setGradientFill(cap);g.fillEllipse(face);
  g.setColour(juce::Colour(0xff899095).withAlpha(.35f));g.drawEllipse(face,.65f);
  g.setColour(juce::Colours::black.withAlpha(.35f));g.drawEllipse(face.reduced(1.4f),.7f);
  {juce::Graphics::ScopedSaveState save(g);juce::Path mask;mask.addEllipse(face.reduced(2));g.reduceClipRegion(mask);
   for(int j=0;j<32;++j){const float yy=y-15+float(j);g.setColour((j%3==0?juce::Colours::white:juce::Colours::black).withAlpha(j%3==0?.019f:.013f));g.drawHorizontalLine(int(yy),x-20,x+20);}
  }
  constexpr float begin=3.8f,sweep=4.9f;
  juce::Path ring;ring.addCentredArc(x,y,25,25,0,begin,begin+sweep,true);g.setColour(juce::Colour(0xff3d3935));g.strokePath(ring,juce::PathStrokeType(1.8f));
  if(value>0.0f){juce::Path arc;arc.addCentredArc(x,y,25,25,0,begin,begin+sweep*value,true);
   g.setColour(copper.withAlpha(.13f));g.strokePath(arc,juce::PathStrokeType(4.0f));
   g.setColour(copper);g.strokePath(arc,juce::PathStrokeType(1.65f));}
  const float a=begin+sweep*value;
  g.setColour(juce::Colours::black.withAlpha(.60f));g.drawLine(x+10*std::sin(a),y-10*std::cos(a)+.7f,x+18*std::sin(a),y-18*std::cos(a)+.7f,3);
  g.setColour(juce::Colour(0xffe6c6a0));g.drawLine(x+10*std::sin(a),y-10*std::cos(a),x+18*std::sin(a),y-18*std::cos(a),1.8f);
  if(r.contains(hover)){g.setColour(copper.withAlpha(.35f));g.drawEllipse(r.expanded(3),.8f);}
  label(g,name,{x-50,y+30,100,18},12.5f,ink,false,juce::Justification::centred);
  const float v=values[size_t(idx)];juce::String display=juce::String(juce::roundToInt(v*100))+suffix;
  if(idx==0)display=juce::String(-12.0f+12.0f*v,1)+" dB";
  if(idx==4)display=juce::String(juce::roundToInt(v*100))+" ms";
  if(idx==5)display=juce::String(juce::roundToInt(v*1000))+" ms";
  if(idx==10)display=juce::String(juce::roundToInt(v*21))+" fr";
  if(idx==11)display=juce::String(1+juce::roundToInt(v*7))+" RR";
  label(g,display,{x-51,y+47,102,17},12,copper,true,juce::Justification::centred);
  dragZones.push_back({r,idx});
 }
 static void articulationIcon(juce::Graphics& g,int kind,float x,float y,juce::Colour tint){
  g.setColour(tint);
  if(kind==0){g.drawRoundedRectangle(R(x-4,y-1,8,7),2,1.2f);for(int i=0;i<3;++i)g.drawLine(x-3+i*3,y-1,x-3+i*3,y-5-float(i%2),1.2f);}
  else if(kind==1){juce::Path a;a.startNewSubPath(x,y+5);a.cubicTo(x-3,y+1,x-8,y-6,x,y-6);a.cubicTo(x+8,y-6,x+3,y+1,x,y+5);a.closeSubPath();g.strokePath(a,juce::PathStrokeType(1.2f));}
  else if(kind==2){juce::Path a;a.startNewSubPath(x+2,y-6);a.lineTo(x-4,y+1);a.lineTo(x+1,y+1);a.lineTo(x-2,y+6);a.lineTo(x+5,y-2);a.lineTo(x,y-2);a.closeSubPath();g.strokePath(a,juce::PathStrokeType(1.1f));}
  else if(kind==3){g.drawLine(x-5,y+4,x-2,y+4,1.2f);g.drawLine(x-2,y+4,x,y-5,1.2f);g.drawLine(x,y-5,x+2,y+4,1.2f);g.drawLine(x+2,y+4,x+5,y+4,1.2f);}
  else if(kind==4){g.drawLine(x-5,y-4,x+5,y+4,1.2f);g.drawLine(x-5,y+4,x+5,y-4,1.2f);g.drawHorizontalLine(int(y),x-6,x+6);}
  else if(kind==5){g.drawRoundedRectangle(R(x-4,y-5,8,10),3,1.2f);g.fillEllipse(x-1,y-2,1.5f,1.5f);g.fillEllipse(x+1,y-2,1.5f,1.5f);}
  else g.drawEllipse(x-4,y-4,8,8,1.2f);
 }
 void side(juce::Graphics& g,float bottom){
  box(g,{1176,138,344,bottom-138});tracked(g,"ARTICULATIONS",{1190,145,275,32},12,copper);g.setColour(border);g.drawHorizontalLine(177,1189,1507);
  box(g,{1189,188,306,61},panel.overlaidWith(copper.withAlpha(.09f)),copper.darker(.35f));box(g,{1199,199,38,38},panel.overlaidWith(copper.withAlpha(.15f)),copper.darker(.35f),4);articulationIcon(g,art,1218,218,copper);
  tracked(g,"ARTICULATION ACTIVE",{1246,193,190,18},9,copper);label(g,u(arts[size_t(art)]),{1246,210,190,22},15,ink,true);
  const bool hasPerformanceBank=liberty::bass::Bank::perfIndex(art)>=0;
  const bool recorded=art==0||art==1||liberty::bass::Bank::artIndex(art)>=0||(hasPerformanceBank&&liberty::bass::Bank::perfRoot(art,note)>=0);
  const auto status=art==21?u("Bruit de doigté DI enregistré"):art==14?(liberty::bass::Bank::harmonicRange(note)?u("Harmonique DI enregistrée"):u("Hors zone : son normal")):
      art==15||art==16?u("Expression sur prise réelle"):art==4?u("Mute partagé, paume non certifiée"):
      recorded?u("Prises réelles intégrées"):liberty::bass::Engine::isTransition(art)?u("Transition sur prise réelle"):hasPerformanceBank?u("Hors zone : son normal"):u("Échantillon dédié à venir");
  label(g,status,{1246,233,239,14},11,recorded?muted:copper);
  box(g,{1451,201,34,32},bg,copper.darker(.45f),3);label(g,art<16?noteName(12+art):"UI",{1451,201,34,32},11,copper,true,juce::Justification::centred);
  for(int i=0;i<6;++i){R r(1189.0f+(i%3)*103,255.0f+(i/3)*36,100,32);bool active=art==i;box(g,r,active?panel.overlaidWith(copper.withAlpha(.14f)):(r.contains(hover)?panel.brighter(.05f):panel),active?copper.darker(.25f):border,4);articulationIcon(g,i,r.getX()+11,r.getCentreY(),active?copper:muted);label(g,u(arts[size_t(i)]),r.withTrimmedLeft(21).withTrimmedRight(3),11.5f,active?copper:ink,active,juce::Justification::centredLeft);hit(r,[this,i]{selectSongArt(i);});}
  {R r(1189,330,306,30);if(r.contains(hover))box(g,r,panel.brighter(.045f),border,3);label(g,"Toutes les articulations",{1192,330,194,30},12,muted);box(g,{1387,337,25,16},bg,border,3);label(g,"22",{1387,337,25,16},10,muted,true,juce::Justification::centred);g.setColour(muted);g.drawLine(1481,343,1485,347,1.1f);g.drawLine(1485,347,1489,343,1.1f);hit(r,[this]{allArts=!allArts;});}
  button(g,{1189,367,151,33},u("SONORITÉ"),mode==0,[this]{mode=0;});button(g,{1343,367,152,33},"PERFORMANCE",mode==1,[this]{mode=1;});
  static constexpr std::array<const char*,6> sound={"Volume","Tonalité","Micro manche","Micro chevalet","Attaque","Relâchement"};
  static constexpr std::array<const char*,6> perf={"Dynamique","Humanisation","Bruit cordes","Bruit frettes","Position","Round robin"};
  for(int i=0;i<6;++i)knob(g,1240.0f+(i%3)*106,435.0f+(i/3)*88,mode*6+i,u((mode?perf:sound)[size_t(i)]));
  box(g,{1189,596,306,69});label(g,"BALANCE DES MICROS",{1201,600,205,18},11,copper,true);
  g.setColour(bg);g.fillRoundedRectangle({1203,625,278,8},4);g.setColour(copper);g.fillRoundedRectangle({1203,625,278*(1.0f-values[12]),8},4);
  g.setColour(ink);g.fillEllipse(1197+278*(1.0f-values[12]),621,16,16);
  label(g,juce::String(juce::roundToInt(values[12]*100))+" / "+juce::String(100-juce::roundToInt(values[12]*100)),{1410,600,73,18},11,copper,true,juce::Justification::centredRight);
  label(g,"MANCHE",{1202,640,110,18},10,muted);label(g,"CHEVALET",{1370,640,112,18},10,muted,false,juce::Justification::centredRight);
  if(allArts){
   dragZones.clear();hits.erase(std::remove_if(hits.begin(),hits.end(),[](const Hit& h){return h.r.intersects(R(1185,185,326,484));}),hits.end());
   box(g,{1185,185,326,484},bg,copper);
   label(g,"ARTICULATIONS",{1196,190,258,28},13,copper,true);button(g,{1470,190,30,27},"X",false,[this]{allArts=false;});
   for(int i=0;i<22;++i)button(g,{1196.0f+(i%2)*151,224.0f+(i/2)*39,148,34},u(arts[size_t(i)]),art==i,[this,i]{selectSongArt(i);allArts=false;});
  }
 }
 void presetDialog(juce::Graphics& g){
  hits.clear();dragZones.clear();g.setColour(juce::Colours::black.withAlpha(.68f));g.fillRect(R(0,0,1542,960));
  box(g,{194,200,1154,566},bg,border,7);g.setGradientFill(juce::ColourGradient(juce::Colour(0xff302a26),194,200,panel,194,276,false));g.fillRoundedRectangle(R(195,201,1152,75),6);
  tracked(g,"LA BASSE / FACTORY BANK",{214,212,550,20},11,copper);box(g,{1111,227,170,23},bg,copper.darker(.5f),3);tracked(g,u("PRESETS DE DÉMONSTRATION"),{1117,227,158,23},9,copper,juce::Justification::centred);
  label(g,"Navigateur de presets",{214,234,800,33},24,ink,true);
  button(g,{1295,223,32,30},"X",false,[this]{closePresets();});
  box(g,{194,276,197,440});tracked(g,"COLLECTIONS",{210,284,165,27},12,copper);
  button(g,{202,315,181,34},"Tous les presets (7)",!onlyFavourites&&!onlyRecent,[this]{onlyFavourites=false;onlyRecent=false;});
  button(g,{202,353,181,34},"Presets d'usine (7)",false,[this]{onlyFavourites=false;onlyRecent=false;});
  button(g,{202,391,181,34},"Favoris "+juce::String(int(std::count(favourites.begin(),favourites.end(),true))),onlyFavourites,[this]{onlyFavourites=true;onlyRecent=false;});
  button(g,{202,429,181,34},u("Récents ")+juce::String(int(recent.size())),onlyRecent,[this]{onlyRecent=true;onlyFavourites=false;});
  tracked(g,"INSTRUMENT",{210,484,165,26},11,copper);box(g,{210,518,48,42},bg.overlaidWith(copper.withAlpha(.12f)),copper.darker(.5f),4);label(g,"LB",{210,518,48,42},18,copper,true,juce::Justification::centred);label(g,"Style",{269,515,109,26},17,ink,true);label(g,"Factory Bank",{269,542,109,20},11,muted);
  button(g,{402,324,321,30},genreFilter<0?u("Tous les genres"):u(genres[size_t(genreFilter)]),genreFilter>=0,[this]{chooseFilter(true);});button(g,{729,324,329,30},techniqueFilter<0?u("Toutes les techniques"):u(arts[size_t(techniqueFilter)]),techniqueFilter>=0,[this]{chooseFilter(false);});
  g.setColour(muted);for(float x:{710.0f,1045.0f}){g.drawLine(x-4,336,x,340,1.3f);g.drawLine(x,340,x+4,336,1.3f);}
  box(g,{402,356,655,22},panel,border,2);tracked(g,"NOM DU PRESET",{410,357,345,20},11,muted);tracked(g,"TECHNIQUE",{755,357,149,20},11,muted);tracked(g,"GENRE",{906,357,90,20},11,muted);
  float y=378;for(int i=0;i<int(presets.size());++i){
   if(!visiblePreset(i))continue;
   const auto rowFill=i==pendingPreset?bg.overlaidWith(copper.withAlpha(.18f)):(R(402,y,655,39).contains(hover)?panel.brighter(.06f):panel);
   box(g,{402,y,655,39},rowFill,i==pendingPreset?copper.darker(.30f):border,2);if(i==pendingPreset){g.setColour(copper);g.fillRect(R(402,y+2,2,35));}
   label(g,u(presets[size_t(i)]),{415,y+2,330,35},14,i==pendingPreset?copper:ink,true);
   label(g,u(arts[size_t(presetArt[size_t(i)])]),{755,y+2,145,35},13,muted);label(g,u(genres[size_t(presetGenre[size_t(i)])]),{906,y+2,90,35},13,muted);
   hit({402,y,610,39},[this,i]{pendingPreset=i;});
   button(g,{1015,y+4,35,31},favourites[size_t(i)]?u("★"):u("☆"),favourites[size_t(i)],[this,i]{favourites[size_t(i)]=!favourites[size_t(i)];});
   y+=39;
  }
  if(y==378)label(g,u("Aucun preset ne correspond aux filtres."),{415,390,630,35},14,muted);
  box(g,{1070,276,278,440});tracked(g,"PROFIL DU PRESET",{1084,288,250,27},11,copper);
  if(visiblePreset(pendingPreset)){
   label(g,u(presets[size_t(pendingPreset)]),{1084,320,250,42},21,ink,true);
   static constexpr std::array<const char*,7> descriptions={"Jeu aux doigts · inspiration vintage","Attaque au médiator · rock studio","Jeu slap · grooves funk","Jeu étouffé · inspiration soul","Jeu aux doigts · pop moderne","Jeu aux doigts · jazz","Attaque au médiator · rock"};
   label(g,u(descriptions[size_t(pendingPreset)]),{1084,367,250,30},12,muted);
   box(g,{1084,412,250,105},bg,border,4);tracked(g,"FACTORY BANK / STYLE",{1096,422,226,20},10,copper);label(g,u(arts[size_t(presetArt[size_t(pendingPreset)])]),{1096,445,226,25},14,ink,true);label(g,u(genres[size_t(presetGenre[size_t(pendingPreset)])]),{1096,474,226,24},12,muted);
   button(g,{1084,530,250,34},u("Écouter le preset"),false,[this]{uiStore.audition(note,velocity,presetArt[size_t(pendingPreset)]);});
  }else{label(g,u("Sélectionnez un preset"),{1084,320,250,42},17,muted,true);label(g,u("La sélection actuelle est masquée."),{1084,367,250,30},12,muted);}
  int visibleCount=0;for(int i=0;i<int(presets.size());++i)if(visiblePreset(i))++visibleCount;
  label(g,juce::String(visibleCount)+" / 7 presets",{411,681,220,26},13,muted);
  const bool filtered=onlyFavourites||onlyRecent||genreFilter>=0||techniqueFilter>=0||search.getText().isNotEmpty();
  button(g,{886,680,171,29},u("Réinitialiser les filtres"),false,filtered?std::function<void()>([this]{resetPresetFilters();}):std::function<void()>{});
  button(g,{210,727,33,30},"<",false,[this]{movePending(-1);});
  button(g,{248,727,33,30},">",false,[this]{movePending(1);});
  label(g,juce::String(pendingPreset+1)+" / 7",{290,727,100,30},12,muted);
  button(g,{1138,727,67,30},"Annuler",false,[this]{closePresets();});
  button(g,{1212,727,120,30},"Choisir le preset",visiblePreset(pendingPreset),visiblePreset(pendingPreset)?std::function<void()>([this]{selectPreset(pendingPreset);closePresets();}):std::function<void()>());
 }

 using Groove=liberty::bass::grooves::Entry;
 static constexpr int grooveCount=liberty::bass::grooves::count;
 static constexpr std::array<Groove,grooveCount> grooveBank=[] {std::array<Groove,grooveCount> bank={{
 {"Midnight Pocket","Funk","4/4",96,4,"Doigts","Couplet",3},
 {"Velvet Avenue","Soul","4/4",88,4,"Doigts","Couplet",3},
 {"Lowline Driver","Rock","4/4",122,4,"Médiator","Refrain",3},
 {"Maison Bleue","Jazz","6/8",108,8,"Doigts","Pont",4},
 {"Chrome & Dust","Disco","4/4",114,4,"Slap","Refrain",4},
 {"Signal After Dark","R&B","4/4",82,2,"Paume","Intro",2},
 {"Golden Hour","Pop","4/4",104,4,"Doigts","Refrain",2},
 {"Southbound Reel","Blues","12/8",92,8,"Doigts","Couplet",3},
 {"Mercury Bend","Fusion","7/8",118,4,"Slap","Pont",5}}};
 for(size_t i=0;i<liberty::bass::grooves::extra.size();++i)bank[i+9]=liberty::bass::grooves::extra[i];return bank;}();
 static constexpr std::array<const char*,18> grooveGenres={"Tous","Pop","Rock","Hard Rock","Metal","Blues","Jazz","Funk","Soul","R&B","Fusion","Country","Reggae","Disco","Latin","Progressive","Electronic","Cinematic"};
 juce::TextEditor grooveSearch;
 std::array<bool,grooveCount> grooveFavourites{};
 int groovePage=0;
 int grooveGenre=0,grooveTechnique=0,grooveSection=0,grooveSignature=0,grooveTempoFilter=0,grooveSelected=0,grooveTempo=96,grooveSwing=16,grooveHuman=12,grooveVariation=0,grooveSlider=-1,grooveDragItem=-1;
 bool grooveOnlyFavourites=false,grooveAuto=false,groovePlaying=false,grooveDragging=false,rhythmOpen=false;
 unsigned rhythmMask=0;juce::String grooveNotice;
 double groovePreviewStart=0;
 juce::Point<float> grooveDragOrigin{},grooveDragPoint{};
 void setupGrooves(){
  grooveSearch.setColour(juce::TextEditor::backgroundColourId,bg);grooveSearch.setColour(juce::TextEditor::textColourId,ink);grooveSearch.setColour(juce::TextEditor::outlineColourId,border);grooveSearch.setTextToShowWhenEmpty(u("Rechercher un groove..."),muted);
  grooveSearch.onTextChange=[this]{refreshGrooveSelection();repaint();};addChildComponent(grooveSearch);
 }
 void updateGrooveSearch(){grooveSearch.setVisible(tab==1&&!presetOpen);}
 void setTab(int next){if(next!=4){atPlaying=false;atSlider=-1;}if(next!=3){dkPlaying=false;dkSlider=-1;}if(next!=2){editorMarquee=false;editorDragging=false;}if(next!=1){groovePlaying=false;grooveSlider=-1;grooveDragItem=-1;grooveDragging=false;}tab=next;updateGrooveSearch();repaint();}
 static juce::StringArray grooveOptions(int kind){
  switch(kind){case 0:return {"Toutes","Doigts",u("Médiator"),"Slap","Paume"};case 1:return {"Toutes","Intro","Couplet","Refrain","Pont"};case 2:return {"Toutes","4/4","6/8","12/8","7/8"};case 3:return {"Tous","Moins de 90","90 - 110","Plus de 110"};default:return {"A / Original","B / Variation","C / Variation"};}
 }
 int& grooveFilterValue(int kind){if(kind==0)return grooveTechnique;if(kind==1)return grooveSection;if(kind==2)return grooveSignature;if(kind==3)return grooveTempoFilter;return grooveVariation;}
 bool grooveBaseVisible(int i) const{
  if(i<0||i>=int(grooveBank.size()))return false;const auto& d=grooveBank[size_t(i)];
  if(grooveOnlyFavourites&&!grooveFavourites[size_t(i)])return false;
  if(grooveGenre&&u(d.genre)!=u(grooveGenres[size_t(grooveGenre)]))return false;
  if(grooveTechnique&&u(d.technique)!=grooveOptions(0)[grooveTechnique])return false;
  if(grooveSection&&u(d.section)!=grooveOptions(1)[grooveSection])return false;
  if(grooveSignature&&u(d.sig)!=grooveOptions(2)[grooveSignature])return false;
  if(grooveTempoFilter==1&&d.tempo>=90)return false;if(grooveTempoFilter==2&&(d.tempo<90||d.tempo>110))return false;if(grooveTempoFilter==3&&d.tempo<=110)return false;
  auto q=grooveSearch.getText().trim();return q.isEmpty()||u(d.name).containsIgnoreCase(q)||u(d.genre).containsIgnoreCase(q)||u(d.technique).containsIgnoreCase(q);
 }
 int rhythmStepCount() const {int n=0;for(int j=0;j<16;++j)if(rhythmMask&(1u<<j))++n;return n;}
 int rhythmBestDistance() const {int best=17;for(int i=0;i<grooveCount;++i)if(grooveBaseVisible(i))best=juce::jmin(best,rhythmDistance(i));return best;}
 int rhythmDistance(int id) const{int d=0;for(int j=0;j<16;++j)if(bool(rhythmMask&(1u<<j))!=grooveVisualNote(id,j,0))++d;return d;}
 bool grooveVisible(int i) const{
  if(!grooveBaseVisible(i))return false;if(!rhythmMask)return true;return rhythmDistance(i)==rhythmBestDistance();
 }
 void setRhythmStep(int i){if(i<0||i>=16)return;rhythmMask^=(1u<<i);refreshGrooveSelection();repaint();}
 void clearRhythm(){rhythmMask=0;refreshGrooveSelection();repaint();}
 void startGroovePreview(){if(grooveVisible(grooveSelected)){const auto& d=grooveBank[size_t(grooveSelected)];TrackClip c{u(d.name),d.bars,grooveSelected,grooveVariation,grooveSwing,grooveHuman,grooveTempo};if(startLocal(notesForClip(c),c.capacity(),grooveTempo,true,2))groovePreviewStart=juce::Time::getMillisecondCounterHiRes();}}
 void toggleGroovePreview(){if(groovePlaying)stopLocal();else startGroovePreview();repaint();}
 void selectGroove(int i){if(!grooveVisible(i))return;if(grooveSelected!=i){grooveTempo=grooveBank[size_t(i)].tempo;grooveNotice.clear();}grooveSelected=i;groovePlaying=false;if(grooveAuto)startGroovePreview();}
 void refreshGrooveSelection(){groovePage=0;if(grooveVisible(grooveSelected))return;groovePlaying=false;grooveSelected=-1;for(int i=0;i<grooveCount;++i)if(grooveVisible(i)){selectGroove(i);break;}}
 void resetGrooveFilters(){rhythmMask=0;grooveNotice.clear();grooveGenre=grooveTechnique=grooveSection=grooveSignature=grooveTempoFilter=0;grooveOnlyFavourites=false;grooveSearch.setText("",false);refreshGrooveSelection();}
 void chooseGrooveFilter(int kind){auto opts=grooveOptions(kind);juce::PopupMenu m;for(int i=0;i<opts.size();++i)m.addItem(i+1,opts[i],true,grooveFilterValue(kind)==i);
  m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this),[safe=juce::Component::SafePointer<FoundationEditor>(this),kind,opts](int result){if(safe==nullptr||result<1||result>opts.size()||safe->tab!=1||safe->presetOpen)return;safe->grooveFilterValue(kind)=result-1;safe->refreshGrooveSelection();safe->repaint();});}
 bool grooveCanPlace(int i,int bar) const{return grooveVisible(i)&&canPlaceClip(trackClips,bar,grooveBank[size_t(i)].bars);}
 bool grooveCanInsert(int i) const{return grooveCanPlace(i,selectedBar);}
 bool insertGroove(int i,int bar){
  if(!grooveCanPlace(i,bar)){grooveNotice=u("Emplacement indisponible : chevauchement ou fin de piste.");repaint();return false;}
  const auto& d=grooveBank[size_t(i)];TrackClip c{u(d.name),d.bars,i,grooveVariation,grooveSwing,grooveHuman,grooveTempo};
  if(!putClip(bar,c))return false;selectedBar=bar;grooveNotice=u("Groove ajouté : mesure ")+juce::String(bar+1)+" / "+juce::String(d.bars)+u(" mesures.");return true;
 }
 void similarGrooves(){if(!grooveVisible(grooveSelected))return;auto genre=u(grooveBank[size_t(grooveSelected)].genre);resetGrooveFilters();for(int i=1;i<int(grooveGenres.size());++i)if(u(grooveGenres[size_t(i)])==genre){grooveGenre=i;break;}refreshGrooveSelection();}
 static R grooveSliderBounds(int i){return R(1190,480.0f+38.0f*i,290,18);}
 void setGrooveSlider(int i,float x){auto r=grooveSliderBounds(i);float v=juce::jlimit(0.0f,1.0f,(x-r.getX())/r.getWidth());if(i==0){grooveTempo=40+juce::roundToInt(v*200);if(groovePlaying)startGroovePreview();}else if(i==1)grooveSwing=juce::roundToInt(v*100);else grooveHuman=juce::roundToInt(v*100);}
 void beginGrooveDrag(int i){selectGroove(i);if(!grooveVisible(i)||collapsed)return;grooveDragItem=i;grooveDragOrigin=hover;grooveDragPoint=hover;grooveDragging=false;}
 void updateGrooveDrag(juce::Point<float> pos){grooveDragPoint=pos;if(pos.getDistanceFrom(grooveDragOrigin)>5)grooveDragging=true;repaint();}
 void finishGrooveDrag(juce::Point<float> pos){if(grooveDragging&&!collapsed&&R(159,809,1355.2f,61).contains(pos))insertGroove(grooveDragItem,juce::jlimit(0,15,int((pos.x-159)/84.7f)));grooveDragItem=-1;grooveDragging=false;repaint();}
 static bool grooveVisualNote(int id,int step,int variation){return id>=9?bool(liberty::bass::grooves::mask(id,0,variation)&(1u<<step)):(step+id+variation)%7!=6;}
 static float grooveVisualPitch(int id,int step,int variation){return id>=9?(64.f-liberty::bass::grooves::pitch(id,0,step,variation))/36.f:.30f+.115f*((step*3+id+variation)%5);}
 static float grooveVisualOffset(int id,int j,int swing,int human){return juce::jlimit(0.0f,.20f,(j%2?swing*.0015f:0.0f)+human*.0005f*float((id+j*5)%3));}
 void groovePreviewGrid(juce::Graphics& g,R r,int id){
  box(g,r,bg,border,3);if(id<0)return;const auto& d=grooveBank[size_t(id)];auto inner=r.reduced(7,8).withTrimmedBottom(13);float step=inner.getWidth()/16;
  for(int i=0;i<=16;++i){g.setColour(i%4==0?border.brighter(.22f):border.withAlpha(.65f));g.drawVerticalLine(int(inner.getX()+step*i),inner.getY(),inner.getBottom());}g.setColour(border.withAlpha(.65f));for(int j=0;j<=4;++j)g.drawHorizontalLine(int(inner.getY()+inner.getHeight()*j/4),inner.getX(),inner.getRight());
  for(int j=0;j<16;++j){if(!grooveVisualNote(id,j,grooveVariation))continue;float x=inner.getX()+step*(j+grooveVisualOffset(id,j,grooveSwing,grooveHuman))+1;float y=inner.getY()+inner.getHeight()*grooveVisualPitch(id,j,grooveVariation);g.setColour(copper.withAlpha(j%3==0?.95f:.72f));g.fillRoundedRectangle(R(x,y,juce::jmax(0.0f,juce::jmin(step*.78f,inner.getRight()-x)),5),1);}
  for(int i=0;i<d.bars;++i)label(g,juce::String(i+1).paddedLeft('0',2),R(inner.getX()+i*inner.getWidth()/d.bars,inner.getBottom()+1,inner.getWidth()/d.bars,12),9,muted);
  if(groovePlaying){double beats=d.bars*juce::String(d.sig).getIntValue();double duration=juce::jmax(1.0,beats*60000.0/grooveTempo);float progress=float(std::fmod(juce::jmax(0.0,juce::Time::getMillisecondCounterHiRes()-groovePreviewStart),duration)/duration);g.setColour(ice);g.drawVerticalLine(int(inner.getX()+progress*inner.getWidth()),inner.getY(),inner.getBottom());}
 }
 void grooves(juce::Graphics& g){
  box(g,{20,138,1500,550},bg,border,4);tracked(g,"02 / SONGWRITING",{41,150,170,23},11,copper);box(g,{213,152,75,18},bg,border,3);g.setColour(ice);g.fillEllipse(220,159,4,4);tracked(g,u("APERÇU"),{228,152,56,18},9,muted);label(g,"Navigateur de grooves",{41,176,565,39},28,ink,true);label(g,u("Trouvez le mouvement juste, du premier motif au dernier refrain."),{41,216,590,20},14,muted);
  {R r(1236,194,152,32);box(g,r,rhythmOpen?panel.overlaidWith(copper.withAlpha(.16f)):panel,rhythmOpen?copper.darker(.3f):border,3);g.setColour(rhythmOpen?copper:muted);juce::Path wave;wave.startNewSubPath(1246,210);wave.lineTo(1250,210);wave.lineTo(1253,204);wave.lineTo(1257,216);wave.lineTo(1260,210);wave.lineTo(1265,210);g.strokePath(wave,juce::PathStrokeType(1.3f));label(g,u("Recherche rythmique"),{1270,194,114,32},11,rhythmOpen?copper:ink,true);hit(r,[this]{rhythmOpen=!rhythmOpen;if(!rhythmOpen)clearRhythm();});}
  button(g,{1395,194,101,32},u("Aperçu auto"),grooveAuto,[this]{grooveAuto=!grooveAuto;if(grooveAuto)startGroovePreview();else groovePlaying=false;});
  if(rhythmOpen){tracked(g,u("RYTHME / 16 PAS"),{645,174,160,18},10,copper);const int best=rhythmBestDistance();label(g,rhythmMask?(best<=16?juce::String(rhythmStepCount())+u(" pas actifs  ·  Correspondance ")+juce::String(16-best)+"/16":u("Aucun résultat")):u("Cliquez sur les pas pour rechercher"),{810,174,413,18},11,muted,false,juce::Justification::centredRight);for(int j=0;j<16;++j){R r(645+30.0f*j,196,26,29);bool on=(rhythmMask&(1u<<j))!=0;box(g,r,on?copper:(j%4==0?panel.brighter(.09f):panel),j%4==0?copper.darker(.3f):border,3);if(on){g.setColour(bg.withAlpha(.25f));g.fillRoundedRectangle(r.withTrimmedTop(23).reduced(3,1),1);}label(g,juce::String(j+1),r,10,on?bg:muted,true,juce::Justification::centred);hit(r,[this,j]{setRhythmStep(j);});}button(g,{1130,196,92,29},u("Effacer"),false,[this]{clearRhythm();});}
  box(g,{41,242,217,412});box(g,{53,250,24,24},bg,border,3);tracked(g,"01",{53,250,24,24},10,copper,juce::Justification::centred);label(g,"Filtres",{85,247,72,30},13,ink,true);button(g,{165,248,81,27},u("Réinitialiser"),false,[this]{resetGrooveFilters();});
  tracked(g,"GENRE MUSICAL",{53,284,190,20},10,muted);
  for(int i=0;i<int(grooveGenres.size());++i){float x=53+65.0f*(i%3),y=309+33.0f*(i/3);R r(x,y,62,29);bool active=grooveGenre==i;box(g,r,active?panel.overlaidWith(copper.withAlpha(.16f)):(r.contains(hover)?panel.brighter(.05f):panel.darker(.06f)),active?copper.darker(.30f):border,3);label(g,u(grooveGenres[size_t(i)]),r.reduced(3,0),11,active?copper:ink,active,juce::Justification::centred);hit(r,[this,i]{grooveGenre=i;refreshGrooveSelection();});}
  g.setColour(border);g.drawHorizontalLine(511,53,246);
  const char* labels[]={"Technique","Section","Signature","Tempo"};
  for(int i=0;i<4;++i){float fx=53+(i%2)*98,fy=518+(i/2)*45;label(g,labels[i],{fx,fy,94,15},10,muted);button(g,{fx,fy+16,94,26},grooveOptions(i)[grooveFilterValue(i)],grooveFilterValue(i)!=0,[this,i]{chooseGrooveFilter(i);});}
  button(g,{53,615,193,29},u("Favoris uniquement"),grooveOnlyFavourites,[this]{grooveOnlyFavourites=!grooveOnlyFavourites;refreshGrooveSelection();});
  box(g,{269,242,894,412});box(g,{279,248,591,29},bg,border,3);g.setColour(muted);g.drawEllipse(289,256,9,9,1.3f);g.drawLine(296,263,301,268,1.3f);int count=0;for(int i=0;i<grooveCount;++i)if(grooveVisible(i))++count;tracked(g,juce::String(count).paddedLeft('0',2)+u(" RÉSULTATS"),{991,248,157,30},10,muted,juce::Justification::centredRight);
  box(g,{278,282,876,30},bg.brighter(.04f),border,2);const char* headers[]={"NOM DU GROOVE","GENRE","SIGN.","BPM","MES.","STYLE","CX"};
  const float hx[]={326,540,625,685,742,797,962},hw[]={204,78,56,52,48,153,45};
  for(int i=0;i<7;++i)tracked(g,headers[i],{hx[i],283,hw[i],27},10,muted);
  const int pages=juce::jmax(1,(count+8)/9);groovePage=juce::jlimit(0,pages-1,groovePage);int shown=0;float ry=313;for(int i=0;i<grooveCount;++i){if(!grooveVisible(i))continue;if(shown++<groovePage*9)continue;if(shown>groovePage*9+9)break;const auto& d=grooveBank[size_t(i)];R row(278,ry,876,34);bool selected=grooveSelected==i;box(g,row,selected?bg.overlaidWith(copper.withAlpha(.16f)):(row.contains(hover)?panel:bg),border.withAlpha(.7f),1);
   if(selected){g.setColour(copper);g.fillRect(row.withWidth(2));}
   g.setColour(muted);for(int k=0;k<3;++k){g.fillEllipse(287,ry+10+k*5,2,2);g.fillEllipse(291,ry+10+k*5,2,2);}
   label(g,u(d.name),{326,ry,204,34},14,selected?copper:ink,true);label(g,u(d.genre),{540,ry,78,34},12,muted);label(g,d.sig,{625,ry,56,34},12,muted);label(g,juce::String(d.tempo),{685,ry,52,34},12,muted);label(g,juce::String(d.bars).paddedLeft('0',2),{742,ry,48,34},12,muted);label(g,u(d.technique),{797,ry,153,34},12,muted);
   for(int k=0;k<5;++k){g.setColour(k<d.complexity?copper:border);g.fillRect(962.0f+k*5,ry+21-k*2,3.0f,5.0f+k*2);}
   hit({278,ry,733,34},[this,i]{beginGrooveDrag(i);});
   {R r(1025,ry+4,33,26);g.setColour(grooveFavourites[size_t(i)]?copper:muted);juce::Path star;star.addStar(r.getCentre(),5,2.6f,6.0f,-juce::MathConstants<float>::halfPi);if(grooveFavourites[size_t(i)])g.fillPath(star);else g.strokePath(star,juce::PathStrokeType(1.1f));hit(r,[this,i]{grooveFavourites[size_t(i)]=!grooveFavourites[size_t(i)];if(grooveOnlyFavourites)refreshGrooveSelection();});}
   {R r(1093,ry+4,36,26);g.setColour(groovePlaying&&selected?ice:muted);float x=r.getCentreX(),y=r.getCentreY();if(groovePlaying&&selected){g.fillRect(R(x-4,y-5,2.5f,10));g.fillRect(R(x+1.5f,y-5,2.5f,10));}else{juce::Path playIcon;playIcon.addTriangle(x-3,y-5,x-3,y+5,x+5,y);g.strokePath(playIcon,juce::PathStrokeType(1.1f));}hit(r,[this,i]{if(grooveSelected==i&&groovePlaying)stopLocal();else{selectGroove(i);startGroovePreview();}});}ry+=34;
  }
  if(count==0)label(g,"Aucun groove ne correspond aux filtres.",{291,329,849,55},15,muted,false,juce::Justification::centred);
  g.setColour(border);g.drawHorizontalLine(622,279,1153);label(g,u("Glissez un groove dans la piste de composition."),{283,623,560,25},12,muted);button(g,{862,625,52,24},u("Préc."),false,[this]{groovePage=juce::jmax(0,groovePage-1);});label(g,juce::String(groovePage+1)+" / "+juce::String(pages),{920,625,140,24},12,ink,false,juce::Justification::centred);button(g,{1070,625,78,24},"Suiv.",false,[this,pages]{groovePage=juce::jmin(pages-1,groovePage+1);});
  box(g,{1173,242,326,412});box(g,{1187,250,24,24},bg,border,3);tracked(g,"03",{1187,250,24,24},10,copper,juce::Justification::centred);label(g,u("Aperçu du groove"),{1219,247,223,30},13,ink,true);g.setColour(border);g.drawHorizontalLine(282,1187,1488);bool valid=grooveVisible(grooveSelected);
  button(g,{1460,247,28,28},groovePlaying?"II":u("▶"),groovePlaying,valid?std::function<void()>([this]{toggleGroovePreview();}):std::function<void()>{});
  if(valid){const auto& d=grooveBank[size_t(grooveSelected)];tracked(g,u("FACTORY BANK / ")+u(d.genre).toUpperCase(),{1189,289,290,19},10,copper);label(g,u(d.name),{1189,311,290,35},23,ink,true);label(g,juce::String(d.sig)+"  /  "+juce::String(d.tempo)+" BPM  /  "+juce::String(d.bars)+u(" mesures"),{1189,350,290,20},12,muted);}
  else label(g,u("Aucun groove sélectionné"),{1189,310,290,50},17,muted,true);
  groovePreviewGrid(g,{1189,378,294,80},valid?grooveSelected:-1);
  const char* sl[]={"Tempo d'aperçu","Swing","Humanisation"};
  for(int i=0;i<3;++i){auto r=grooveSliderBounds(i);int value=i==0?grooveTempo:i==1?grooveSwing:grooveHuman;float t=i==0?float(value-40)/200:float(value)/100;label(g,u(sl[i]),{1190,r.getY()-19,205,18},12,muted);label(g,juce::String(value)+(i==0?" BPM":"%"),{1395,r.getY()-19,85,18},12,copper,true,juce::Justification::centredRight);g.setColour(bg);g.fillRoundedRectangle(R(r.getX(),r.getCentreY()-3,r.getWidth(),6),3);g.setColour(copper.withAlpha(valid?.85f:.25f));g.fillRoundedRectangle(R(r.getX(),r.getCentreY()-3,r.getWidth()*t,6),3);g.fillRoundedRectangle(R(r.getX()+r.getWidth()*t-4,r.getCentreY()-5,8,10),2);if(valid)hit(r,[this,i]{grooveSlider=i;setGrooveSlider(i,hover.x);});}
  label(g,"Variation",{1190,583,85,25},11,muted);button(g,{1278,583,202,25},grooveOptions(4)[grooveVariation],false,valid?std::function<void()>([this]{chooseGrooveFilter(4);}):std::function<void()>{});
  button(g,{1189,617,104,29},"Similaires",false,valid?std::function<void()>([this]{similarGrooves();}):std::function<void()>{});
  {R r(1301,617,181,29);bool enabled=grooveCanInsert(grooveSelected);box(g,r,enabled?copper:panel,enabled?copper.brighter(.10f):border,3);label(g,u("+ Ajouter à la piste"),r.reduced(5,0),12,enabled?bg:muted.withAlpha(.45f),true,juce::Justification::centred);if(enabled)hit(r,[this]{insertGroove(grooveSelected,selectedBar);});}
  g.setColour(ice.withAlpha(.8f));g.fillEllipse(42,669,4,4);label(g,grooveNotice.isNotEmpty()?grooveNotice:valid&&!grooveCanInsert(grooveSelected)?u("Sélectionnez un emplacement libre adapté à la longueur du groove."):u("Grooves MIDI intégrés · Préécoute sonore"),{53,659,1120,24},12,muted);tracked(g,"FACTORY BANK / STYLE",{1260,659,237,24},10,muted,juce::Justification::centredRight);
 }
 void libraryPanel(juce::Graphics& g){
  box(g,{20,138,1500,550},bg,border,4);label(g,u("Bibliothèques"),{42,155,900,42},28,ink,true);
  box(g,{42,220,900,430});label(g,u("Presets de basse intégrés"),{60,230,860,34},20,ink,true);
  for(int i=0;i<int(presets.size());++i){float y=277+i*49.f;box(g,{60,y,864,44},preset==i?panel.brighter(.10f):bg,border,3);label(g,u(presets[size_t(i)]),{72,y,365,44},16,ink,true);label(g,u(arts[size_t(presetArt[size_t(i)])]),{440,y,200,44},13,muted);button(g,{654,y+5,126,34},u("Écouter"),false,[this,i]{uiStore.audition(note,velocity,presetArt[size_t(i)]);});button(g,{790,y+5,120,34},"Charger",preset==i,[this,i]{selectPreset(i);});}
  box(g,{962,220,536,430});label(g,"Grooves MIDI",{982,234,496,45},22,ink,true);label(g,juce::String(grooveCount)+u(" grooves · 17 genres"),{982,293,496,42},19,copper,true);label(g,u("Préécoute, favoris, filtres et insertion dans la piste."),{982,345,496,35},14,muted);button(g,{982,398,496,44},u("Ouvrir les grooves"),false,[this]{resetGrooveFilters();setTab(1);});button(g,{982,455,496,44},u("Grooves favoris"),false,[this]{resetGrooveFilters();grooveOnlyFavourites=true;refreshGrooveSelection();setTab(1);});label(g,u("Sources : banque de basse intégrée et motifs MIDI originaux."),{982,540,496,50},13,muted);
 }
 void settingsPanel(juce::Graphics& g){
  box(g,{20,138,1500,550},bg,border,4);label(g,u("Réglages"),{42,155,900,42},28,ink,true);
  box(g,{42,220,696,430});label(g,"Lecture et jeu",{60,234,660,38},22,ink,true);
  label(g,"Tempo interne",{65,291,280,38},16,ink);button(g,{368,291,60,38},"-",false,[this]{bpm=juce::jmax(40,bpm-1);});label(g,juce::String(bpm)+" BPM",{435,291,190,38},19,copper,true,juce::Justification::centred);button(g,{631,291,70,38},"+",false,[this]{bpm=juce::jmin(240,bpm+1);});
  label(g,u("Vélocité de préécoute"),{65,352,280,38},16,ink);button(g,{368,352,60,38},"-",false,[this]{velocity=juce::jmax(1,velocity-5);});label(g,juce::String(velocity),{435,352,190,38},19,copper,true,juce::Justification::centred);button(g,{631,352,70,38},"+",false,[this]{velocity=juce::jmin(127,velocity+5);});
  button(g,{65,418,305,44},u("Lecture en boucle"),loop,[this]{loop=!loop;if(play)startTransport();});button(g,{390,418,311,44},u("Suivre la lecture"),follow,[this]{follow=!follow;});button(g,{65,480,636,44},u("Tester le son de basse"),false,[this]{uiStore.audition(note,velocity,art);});button(g,{65,542,636,44},u("Arrêter les préécoutes"),false,[this]{stopLocal();uiStore.stopAudition();});button(g,{65,598,636,38},songUsesActiveArt?u("SONG : articulation active"):u("SONG : articulations des notes"),songUsesActiveArt,[this]{songUsesActiveArt=!songUsesActiveArt;});
  box(g,{758,220,740,430});label(g,"Audio et mixage",{778,234,700,38},22,ink,true);auto* proc=getAudioProcessor();
  label(g,u("Fréquence audio : ")+juce::String(proc->getSampleRate(),0)+" Hz",{778,292,700,36},16,ink);label(g,u("Bloc audio : ")+juce::String(proc->getBlockSize())+u(" échantillons"),{778,340,700,36},16,ink);
  label(g,u("Les périphériques audio/MIDI sont gérés par l'hôte."),{778,390,700,38},14,muted);
  button(g,{778,449,330,44},u("Ouvrir le mixeur"),false,[this]{setTab(5);});button(g,{1128,449,350,44},u("Ouvrir les effets"),false,[this]{setTab(6);});
  button(g,{778,514,700,44},u("Rétablir le mixage DI neutre"),false,[this]{toneSettings=ToneSettings::preset(0);mixerSettings=MixerSettings::preset(0);});
  label(g,u("Les réglages de jeu et de mixage sont sauvegardés avec le projet."),{778,571,700,38},14,muted);
 }
 void grooveDragOverlay(juce::Graphics& g){if(tab!=1||presetOpen||!grooveDragging||grooveDragItem<0)return;if(!collapsed&&R(159,809,1355.2f,61).contains(grooveDragPoint)){int bar=juce::jlimit(0,15,int((grooveDragPoint.x-159)/84.7f));int len=grooveBank[size_t(grooveDragItem)].bars;auto col=grooveCanPlace(grooveDragItem,bar)?ice:juce::Colour(0xffcf7771);R target(159+84.7f*bar,809,84.7f*juce::jmin(len,16-bar)-2,61);g.setColour(col.withAlpha(.16f));g.fillRect(target);g.setColour(col);g.drawRect(target,1.5f);}R r(juce::jlimit(20.0f,1300.0f,grooveDragPoint.x+12),juce::jlimit(138.0f,860.0f,grooveDragPoint.y-12),210,28);box(g,r,bg.overlaidWith(copper.withAlpha(.25f)),copper,4);label(g,u(grooveBank[size_t(grooveDragItem)].name),r.reduced(8,0),12,ink,true);}


 // Graphical note editor. Independent demonstration phrase; no MIDI/audio output.

 static int editorStringForPitch(int pitch,int prefer=0){if(prefer>=0&&prefer<4&&pitch>=openNotes[size_t(prefer)]&&pitch-openNotes[size_t(prefer)]<=21)return prefer;for(int k=3;k>=0;--k)if(pitch>=openNotes[size_t(k)]&&pitch-openNotes[size_t(k)]<=21)return k;return -1;}
 static bool validEditNote(const EditNote& n){return n.start>=0&&n.start<128&&n.length>0&&n.length<=128-n.start&&n.pitch>=28&&n.pitch<=64&&n.vel>=1&&n.vel<=127&&n.art>=0&&n.art<22&&n.string>=0&&n.string<4&&editorStringForPitch(n.pitch,n.string)==n.string;}
 static EditNotes demoEditorNotes(){
  const int starts[]={0,5,8,12,16,22,25,30,32,38,41,45,48,55,59},lengths[]={4,2,3,3,5,2,4,2,5,2,3,2,5,3,4},pitches[]={40,40,43,45,47,45,43,40,45,43,45,47,48,47,40};
  EditNotes out;for(int i=0;i<15;++i)out.push_back({starts[i],lengths[i],pitches[i],i==3?110:85+(i*7)%28,i==3||i==9?10:i==7||i==13?5:0,editorStringForPitch(pitches[i])});return out;
 }
 EditNotes editorNotes=demoEditorNotes();
 int editorCapacity=64,editorMeter=0;bool editorMulti=false;std::vector<int> editorSelection;EditNotes editorDragGroup;std::vector<int> editorDragTargets;bool editorPendingToggle=false,editorDragMoved=false;bool editorMarquee=false;juce::Point<float> editorMarqueeStart{},editorMarqueeEnd{};
 int editorBoundBar=-1;TrackClip editorBoundClip{};EditNotes editorLoadedNotes{};juce::String editorLinkNotice;
 bool editorBindingValid()const{return editorBoundBar>=0&&editorBoundBar<16&&trackClips[size_t(editorBoundBar)]==editorBoundClip;}
 bool editorDraftDirty()const{return editorBoundBar>=0&&editorNotes!=editorLoadedNotes;}
 bool restoreEditorBinding(const juce::var& data){
  auto* o=data.getDynamicObject();if(!o)return false;auto v=o->getProperty("start");if(!v.isInt()&&!v.isInt64())return false;auto i=static_cast<juce::int64>(v);if(i<0||i>=16)return false;
  const auto& c=trackClips[size_t(i)];if(!o->hasProperty("uid")||!c.bars||c.capacity()!=editorCapacity||c.meter!=editorMeter||juce::JSON::toString(data,true)!=juce::JSON::toString(encodeClip(int(i),c),true)){editorLinkNotice=u("Liaison non restaurée : clip différent · brouillon conservé.");return false;}
  editorBoundBar=int(i);editorBoundClip=c;editorLoadedNotes=notesForClip(c);selectedBar=int(i);editorLinkNotice=u("Liaison restaurée · brouillon conservé.");return true;
 }
 static EditNotes notesForClip(const TrackClip& c){
  if(c.customNotes)return c.notes;if(c.groove<0){EditNotes out;for(int b=0;b<c.bars*16;b+=64)for(auto n:demoEditorNotes())if(n.start+b<c.bars*16){n.start+=b;n.length=juce::jmin(n.length,c.bars*16-n.start);out.push_back(n);}return out;}
  EditNotes out;if(c.groove>=9){liberty::bass::grooves::phrase(c.groove,c.variation,c.swing,c.human,[&](auto n){out.push_back({n.start,n.length,n.pitch,n.velocity,n.art,editorStringForPitch(n.pitch)});});return out;}for(int j=0;j<16;++j)if(grooveVisualNote(c.groove,j,c.variation)){int pitch=40+int(std::round((1.0f-grooveVisualPitch(c.groove,j,c.variation))*12.0f));int v=juce::jlimit(1,127,96+((j*5+c.groove)%5-2)*c.human/10);int at=juce::jlimit(0,c.bars*16-1,j*c.bars+juce::roundToInt(grooveVisualOffset(c.groove,j,c.swing,c.human)*c.bars));out.push_back({at,juce::jmin(juce::jmax(1,c.bars-1),c.bars*16-at),pitch,v,0,editorStringForPitch(pitch)});}return out;
 }
 bool editorLoadSelectedClip(){
  int i=clipAt(trackClips,selectedBar);if(i<0||editorDraftDirty())return false;
  editorBoundBar=i;editorBoundClip=trackClips[size_t(i)];editorCapacity=editorBoundClip.capacity();editorMeter=editorBoundClip.meter;editorSelection.clear();editorMulti=false;editorNotes=notesForClip(editorBoundClip);editorLoadedNotes=editorNotes;editorUndo.clear();editorRedo.clear();editorSelected=editorNotes.empty()?-1:0;editorStart=editorH=editorV=0;editorTop=52;editorReveal();editorLinkNotice=u("Clip chargé · modifications locales jusqu'à Appliquer.");repaint();return true;
 }
 bool editorApplyClip(){
  if(!editorBindingValid()||editorCapacity!=editorBoundClip.capacity()||editorMeter!=editorBoundClip.meter||!std::all_of(editorNotes.begin(),editorNotes.end(),[this](const EditNote& n){return validEditNote(n)&&n.start+n.length<=editorCapacity;}))return false;auto next=editorBoundClip;next.customNotes=true;next.notes=editorNotes;
  if(!putClip(editorBoundBar,next))return false;editorBoundClip=next;editorLoadedNotes=editorNotes;editorLinkNotice=u("Modifications appliquées au clip de la Song Track.");repaint();return true;
 }
 void editorDetach(){editorBoundBar=-1;editorBoundClip={};editorLoadedNotes.clear();editorLinkNotice=u("Brouillon indépendant conservé.");repaint();}

 std::vector<EditNotes> editorUndo,editorRedo;
 int editorSelected=3,editorTool=0,editorGrid=1,editorH=0,editorV=0;
 bool editorFretboard=false,editorDragging=false,editorDragSaved=false;
 int editorDragIndex=-1,editorDragKind=0,editorStart=0,editorTop=52;
 juce::Point<float> editorDragOrigin{};EditNote editorDragOriginal{};
 bool editorHasNote()const{return editorSelected>=0&&editorSelected<int(editorNotes.size());}
 void editorHistory(std::vector<EditNotes>& h){if(h.size()>=64)h.erase(h.begin());h.push_back(editorNotes);}
 void editorCheckpoint(){editorHistory(editorUndo);editorRedo.clear();}
 void editorNormalizeSelection(){editorSelection.erase(std::remove_if(editorSelection.begin(),editorSelection.end(),[this](int i){return i<0||i>=int(editorNotes.size());}),editorSelection.end());if(!editorHasNote())editorSelected=editorNotes.empty()?-1:0;}
 void editorUndoAction(){if(editorUndo.empty())return;editorHistory(editorRedo);editorNotes=editorUndo.back();editorUndo.pop_back();editorNormalizeSelection();repaint();}
 void editorRedoAction(){if(editorRedo.empty())return;editorHistory(editorUndo);editorNotes=editorRedo.back();editorRedo.pop_back();editorNormalizeSelection();repaint();}
 bool editorSet(int i,EditNote n){if(i<0||i>=int(editorNotes.size())||(!validEditNote(n)||n.start+n.length>editorCapacity)||editorNotes[size_t(i)]==n)return false;editorCheckpoint();editorNotes[size_t(i)]=n;repaint();return true;}
 std::vector<int> editorTargets()const{std::vector<int> out;if(editorMulti)for(int i:editorSelection)if(i>=0&&i<int(editorNotes.size())&&std::find(out.begin(),out.end(),i)==out.end())out.push_back(i);if(out.empty()&&editorHasNote())out.push_back(editorSelected);return out;}
 EditNotes editorTransform(const EditNotes& base,const std::vector<int>& ids,int ds,int dp,bool resize)const{
  if(ids.empty())return base;int minTime=-128,maxTime=128,minPitch=-64,maxPitch=64;
  for(int i:ids){if(i<0||i>=int(base.size()))return base;const auto& n=base[size_t(i)];minTime=juce::jmax(minTime,resize?1-n.length:-n.start);maxTime=juce::jmin(maxTime,editorCapacity-n.start-n.length);minPitch=juce::jmax(minPitch,28-n.pitch);maxPitch=juce::jmin(maxPitch,64-n.pitch);}
  ds=juce::jlimit(minTime,maxTime,ds);dp=juce::jlimit(minPitch,maxPitch,dp);auto out=base;
  for(int i:ids){auto& n=out[size_t(i)];if(resize)n.length+=ds;else{n.start+=ds;n.pitch+=dp;n.string=editorStringForPitch(n.pitch,n.string);}if(!validEditNote(n)||n.start+n.length>editorCapacity)return base;}return out;
 }
 bool editorCommitNotes(EditNotes next){if(next==editorNotes)return false;editorCheckpoint();editorNotes=std::move(next);repaint();return true;}
 void editorChange(int kind,int v){if(!editorHasNote())return;if(editorMulti&&editorTargets().size()>1&&(kind==0||kind==1)){const auto& n=editorNotes[size_t(editorSelected)];editorCommitNotes(editorTransform(editorNotes,editorTargets(),kind==1?v-n.length:0,kind==0?v-n.pitch:0,kind==1));editorReveal();return;}if((kind==2||kind==4)&&editorMulti&&!editorSelection.empty()){auto next=editorNotes;for(int i:editorSelection)if(i>=0&&i<int(next.size())){if(kind==2)next[size_t(i)].art=juce::jlimit(0,21,v);else next[size_t(i)].vel=juce::jlimit(1,127,v);}if(next!=editorNotes){editorCheckpoint();editorNotes=next;repaint();}return;}auto n=editorNotes[size_t(editorSelected)];if(kind==0){n.pitch=juce::jlimit(28,64,v);n.string=editorStringForPitch(n.pitch,n.string);}else if(kind==1)n.length=juce::jlimit(1,editorCapacity-n.start,v);else if(kind==2)n.art=juce::jlimit(0,21,v);else if(kind==3){if(v<0||v>3||editorStringForPitch(n.pitch,v)!=v)return;n.string=v;}else if(kind==4)n.vel=juce::jlimit(1,127,v);else if(kind==5)n.pitch=openNotes[size_t(n.string)]+juce::jlimit(0,21,v);editorSet(editorSelected,n);}
 void editorMenu(int kind){if(kind!=0&&!editorHasNote())return;juce::PopupMenu m;int index=editorSelected;
  if(kind==0){const char* names[]={"1/16","1/8","1/4","1/2"};for(int i=0;i<4;++i)m.addItem(i+1,names[i],true,editorGrid==(1<<i));}
  else if(kind==1){for(int i=0;i<22;++i)m.addItem(i+1,u(arts[size_t(i)]),true,editorNotes[size_t(index)].art==i);}
  else {const char* names[]={"Mi / E","La / A","Ré / D","Sol / G"};for(int i=0;i<4;++i)m.addItem(i+1,u(names[i]),editorStringForPitch(editorNotes[size_t(index)].pitch,i)==i,editorNotes[size_t(index)].string==i);}
  m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this),[safe=juce::Component::SafePointer<FoundationEditor>(this),kind,index](int r){if(safe==nullptr||r<=0||safe->tab!=2||safe->presetOpen)return;safe->syncUi();if(kind==0&&r<=4)safe->editorGrid=1<<(r-1);else if(index==safe->editorSelected){if(kind==1&&r<=22)safe->editorChange(2,r-1);else if(kind==2&&r<=4)safe->editorChange(3,r-1);}safe->publishUi();safe->repaint();});}
 int editorStepsPerBar()const{return editorMeter==0?16:12;}
 int editorPulseSteps()const{return editorMeter==2?6:4;}
 juce::String editorMeterLabel()const{return editorMeter==0?"4/4":editorMeter==1?"3/4":"6/8";}
 int editorSteps()const{return editorCapacity/(1<<editorH);}
 int editorRows()const{return editorV==0?16:editorV==1?12:8;}
 R editorGridBounds()const{return {114,348,1127,230};}
 R editorMarqueeBounds()const{return R(juce::jmin(editorMarqueeStart.x,editorMarqueeEnd.x),juce::jmin(editorMarqueeStart.y,editorMarqueeEnd.y),std::abs(editorMarqueeEnd.x-editorMarqueeStart.x),std::abs(editorMarqueeEnd.y-editorMarqueeStart.y)).getIntersection(editorGridBounds());}
 void editorUpdateMarquee(juce::Point<float> pos){editorMarqueeEnd=pos;auto r=editorMarqueeBounds();editorSelection.clear();if(r.getWidth()>2&&r.getHeight()>2)for(int i=0;i<int(editorNotes.size());++i)if(r.intersects(editorNoteBounds(editorNotes[size_t(i)])))editorSelection.push_back(i);editorSelected=editorSelection.empty()?-1:editorSelection.back();repaint();}
 void editorPage(int delta){editorStart=juce::jlimit(0,editorCapacity-editorSteps(),editorStart+delta*editorSteps());repaint();}
 void editorPitchPage(int delta){editorTop=juce::jlimit(28+editorRows()-1,64,editorTop+delta*editorRows());repaint();}

 void editorReveal(){if(!editorHasNote())return;const auto& n=editorNotes[size_t(editorSelected)];if(n.start<editorStart||n.start>=editorStart+editorSteps())editorStart=juce::jlimit(0,editorCapacity-editorSteps(),n.start-editorSteps()/2);if(n.pitch>editorTop||n.pitch<=editorTop-editorRows())editorTop=juce::jlimit(28+editorRows()-1,64,n.pitch+editorRows()/2);}
 void editorZoom(bool h){if(h){editorH=(editorH+1)%3;editorStart=0;}else{editorV=(editorV+1)%3;editorTop=editorV==0?52:juce::jlimit(28+editorRows()-1,64,editorHasNote()?editorNotes[size_t(editorSelected)].pitch+editorRows()/2:52);}editorReveal();repaint();}
 int editorStepAt(float x)const{auto r=editorGridBounds();return juce::jlimit(0,editorCapacity-1,editorStart+int((x-r.getX())*editorSteps()/r.getWidth()));}
 int editorPitchAt(float y)const{auto r=editorGridBounds();return juce::jlimit(28,64,editorTop-int((y-r.getY())*editorRows()/r.getHeight()));}
 R editorNoteBounds(const EditNote& n)const{auto r=editorGridBounds();float dx=r.getWidth()/editorSteps(),dy=r.getHeight()/editorRows();return {r.getX()+(n.start-editorStart)*dx,r.getY()+(editorTop-n.pitch)*dy+.35f,dx*n.length-1,dy-.7f};}
 void editorAdd(int step,int pitch){if(editorNotes.size()>=256||step<0||step>=editorCapacity)return;uiStore.audition(pitch,96,0);editorSelection.clear();step=(step/editorGrid)*editorGrid;EditNote n{step,juce::jmin(editorGrid,editorCapacity-step),pitch,96,0,editorStringForPitch(pitch)};if(!validEditNote(n))return;editorCheckpoint();editorNotes.push_back(n);editorSelected=int(editorNotes.size())-1;repaint();}
 void editorErase(int i){if(i<0||i>=int(editorNotes.size()))return;editorSelection.clear();editorCheckpoint();editorNotes.erase(editorNotes.begin()+i);editorSelected=juce::jmin(i,int(editorNotes.size())-1);repaint();}
 bool editorSplit(int i,int at){if(i<0||i>=int(editorNotes.size())||editorNotes.size()>=256)return false;auto n=editorNotes[size_t(i)];if(at<=n.start||at>=n.start+n.length)return false;editorSelection.clear();editorCheckpoint();editorNotes[size_t(i)].length=at-n.start;n.length-=at-n.start;n.start=at;editorNotes.push_back(n);editorSelected=int(editorNotes.size())-1;repaint();return true;}
 void editorQuantize(){if(!editorHasNote())return;auto next=editorNotes;for(int i:editorTargets()){auto& n=next[size_t(i)];n.start=juce::jlimit(0,((editorCapacity-n.length)/editorGrid)*editorGrid,juce::roundToInt(float(n.start)/editorGrid)*editorGrid);}editorCommitNotes(std::move(next));editorReveal();}
 void editorDuplicate(){auto ids=editorTargets();if(ids.empty()||editorNotes.size()+ids.size()>256)return;int first=editorCapacity,end=0;for(int i:ids){const auto& n=editorNotes[size_t(i)];first=juce::jmin(first,n.start);end=juce::jmax(end,n.start+n.length);}int delta=end-first;if(end+delta>editorCapacity)return;auto next=editorNotes;std::vector<int> copies;for(int i:ids){auto n=editorNotes[size_t(i)];n.start+=delta;copies.push_back(int(next.size()));next.push_back(n);}if(editorCommitNotes(std::move(next))){editorSelection=editorMulti?copies:std::vector<int>{};editorSelected=copies.back();editorReveal();repaint();}}
 void editorHumanise(){if(!editorHasNote())return;auto n=editorNotes[size_t(editorSelected)];n.vel=n.vel<=117?n.vel+7:n.vel-7;editorSet(editorSelected,n);}
 void editorLegato(){if(!editorHasNote())return;auto n=editorNotes[size_t(editorSelected)];int next=editorCapacity;for(const auto& other:editorNotes)if(other.start>n.start)next=juce::jmin(next,other.start);if(next<editorCapacity){n.length=next-n.start;n.art=9;editorSet(editorSelected,n);}}
 void editorFretSelect(int str,int fr){if(!editorHasNote()||str<0||str>3||fr<0||fr>21)return;auto n=editorNotes[size_t(editorSelected)];n.string=str;n.pitch=openNotes[size_t(str)]+fr;editorSet(editorSelected,n);editorReveal();uiStore.audition(n.pitch,n.vel,n.art);}
 void editorBeginDrag(int i,bool pendingToggle){
  editorDragging=true;editorDragSaved=false;editorDragMoved=false;editorPendingToggle=pendingToggle;editorDragIndex=i;editorDragOrigin=hover;editorDragOriginal=editorNotes[size_t(i)];editorDragGroup=editorNotes;editorDragTargets=editorTargets();editorDragKind=hover.x>=editorNoteBounds(editorDragOriginal).getRight()-5?1:0;
 }
 void editorClickNote(int i){if(i<0||i>=int(editorNotes.size()))return;
  if(editorTool==0||editorTool==1){const auto& n=editorNotes[size_t(i)];uiStore.audition(n.pitch,n.vel,n.art);}
  if(editorMulti&&editorTool==0){auto it=std::find(editorSelection.begin(),editorSelection.end(),i);if(it==editorSelection.end()){editorSelection.push_back(i);editorSelected=i;}else{editorSelected=i;editorBeginDrag(i,true);}repaint();return;}
  editorSelection.clear();editorSelected=i;if(editorTool==2){editorErase(i);return;}if(editorTool==3){editorSplit(i,editorStepAt(hover.x));return;}if(editorTool==4){editorLegato();return;}if(editorTool==0)editorBeginDrag(i,false);
 }
 void editorDrag(juce::Point<float> pos){
  if(editorDragIndex<0||editorDragIndex>=int(editorNotes.size())||editorDragTargets.empty())return;auto r=editorGridBounds();if(pos.getDistanceFrom(editorDragOrigin)>3)editorDragMoved=true;
  if(!editorDragMoved)return;int ds=juce::roundToInt((pos.x-editorDragOrigin.x)*editorSteps()/r.getWidth()/editorGrid)*editorGrid;int dp=-juce::roundToInt((pos.y-editorDragOrigin.y)*editorRows()/r.getHeight());
  auto next=editorTransform(editorDragGroup,editorDragTargets,ds,dp,editorDragKind==1);if(next==editorNotes)return;
  if(!editorDragSaved){editorCheckpoint();editorDragSaved=true;}editorNotes=std::move(next);repaint();
 }
 void editorFinishDrag(){if(editorPendingToggle&&!editorDragMoved&&editorDragIndex>=0){auto it=std::find(editorSelection.begin(),editorSelection.end(),editorDragIndex);if(it!=editorSelection.end())editorSelection.erase(it);editorSelected=editorSelection.empty()?-1:editorSelection.back();}editorDragging=false;editorDragIndex=-1;editorPendingToggle=false;editorDragTargets.clear();repaint();}
 static juce::Array<juce::var> encodeEditNotes(const EditNotes& notes){juce::Array<juce::var> out;for(const auto& n:notes){juce::Array<juce::var> a;for(int v:{n.start,n.length,n.pitch,n.vel,n.art,n.string})a.add(v);out.add(juce::var(a));}return out;}
 static bool decodeEditNotes(const juce::var& data,EditNotes& dest,int capacity=64){auto* a=data.getArray();if(!a||a->size()>256)return false;EditNotes next;for(const auto& entry:*a){auto* row=entry.getArray();if(!row||row->size()!=6)return false;int v[6];for(int i=0;i<6;++i){auto x=row->getReference(i);if(!x.isInt()&&!x.isInt64())return false;auto big=static_cast<juce::int64>(x);if(big<0||big>128)return false;v[i]=int(big);}EditNote n{v[0],v[1],v[2],v[3],v[4],v[5]};if(!validEditNote(n)||n.start+n.length>capacity)return false;next.push_back(n);}dest=next;return true;}
 juce::Array<juce::var> serializeEditorNotes()const{return encodeEditNotes(editorNotes);}
 bool restoreEditorNotes(const juce::var& data){if(!decodeEditNotes(data,editorNotes,editorCapacity))return false;editorNormalizeSelection();return true;}
 void editorIcon(juce::Graphics& g,R r,int k){bool active=editorTool==k;box(g,r,active?panel.overlaidWith(copper.withAlpha(.18f)):panel,active?copper:border,3);g.setColour(active?copper:muted);float x=r.getCentreX(),y=r.getCentreY();juce::Path p;
  if(k==0){p.startNewSubPath(x-5,y-7);p.lineTo(x+6,y+1);p.lineTo(x+1,y+2);p.lineTo(x-1,y+7);p.closeSubPath();}
  else if(k==1){p.startNewSubPath(x-6,y+5);p.lineTo(x+4,y-5);p.lineTo(x+7,y-2);p.lineTo(x-3,y+8);p.closeSubPath();}
  else if(k==2){p.startNewSubPath(x-7,y+2);p.lineTo(x+1,y-6);p.lineTo(x+7,y);p.lineTo(x-1,y+8);p.closeSubPath();}
  else if(k==3){g.drawEllipse(x-7,y+2,5,5,1.3f);g.drawEllipse(x+2,y+2,5,5,1.3f);p.startNewSubPath(x-3,y+2);p.lineTo(x+5,y-7);p.startNewSubPath(x+3,y+2);p.lineTo(x-5,y-7);}
  else{g.drawRoundedRectangle(R(x-7,y-3,9,6),3,1.4f);g.drawRoundedRectangle(R(x-2,y-3,9,6),3,1.4f);}
  g.strokePath(p,juce::PathStrokeType(1.3f));hit(r,[this,k]{editorTool=k;});}
 void editorInspector(juce::Graphics& g){
  box(g,{1252,295,246,358},panel,border,4);box(g,{1264,305,23,19},bg,border,2);tracked(g,"IN",{1264,305,23,19},9,copper,juce::Justification::centred);label(g,"Inspecteur de note",{1294,301,191,28},13,ink,true);
  box(g,{1264,344,222,54},bg,border,3);if(!editorHasNote()){label(g,u("Aucune note sélectionnée"),{1274,353,202,36},15,muted);return;}
  auto n=editorNotes[size_t(editorSelected)];label(g,editorMulti&&editorSelection.size()>1?u("Multi"):noteName(n.pitch),{1273,351,78,40},24,copper,true);tracked(g,editorMulti&&editorSelection.size()>1?juce::String(int(editorSelection.size()))+u(" NOTES"):juce::String("NOTE ACTIVE"),{1350,352,126,17},9,muted);label(g,juce::String(n.start/editorStepsPerBar()+1).paddedLeft('0',2)+":"+juce::String(n.start%editorStepsPerBar()/editorPulseSteps()+1).paddedLeft('0',2)+":"+juce::String(n.start%editorPulseSteps()+1).paddedLeft('0',2),{1350,370,125,18},12,ice,true);
  const char* names[]={"Hauteur MIDI","Longueur","Articulation","Corde"};for(int i=0;i<4;++i)label(g,u(names[i]),{1264,410+28.0f*i,112,25},12,muted);
  button(g,{1406,410,24,24},"-",false,[this,n]{editorChange(0,n.pitch-1);editorReveal();});label(g,editorMulti&&editorSelection.size()>1?juce::String("rel."):juce::String(n.pitch),{1431,410,28,24},12,ink,true,juce::Justification::centred);button(g,{1460,410,25,24},"+",false,[this,n]{editorChange(0,n.pitch+1);editorReveal();});
  button(g,{1406,438,24,24},"-",false,[this,n]{editorChange(1,n.length-1);});label(g,editorMulti&&editorSelection.size()>1?juce::String("rel."):juce::String(n.length),{1431,438,28,24},12,ink,true,juce::Justification::centred);button(g,{1460,438,25,24},"+",false,[this,n]{editorChange(1,n.length+1);});
  button(g,{1370,466,115,24},editorMulti&&editorSelection.size()>1&&std::any_of(editorSelection.begin(),editorSelection.end(),[this,n](int j){return j>=0&&j<int(editorNotes.size())&&editorNotes[size_t(j)].art!=n.art;})?u("Mixtes"):u(arts[size_t(n.art)]),false,[this]{editorMenu(1);});const char* str[]={"E / Mi","A / La","D / Ré","G / Sol"};button(g,{1370,494,115,24},u(str[n.string]),false,[this]{editorMenu(2);});
  for(int i=0;i<2;++i){float y=522+44.0f*i;int value=i==0?n.vel:n.pitch-openNotes[size_t(n.string)],max=i==0?127:21;label(g,i==0?u("Vélocité"):"Position de jeu",{1264,y,145,20},12,muted);label(g,i==0&&editorMulti&&editorSelection.size()>1&&std::any_of(editorSelection.begin(),editorSelection.end(),[this,n](int j){return j>=0&&j<int(editorNotes.size())&&editorNotes[size_t(j)].vel!=n.vel;})?u("Mixte"):juce::String(value)+(i==0?"":" fr"),{1413,y,72,20},12,copper,true,juce::Justification::centredRight);R r(1265,y+24,220,15);g.setColour(bg);g.fillRoundedRectangle(R(r.getX(),r.getCentreY()-2,r.getWidth(),4),2);g.setColour(copper);g.fillRoundedRectangle(R(r.getX()+r.getWidth()*value/max-4,r.getCentreY()-4,8,8),2);hit(r,[this,r,i,max]{int v=juce::roundToInt(juce::jlimit(0.0f,1.0f,(hover.x-r.getX())/r.getWidth())*max);editorChange(i==0?4:5,v);editorReveal();});}
 }
 void editorFretView(juce::Graphics& g){
  box(g,{42,295,1200,358},bg,border,4);label(g,"Manche / 4 cordes / 22 positions",{60,305,800,32},16,ink,true);label(g,u("Sélectionnez une case pour modifier la note active."),{60,339,1100,24},12,muted);
  const float x=105,y=386,w=1118,dx=w/22,dy=50;const char* names[]={"Mi","La","Ré","Sol"};
  for(int fr=0;fr<22;++fr)label(g,juce::String(fr),{x+dx*fr,y-24,dx,22},10,muted,false,juce::Justification::centred);
  for(int str=0;str<4;++str){label(g,u(names[str]),{56,y+str*dy,45,40},13,muted,true);for(int fr=0;fr<22;++fr){R r(x+dx*fr,y+str*dy,dx-2,40);bool on=editorHasNote()&&editorNotes[size_t(editorSelected)].string==str&&editorNotes[size_t(editorSelected)].pitch==openNotes[size_t(str)]+fr;box(g,r,on?copper:(fr==0?panel.brighter(.09f):panel),on?copper:border,2);if(fr==3||fr==5||fr==7||fr==9||fr==12||fr==15||fr==17||fr==19||fr==21){g.setColour(on?bg.withAlpha(.5f):muted.withAlpha(.45f));g.fillEllipse(r.getCentreX()-2,r.getBottom()-6,4,4);}label(g,noteName(openNotes[size_t(str)]+fr),r.reduced(2),10,on?bg:muted,on,juce::Justification::centred);if(editorHasNote())hit(r,[this,str,fr]{editorFretSelect(str,fr);});}}
 }
 void editorRoll(juce::Graphics& g){
  box(g,{42,295,1200,358},bg,border,4);auto r=editorGridBounds();float dx=r.getWidth()/editorSteps(),dy=r.getHeight()/editorRows();
  label(g,"BAR",{44,295,68,24},10,muted,true,juce::Justification::centred);label(g,"ACCORD",{44,322,68,26},10,muted,true,juce::Justification::centred);
  for(int j=0;j<editorSteps();++j){int step=editorStart+j;float x=r.getX()+dx*j;if(step%editorPulseSteps()==0)label(g,step%editorStepsPerBar()==0?juce::String(step/editorStepsPerBar()+1).paddedLeft('0',2):"."+juce::String(step%editorStepsPerBar()/editorPulseSteps()+1),{x+3,296,dx*editorPulseSteps()-4,20},10,muted,step%editorStepsPerBar()==0);if(step%editorStepsPerBar()==0||j==0){int end=juce::jmin(editorStart+editorSteps(),(step/editorStepsPerBar()+1)*editorStepsPerBar());const char* chord[]={"Em7","Gmaj7","Am7","Cmaj7"};box(g,{x,322,dx*(end-step)-1,26},bg.overlaidWith(copper.withAlpha(.17f)),border,1);label(g,editorBindingValid()?chordNames[size_t(editorBoundBar+step/editorStepsPerBar())]:juce::String(chord[(step/editorStepsPerBar())%4]),{x+5,322,dx*(end-step)-10,26},12,copper,true);}}
  for(int j=0;j<editorRows();++j){int pitch=editorTop-j;float y=r.getY()+dy*j;bool dark=pitch%12==1||pitch%12==3||pitch%12==6||pitch%12==8||pitch%12==10;g.setColour(dark?bg.darker(.17f):panel.darker(.08f));g.fillRect(R(r.getX(),y,r.getWidth(),dy));g.setColour(dark?panel.darker(.15f):panel.brighter(.045f));g.fillRect(R(43,y,69,dy));g.setColour(border.withAlpha(.65f));g.drawHorizontalLine(int(y+dy-1),43,112);hit({43,y,69,dy},[this,pitch]{uiStore.audition(pitch,velocity,art);});label(g,noteName(pitch),{45,y,64,dy},10,muted,false,juce::Justification::centredRight);g.setColour(border.withAlpha(.55f));g.drawHorizontalLine(int(y),43,r.getRight());}
  for(int j=0;j<=editorSteps();++j){int step=editorStart+j;g.setColour(step%editorStepsPerBar()==0?border.brighter(.25f):border.withAlpha(step%editorPulseSteps()==0?.8f:.26f));g.drawVerticalLine(int(r.getX()+dx*j),r.getY(),620);}
  hit(r,[this]{if(editorTool==1)editorAdd(editorStepAt(hover.x),editorPitchAt(hover.y));else {editorSelected=-1;editorSelection.clear();if(editorTool==0&&editorMulti){editorMarquee=true;editorMarqueeStart=editorMarqueeEnd=hover;}}});
  label(g,"ART.",{44,579,68,17},10,muted,true,juce::Justification::centred);label(g,editorExportHumanize?u("Vél. / exp."):u("Vélocité"),{44,598,68,24},10,muted,true,juce::Justification::centred);
  g.setColour(border);g.drawHorizontalLine(579,43,1241);g.drawHorizontalLine(598,43,1241);
  for(int i=0;i<int(editorNotes.size());++i){const auto& n=editorNotes[size_t(i)];auto nr=editorNoteBounds(n).getIntersection(r);if(nr.isEmpty())continue;bool selected=editorMulti?std::find(editorSelection.begin(),editorSelection.end(),i)!=editorSelection.end():i==editorSelected;auto c=n.art==5?juce::Colour(0xff867f9e):n.art>=10&&n.art<=13?ice.darker(.16f):juce::Colour(0xffc19b6b);
   g.setGradientFill(juce::ColourGradient(c.brighter(.17f),nr.getX(),nr.getY(),c.darker(.09f),nr.getX(),nr.getBottom(),false));g.fillRoundedRectangle(nr,1);g.setColour(c.brighter(.22f).withAlpha(.65f));g.drawHorizontalLine(int(nr.getY()+1),nr.getX()+1,nr.getRight()-1);g.setColour(selected?ink:c.darker(.2f));g.drawRoundedRectangle(nr,2,selected?1.5f:.6f);if(selected&&nr.getWidth()>12){g.setColour(ink.withAlpha(.7f));g.fillRect(nr.getRight()-3,nr.getY()+2,1.5f,juce::jmax(1.0f,nr.getHeight()-4));}if(nr.getWidth()>28)label(g,noteName(n.pitch),nr.reduced(3,0),11,bg,true);hit(nr,[this,i]{editorClickNote(i);});
   R vr(nr.getX(),620-20.0f*n.vel/127,nr.getWidth(),20.0f*n.vel/127);g.setColour(c.withAlpha(selected?.95f:.70f));g.fillRoundedRectangle(vr,1);if(editorExportHumanize){const auto ev=liberty::piano::velocity({n.start,n.length,n.pitch,n.vel,n.art},true);g.setColour(ice);g.drawHorizontalLine(juce::roundToInt(620-20.0f*ev/127),nr.getX(),nr.getRight());}hit({nr.getX(),598,nr.getWidth(),23},[this,i]{editorSelected=i;editorChange(4,juce::roundToInt((620-hover.y)*127/20));});
   if(n.art!=0){R ar(nr.getX(),580,nr.getWidth(),17);box(g,ar,c.withAlpha(.18f),c.withAlpha(.6f),2);label(g,n.art==5?"GHOST":n.art>=10&&n.art<=13?"SLIDE":u(arts[size_t(n.art)]),ar.reduced(2,0),8,c,true);hit(ar,[this,i]{editorSelected=i;editorMenu(1);});}
  }
  if(editorMarquee){auto mr=editorMarqueeBounds();g.setColour(ice.withAlpha(.12f));g.fillRect(mr);g.setColour(ice.withAlpha(.9f));g.drawRect(mr,1.0f);}
  button(g,{115,628,28,21},"<",false,editorStart>0?std::function<void()>([this]{editorPage(-1);}):std::function<void()>{});
  label(g,u("Mesures ")+juce::String(editorStart/editorStepsPerBar()+1)+" - "+juce::String((editorStart+editorSteps()-1)/editorStepsPerBar()+1)+" / "+juce::String(editorCapacity/editorStepsPerBar())+" · "+editorMeterLabel(),{148,628,240,21},11,muted);
  button(g,{393,628,28,21},">",false,editorStart+editorSteps()<editorCapacity?std::function<void()>([this]{editorPage(1);}):std::function<void()>{});
  button(g,{1045,628,28,21},"-",false,editorTop>28+editorRows()-1?std::function<void()>([this]{editorPitchPage(-1);}):std::function<void()>{});
  label(g,noteName(editorTop-editorRows()+1)+" / "+noteName(editorTop),{1077,628,123,21},10,muted,false,juce::Justification::centred);
  button(g,{1204,628,28,21},"+",false,editorTop<64?std::function<void()>([this]{editorPitchPage(1);}):std::function<void()>{});

 }
 liberty::piano::Profile editorProfile;
 bool editorProfileView=false;int editorProfileArt=0;
 static constexpr int editorMaxCurvePoints=512;
 bool editorMidiHasState()const{return editorExportHumanize||editorProfile!=liberty::piano::Profile{}||editorAutomation!=liberty::piano::Automation{};}
 juce::var editorMidiEncode()const{
  auto o=std::make_unique<juce::DynamicObject>();
  o->setProperty("schema",1);o->setProperty("nuance",editorExportHumanize);o->setProperty("enabled",editorProfile.enabled);o->setProperty("normal",editorProfile.normal);
  juce::Array<juce::var> keys,lanes;for(int key:editorProfile.switches)keys.add(key);
  for(const auto& lane:editorAutomation.lanes){juce::Array<juce::var> points;for(const auto& point:lane){juce::Array<juce::var> row;row.add(point.position);row.add(point.value);points.add(juce::var(row));}lanes.add(juce::var(points));}
  o->setProperty("keys",juce::var(keys));o->setProperty("bend",editorAutomation.bendRange);o->setProperty("lanes",juce::var(lanes));
  if(!editorAutomation.empty()){
   o->setProperty("ownerNotes",juce::var(encodeEditNotes(editorAutomationOwnerNotes)));o->setProperty("ownerMeter",editorAutomationOwnerMeter);o->setProperty("ownerCapacity",editorAutomationOwnerCapacity);o->setProperty("ownerClip",editorAutomationOwnerClip);
  }
  return juce::var(o.release());
 }
 bool editorMidiRestore(const juce::var& data){
  auto* o=data.getDynamicObject();if(!o)return false;
  auto schema=o->getProperty("schema"),nuance=o->getProperty("nuance"),enabled=o->getProperty("enabled"),normal=o->getProperty("normal"),range=o->getProperty("bend");
  if(!schema.isInt()||int(schema)!=1||!nuance.isBool()||!enabled.isBool()||!normal.isInt()||!range.isInt())return false;
  liberty::piano::Profile profile;profile.enabled=bool(enabled);profile.normal=int(normal);
  liberty::piano::Automation autoData;autoData.bendRange=int(range);
  auto keyData=o->getProperty("keys"),laneData=o->getProperty("lanes");auto* keys=keyData.getArray();auto* lanes=laneData.getArray();
  if(!keys||keys->size()!=22||!lanes||lanes->size()!=3)return false;
  for(int i=0;i<22;++i){const auto& k=keys->getReference(i);if(!k.isInt())return false;profile.switches[size_t(i)]=int(k);}
  if(!liberty::piano::validProfile(profile))return false;
  for(int i=0;i<3;++i){
   const auto& lane=lanes->getReference(i);auto* rows=lane.getArray();if(!rows||rows->size()>editorMaxCurvePoints)return false;
   for(const auto& row:*rows){auto* values=row.getArray();if(!values||values->size()!=2||!values->getReference(0).isInt()||!values->getReference(1).isInt())return false;
    autoData.lanes[size_t(i)].push_back({int(values->getReference(0)),int(values->getReference(1))});}
  }
  EditNotes owner;int meter=0,capacity=editorCapacity;juce::String clip;
  if(!autoData.empty()){
   auto m=o->getProperty("ownerMeter"),c=o->getProperty("ownerCapacity"),id=o->getProperty("ownerClip");
   if(!m.isInt()||!c.isInt()||!id.isString())return false;meter=int(m);capacity=int(c);clip=id.toString();
   if(meter<0||meter>2||clip.length()>32)return false;
   const int spb=meter==0?16:12;if(capacity!=2*spb&&capacity!=4*spb&&capacity!=8*spb)return false;
   if(!decodeEditNotes(o->getProperty("ownerNotes"),owner,capacity)||owner.empty())return false;
  }
  if(!liberty::piano::validAutomation(autoData,capacity))return false;
  editorProfile=profile;editorExportHumanize=bool(nuance);editorAutomation=std::move(autoData);
  editorAutomationOwnerNotes=std::move(owner);editorAutomationOwnerMeter=meter;editorAutomationOwnerCapacity=capacity;editorAutomationOwnerClip=clip;
  return true;
 }
 void editorProfileMenu(bool normal){
  const int artId=editorProfileArt;juce::PopupMenu m;
  if(!normal)m.addItem(1,u("Utiliser le keyswitch normal"),true,editorProfile.switches[size_t(artId)]<0);
  juce::PopupMenu low,high;
  for(int k=0;k<128;++k)if(liberty::piano::switchPitch(k)){
   auto& menu=k<28?low:high;menu.addItem(k+2,juce::String(k),true,k==(normal?editorProfile.normal:editorProfile.switches[size_t(artId)]));
  }
  m.addSubMenu(u("MIDI 0–27"),low);m.addSubMenu(u("MIDI 65–127"),high);
  m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this),[safe=juce::Component::SafePointer<FoundationEditor>(this),normal,artId](int r){
   if(safe==nullptr||r<=0||safe->tab!=2||!safe->editorProfileView)return;
   safe->syncUi();if(!safe->editorProfileView)return;
   if(normal){if(r<2||!liberty::piano::switchPitch(r-2))return;safe->editorProfile.normal=r-2;}
   else {if(r!=1&&!liberty::piano::switchPitch(r-2))return;safe->editorProfile.switches[size_t(artId)]=r==1?-1:r-2;}
   safe->publishUi();safe->repaint();
  });
 }
 void editorProfilePane(juce::Graphics& g){
  box(g,{42,295,1200,358},bg,border,4);
  button(g,{58,307,216,29},editorProfile.enabled?u("Keyswitches : actifs"):u("Keyswitches : inactifs"),editorProfile.enabled,[this]{editorProfile.enabled=!editorProfile.enabled;});
  button(g,{286,307,192,29},u("Normal : MIDI ")+juce::String(editorProfile.normal),false,[this]{editorProfileMenu(true);});
  button(g,{490,307,278,29},editorProfile.switches[size_t(editorProfileArt)]<0?u("Sélection : normal"):u("Sélection : MIDI ")+juce::String(editorProfile.switches[size_t(editorProfileArt)]),false,[this]{editorProfileMenu(false);});
  button(g,{780,307,164,29},u("Réinitialiser"),false,[this]{editorProfile={};});
  label(g,u("Profil utilisateur · canal 1 · notes de commande hors de la tessiture de basse · commandes à verrouillage"),{60,342,1150,22},12,muted);
  for(int i=0;i<22;++i){
   int k=editorProfile.switches[size_t(i)];float x=58+(i/8)*390.0f,y=372+(i%8)*32.0f;
   button(g,{x,y,380,29},u(arts[size_t(i)])+"  |  "+(k<0?u("Normal"):juce::String(k)),editorProfileArt==i,[this,i]{editorProfileArt=i;});
  }
  label(g,u("Les articulations simultanées incompatibles sont refusées. Compatibilité instrument à vérifier."),{60,631,1150,20},11,muted);
 }
 liberty::piano::Automation editorAutomation;
 EditNotes editorAutomationOwnerNotes;
 juce::String editorAutomationOwnerClip;
 int editorAutomationOwnerMeter=0,editorAutomationOwnerCapacity=0,editorAutomationLane=0,editorAutomationSelected=-1;
 bool editorAutomationView=false;
 juce::String editorAutomationClipKey()const{return editorBoundBar<0?juce::String{}:editorBoundClip.uid;}
 bool editorAutomationMatches()const{
  return editorAutomation.empty()||(editorAutomationOwnerNotes==editorNotes&&editorAutomationOwnerCapacity==editorCapacity&&editorAutomationOwnerMeter==editorMeter&&
   editorAutomationOwnerClip==editorAutomationClipKey()&&(editorBoundBar<0||editorBindingValid()));
 }
 void editorAutomationClear(){
  editorAutomation={};editorAutomationOwnerNotes.clear();editorAutomationOwnerClip.clear();editorAutomationSelected=-1;editorAutomationLane=0;editorExportNotice.clear();repaint();
 }
 bool editorAutomationSet(int position,int value){
  if(editorNotes.empty()||!editorAutomationMatches()||(editorBoundBar>=0&&!editorBindingValid()))return false;
  const bool first=editorAutomation.empty();
  const auto& points=editorAutomation.lanes[size_t(editorAutomationLane)];
  if(points.size()>=editorMaxCurvePoints&&std::none_of(points.begin(),points.end(),[position](const auto& p){return p.position==position;})){editorExportNotice=u("Limite de 512 points par courbe.");repaint();return false;}
  if(!liberty::piano::setPoint(editorAutomation,editorAutomationLane,position,value,editorCapacity))return false;
  if(first){editorAutomationOwnerNotes=editorNotes;editorAutomationOwnerCapacity=editorCapacity;editorAutomationOwnerMeter=editorMeter;editorAutomationOwnerClip=editorAutomationClipKey();}
  editorAutomationSelected=position;editorExportNotice.clear();repaint();return true;
 }
 void editorAutomationDelete(){
  if(!editorAutomationMatches())return;
  auto& lane=editorAutomation.lanes[size_t(editorAutomationLane)];
  lane.erase(std::remove_if(lane.begin(),lane.end(),[this](const auto& p){return p.position==editorAutomationSelected;}),lane.end());
  editorAutomationSelected=-1;editorExportNotice.clear();repaint();
 }
 void editorAutomationPane(juce::Graphics& g){
  using namespace liberty::piano;
  box(g,{42,295,1200,358},bg,border,4);
  const char* names[]={"Pitch Bend","Modulation (CC1)","Expression (CC11)"};
  for(int i=0;i<3;++i)button(g,{58+170.0f*i,307,164,29},names[i],editorAutomationLane==i,[this,i]{editorAutomationLane=i;editorAutomationSelected=-1;});
  button(g,{580,307,126,29},u("Plage ±")+juce::String(editorAutomation.bendRange),false,editorAutomationMatches()?std::function<void()>([this]{editorAutomation.bendRange=editorAutomation.bendRange==2?12:2;}):std::function<void()>{});
  button(g,{718,307,164,29},u("Supprimer point"),false,editorAutomationSelected>=0&&editorAutomationMatches()?std::function<void()>([this]{editorAutomationDelete();}):std::function<void()>{});
  button(g,{895,307,170,29},"Effacer les courbes",false,!editorAutomation.empty()?std::function<void()>([this]{editorAutomationClear();}):std::function<void()>{});
  label(g,editorAutomationMatches()?u("Courbes manuelles · canal 1 · brouillon courant · export uniquement"):u("Brouillon modifié : effacez les anciennes courbes avant de reprendre l'export."),{60,342,1150,22},13,editorAutomationMatches()?muted:copper);
  R area(116,385,1108,222);box(g,area,panel,border,2);
  const int end=editorCapacity*positionsPerStep;const int max=laneMaximum(editorAutomationLane);
  auto x=[&](int pos){return area.getX()+area.getWidth()*float(pos)/float(end);};
  auto y=[&](int val){return area.getBottom()-area.getHeight()*float(val)/float(max);};
  for(int i=0;i<=editorCapacity;i+=editorStepsPerBar()){
   const float ax=x(i*positionsPerStep);g.setColour(border);g.drawVerticalLine(int(ax),area.getY(),area.getBottom());
   if(i<editorCapacity)label(g,juce::String(i/editorStepsPerBar()+1),{ax+4,365,45,19},10,muted);
  }
  g.setColour(border.brighter(.3f));g.drawHorizontalLine(int(y(laneDefault(editorAutomationLane))),area.getX(),area.getRight());
  label(g,editorAutomationLane==bend?u("+")+juce::String(editorAutomation.bendRange):juce::String(max),{52,385,57,20},11,muted,false,juce::Justification::centredRight);
  label(g,editorAutomationLane==bend?u("−")+juce::String(editorAutomation.bendRange):juce::String(0),{52,587,57,20},11,muted,false,juce::Justification::centredRight);
  const auto& lane=editorAutomation.lanes[size_t(editorAutomationLane)];
  if(editorAutomationMatches()){
   juce::Path shape;shape.startNewSubPath(x(0),y(curveValue(lane,editorAutomationLane,0,end)));
   for(int pos=1;pos<=end;++pos)shape.lineTo(x(pos),y(curveValue(lane,editorAutomationLane,pos,end)));
   g.setColour(lane.empty()?muted:ice);g.strokePath(shape,juce::PathStrokeType(1.7f));
   for(const auto& p:lane){g.setColour(p.position==editorAutomationSelected?copper:ice);g.fillEllipse(x(p.position)-3,y(p.value)-3,6,6);}
   if(!editorNotes.empty())hit(area,[this,area,end,max]{
    const int pos=juce::jlimit(0,end-1,juce::roundToInt((hover.x-area.getX())/area.getWidth()*end));
    const int val=juce::jlimit(0,max,juce::roundToInt((area.getBottom()-hover.y)/area.getHeight()*max));
    // Click near an existing point to select it, otherwise insert/replace.
    const auto& points=editorAutomation.lanes[size_t(editorAutomationLane)];
    for(const auto& point:points){
     const float px=area.getX()+area.getWidth()*point.position/float(end),py=area.getBottom()-area.getHeight()*point.value/float(max);
     if(std::abs(hover.x-px)<=5&&std::abs(hover.y-py)<=5){editorAutomationSelected=point.position;return;}
    }
    editorAutomationSet(pos,val);
   });
  }
  label(g,u("Cliquez pour créer un point · sélectionnez un point pour le supprimer · retour neutre en fin de clip"),{60,614,1150,26},12,muted);
 }
 bool editorExportHumanize=false,editorExportPending=false;
 juce::String editorExportNotice;
 std::unique_ptr<juce::FileChooser> editorExportChooser;
 liberty::piano::Result editorRenderMidi()const{
  std::vector<liberty::piano::Note> notes;
  for(const auto& n:editorNotes)notes.push_back({n.start,n.length,n.pitch,n.vel,n.art});
  if(!editorAutomationMatches())return {{}, "stale MIDI automation"};
  return liberty::piano::render(notes,{editorBindingValid()?editorBoundClip.tempo:bpm,editorMeter,editorCapacity,editorExportHumanize},editorAutomation,editorProfile);
 }
 bool editorLiveArmed=false,editorLiveNuance=false;
 EditNotes editorLiveNotes;
 liberty::piano::Automation editorLiveAutomation;
 liberty::piano::Profile editorLiveProfile;
 juce::String editorLiveClip;
 int editorLiveMeter=0,editorLiveCapacity=0;
 void editorLiveDisarm(){
  if(!editorLiveArmed&&!uiStore.liveArmed)return;
  uiStore.liveMidi.disarm();editorLiveArmed=false;uiStore.liveArmed=false;uiStore.liveArmBytes.clear();
 }
 void editorLiveCheck(){
  if(editorLiveArmed&&(editorLiveNotes!=editorNotes||editorLiveAutomation!=editorAutomation||editorLiveProfile!=editorProfile||editorLiveNuance!=editorExportHumanize||
   editorLiveMeter!=editorMeter||editorLiveCapacity!=editorCapacity||editorLiveClip!=editorAutomationClipKey()||(editorBoundBar>=0&&!editorBindingValid()))){
   editorLiveDisarm();editorExportNotice=u("MIDI hôte désarmé : brouillon modifié.");repaint();
  }
 }
 void editorLiveSnapshot(){
  editorLiveNotes=editorNotes;editorLiveAutomation=editorAutomation;editorLiveProfile=editorProfile;editorLiveNuance=editorExportHumanize;
  editorLiveMeter=editorMeter;editorLiveCapacity=editorCapacity;editorLiveClip=editorAutomationClipKey();
 }
 void editorLiveRestoreArm(){
  if(!uiStore.liveArmed)return;
  if(uiStore.liveArmEpoch!=uiStore.liveMidi.epoch.load(std::memory_order_acquire)||uiStore.liveArmClip!=editorAutomationClipKey()||(editorBoundBar>=0&&!editorBindingValid())||
     editorRenderMidi().bytes!=uiStore.liveArmBytes){editorLiveDisarm();return;}
  editorLiveSnapshot();editorLiveArmed=true;editorExportNotice=u("MIDI hôte armé · départ PPQ 0.");
 }
 bool editorLiveArm(){
  if(editorLiveArmed){editorLiveDisarm();editorExportNotice.clear();return false;}
  if(editorBoundBar>=0&&!editorBindingValid()){editorExportNotice=u("MIDI hôte refusé : liaison invalide.");return false;}
  liberty::bass::ArtPlan soundPlan;
  auto& plan=soundPlan.midi;
  for(const auto& n:editorNotes)if(!soundPlan.add(n.start,n.length,n.pitch,n.art)){
   editorExportNotice=u("MIDI hôte refusé : articulation invalide.");return false;
  }
  const auto rendered=editorRenderMidi();
  if(!liberty::live::compile(rendered,plan,editorAutomation.bendRange,uiStore.liveMidi.epoch.load(std::memory_order_acquire))){
   editorExportNotice=u("MIDI hôte refusé : brouillon invalide.");return false;
  }
  editorLiveSnapshot();uiStore.liveArmBytes=rendered.bytes;uiStore.liveArmClip=editorAutomationClipKey();uiStore.liveArmEpoch=plan.epoch;uiStore.liveArmed=true;
  uiStore.liveMidi.publish(soundPlan);editorLiveArmed=true;editorExportNotice=u("MIDI hôte armé · départ PPQ 0.");return true;
 }
 void editorExportMidi(){
  if(editorExportPending)return;
  auto result=editorRenderMidi();
  if(!result.error.empty()){editorExportNotice=!editorAutomationMatches()?u("Courbes à effacer : brouillon modifié."):u("Export refusé : notes ou courbes invalides.");repaint();return;}
  editorExportChooser=std::make_unique<juce::FileChooser>(u("Exporter le brouillon MIDI"),juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("Liberty-Basse.mid"),"*.mid");
  editorExportPending=true;
  editorExportChooser->launchAsync(juce::FileBrowserComponent::saveMode|juce::FileBrowserComponent::canSelectFiles|juce::FileBrowserComponent::warnAboutOverwriting,
   [safe=juce::Component::SafePointer<FoundationEditor>(this),bytes=std::move(result.bytes)](const juce::FileChooser& chooser){
    if(safe==nullptr)return;
    safe->editorExportPending=false;
    auto file=chooser.getResult();if(file==juce::File{})return;
    if(!file.hasFileExtension("mid;midi")){safe->editorExportNotice=u("Extension .mid requise.");safe->repaint();return;}
    // Atomic replacement, after the chooser's overwrite confirmation.
    juce::TemporaryFile temp(file);
    const bool ok=temp.getFile().replaceWithData(bytes.data(),bytes.size())&&temp.overwriteTargetFileWithTemporary();
    safe->editorExportNotice=ok?u("Fichier MIDI exporté."):u("Échec de l'écriture MIDI.");
    safe->repaint();
   });
 }
 void noteEditor(juce::Graphics& g){
  box(g,{20,138,1500,550},bg,border,4);tracked(g,"03 / ARRANGEMENT",{42,151,170,23},11,copper);box(g,{213,152,75,18},bg,border,3);g.setColour(ice);g.fillEllipse(220,159,4,4);tracked(g,u("APERÇU"),{228,152,56,18},9,muted);
  label(g,u("Éditeur de grille"),{42,176,680,39},28,ink,true);label(g,u("Façonnez chaque note, geste et nuance de votre ligne de basse."),{42,216,680,20},14,muted);
  button(g,{740,151,204,29},u("Profil MIDI"),editorProfileView,[this]{editorProfileView=!editorProfileView;editorAutomationView=false;});
  button(g,{1125,151,186,29},editorLiveArmed?u("MIDI hôte : armé"):u("MIDI hôte : arrêt"),editorLiveArmed,[this]{editorLiveArm();});
  button(g,{740,190,204,35},u("Courbes MIDI"),editorAutomationView,[this]{editorAutomationView=!editorAutomationView;editorProfileView=false;});
  button(g,{952,190,167,35},editorExportHumanize?u("Nuance MIDI : oui"):u("Nuance MIDI : non"),editorExportHumanize,[this]{editorExportHumanize=!editorExportHumanize;editorExportNotice.clear();});
  button(g,{1125,190,186,35},"Exporter MIDI",false,(editorNotes.empty()||editorExportPending)?std::function<void()>{}:std::function<void()>([this]{editorExportMidi();}));
  button(g,{1321,190,88,35},"Piano roll",!editorFretboard&&!editorAutomationView&&!editorProfileView,[this]{editorFretboard=false;editorAutomationView=editorProfileView=false;});button(g,{1414,190,84,35},"Manche",editorFretboard&&!editorAutomationView&&!editorProfileView,[this]{editorFretboard=true;editorAutomationView=editorProfileView=false;});
  box(g,{42,242,1456,41},panel,border,4);for(int i=0;i<5;++i)editorIcon(g,{49+29.0f*i,247,26,31},i);
  button(g,{204,247,31,31},u("↶"),false,editorUndo.empty()?std::function<void()>{}:std::function<void()>{[this]{editorUndoAction();}});button(g,{238,247,31,31},u("↷"),false,editorRedo.empty()?std::function<void()>{}:std::function<void()>{[this]{editorRedoAction();}});
  label(g,"Grille",{276,247,41,31},11,muted);button(g,{319,247,54,31},"1/"+juce::String(16/editorGrid),false,[this]{editorMenu(0);});
  auto available=editorHasNote();button(g,{381,247,93,31},"Quantifier",false,available?std::function<void()>([this]{editorQuantize();}):std::function<void()>{});
  button(g,{482,247,27,31},"-",false,available?std::function<void()>([this]{editorChange(0,editorNotes[size_t(editorSelected)].pitch-1);editorReveal();}):std::function<void()>{});label(g,"1/2 ton",{513,247,37,31},10,muted);button(g,{551,247,27,31},"+",false,available?std::function<void()>([this]{editorChange(0,editorNotes[size_t(editorSelected)].pitch+1);editorReveal();}):std::function<void()>{});
  button(g,{585,247,83,31},"Dupliquer",false,available?std::function<void()>([this]{editorDuplicate();}):std::function<void()>{});button(g,{675,247,83,31},"Humaniser",false,available?std::function<void()>([this]{editorHumanise();}):std::function<void()>{});
  int target=clipAt(trackClips,selectedBar);bool load=target>=0&&!editorDraftDirty();
  button(g,{770,247,116,31},"Charger clip",false,load?std::function<void()>([this]{editorLoadSelectedClip();}):std::function<void()>{});
  button(g,{893,247,108,31},u("Appliquer"),editorBindingValid()&&editorDraftDirty(),editorBindingValid()?std::function<void()>([this]{editorApplyClip();}):std::function<void()>{});
  button(g,{1008,247,76,31},u("Délier"),false,editorBoundBar>=0?std::function<void()>([this]{editorDetach();}):std::function<void()>{});
  button(g,{1091,247,64,31},"Multi",editorMulti,[this]{editorMulti=!editorMulti;editorSelection.clear();if(editorMulti&&editorHasNote())editorSelection.push_back(editorSelected);editorTool=0;});button(g,{1160,247,76,31},"Tout",editorMulti&&editorSelection.size()==editorNotes.size(),[this]{editorMulti=true;editorTool=0;editorSelection.clear();for(int i=0;i<int(editorNotes.size());++i)editorSelection.push_back(i);editorSelected=editorNotes.empty()?-1:0;});
  for(int axis=0;axis<2;++axis){R r(1244+126.0f*axis,247,118,31);int v=axis==0?editorH:editorV;box(g,r,bg,border,3);label(g,axis==0?"H":"V",{r.getX()+5,247,14,31},10,muted,true);g.setColour(border);g.fillRoundedRectangle(R(r.getX()+22,261,40,3),1);g.setColour(copper);g.fillRoundedRectangle(R(r.getX()+22+17.0f*v,258,6,9),2);label(g,juce::String(axis==0?100*(1<<v):juce::roundToInt(1600.0f/editorRows()))+"%",{r.getX()+68,247,46,31},10,copper,true,juce::Justification::centredRight);hit(r,[this,axis]{editorZoom(axis==0);});}
  if(editorProfileView)editorProfilePane(g);else if(editorAutomationView)editorAutomationPane(g);else if(editorFretboard)editorFretView(g);else editorRoll(g);editorInspector(g);
  g.setColour(ice);g.fillEllipse(42,675,4,4);label(g,editorBoundBar>=0?(editorBindingValid()?u("Clip : ")+editorBoundClip.name+u(" · mesure ")+juce::String(editorBoundBar+1)+(editorDraftDirty()?u(" · brouillon modifié"):u(" · lié")):u("Clip remplacé ou supprimé · brouillon conservé · délier pour continuer")):u("Brouillon indépendant · sélectionnez un clip de 2, 4 ou 8 mesures puis Charger clip"),{52,661,850,28},12,muted);label(g,editorExportNotice.isEmpty()?u("Export grille MIDI · hôte sur demande"):editorExportNotice,{905,661,290,28},11,muted);tracked(g,juce::String(int(editorNotes.size()))+" NOTES / "+juce::String(editorCapacity/editorStepsPerBar())+" MES. · "+editorMeterLabel(),{1200,661,298,28},10,muted,juce::Justification::centredRight);
 }


 // DRUMS & KEYS — visual source analysis, deterministic demonstration phrases.
 static std::array<int,128> dkDefaultSteps(){std::array<int,128> out{};const int old[]={1,4,0,2};for(int i=0;i<32;++i)out[size_t(i*4)]=old[i%4];return out;}
 static std::array<int,8> dkDefaultHarmony(){return { (1<<4)|(1<<7)|(1<<11)|(1<<2), (1<<7)|(1<<11)|(1<<2)|(1<<6), (1<<9)|(1<<0)|(1<<4)|(1<<7), (1<<0)|(1<<4)|(1<<7)|(1<<11), (1<<4)|(1<<7)|(1<<11)|(1<<2), (1<<7)|(1<<11)|(1<<2)|(1<<6), (1<<9)|(1<<0)|(1<<4)|(1<<7), (1<<0)|(1<<4)|(1<<7)|(1<<11) };}
 std::array<int,128> dkSteps=dkDefaultSteps();
 static std::array<int,384> dkDefaultVelocities(){std::array<int,384> a{};a.fill(96);return a;}
 std::array<int,384> dkVelocities=dkDefaultVelocities();
 std::array<int,8> dkHarmony=dkDefaultHarmony(),dkRoots={4,7,9,0,4,7,9,0};
 std::array<int,5> dkValues={46,57,35,74,21};
 std::array<bool,6> dkFollow={true,true,false,true,true,false};
 int dkTake=0,dkVariation=0,dkSlider=-1,dkBars=4,dkPage=0,dkMeter=0;bool dkPlaying=false;
 double dkPreviewStart=0;juce::String dkDrumName,dkKeyName,dkNotice;
 std::unique_ptr<juce::FileChooser> dkChooser;
 int dkVisibleBars()const{return juce::jmin(4,dkBars);}
 int dkStepsPerBar()const{return dkMeter==0?16:12;}
 int dkPulseSteps()const{return dkMeter==2?6:4;}
 juce::String dkMeterLabel()const{return dkMeter==0?"4/4":dkMeter==1?"3/4":"6/8";}
 int dkSourceVelocity(int step,int bits)const{int v=0;for(int j=0;j<3;++j)if(bits&(1<<j))v=juce::jmax(v,dkVelocities[size_t(step*3+j)]);return v?v:96;}
 void dkInitSources(){dkSteps.fill(0);dkVelocities=dkDefaultVelocities();for(int b=0;b<8;++b)for(int j=0;j<dkStepsPerBar();j+=dkPulseSteps())dkSteps[size_t(b*dkStepsPerBar()+j)]=j==0?1:j==dkStepsPerBar()-dkPulseSteps()?2:4;dkHarmony=dkDefaultHarmony();dkRoots={4,7,9,0,4,7,9,0};dkDrumName.clear();dkKeyName.clear();dkPlaying=false;dkPage=0;}
 bool dkSetMeter(int m){if(m<0||m>2)return false;if(m==dkMeter)return true;if(dkDrumName.isNotEmpty()||dkKeyName.isNotEmpty()){dkNotice=u("Réinitialisez les sources avant de changer la signature.");repaint();return false;}dkMeter=m;dkInitSources();dkNotice=u("Signature ")+dkMeterLabel()+u(" · sources de démonstration réinitialisées.");repaint();return true;}
 int dkBeatMask(int beat)const{int out=0;for(int j=0;j<4;++j)out|=dkSteps[size_t(beat*4+j)];return out;}
 void dkSetBars(int bars){if(bars!=2&&bars!=4&&bars!=8)return;dkBars=bars;dkPage=0;dkPlaying=false;repaint();}
 void dkReset(){dkMeter=0;dkVelocities=dkDefaultVelocities();dkSteps=dkDefaultSteps();dkHarmony=dkDefaultHarmony();dkRoots={4,7,9,0,4,7,9,0};dkValues={46,57,35,74,21};dkFollow={true,true,false,true,true,false};dkTake=dkVariation=dkPage=0;dkBars=4;dkPlaying=false;dkDrumName.clear();dkKeyName.clear();dkNotice.clear();}
 static int dkDrumBit(int n){return n==35||n==36?1:n==38||n==40?2:n==42||n==44||n==46?4:0;}
 static int dkChordMask(int root,int type){
  static constexpr int masks[]={ (1<<0)|(1<<4)|(1<<7), (1<<0)|(1<<3)|(1<<7), (1<<0)|(1<<4)|(1<<7)|(1<<10), (1<<0)|(1<<4)|(1<<7)|(1<<11), (1<<0)|(1<<3)|(1<<7)|(1<<10), (1<<0)|(1<<3)|(1<<6), (1<<0)|(1<<5)|(1<<7), (1<<0)|(1<<2)|(1<<7), (1<<0)|(1<<4)|(1<<8), (1<<0)|(1<<3)|(1<<6)|(1<<10), (1<<0)|(1<<3)|(1<<7)|(1<<11), (1<<0)|(1<<4)|(1<<7)|(1<<9), (1<<0)|(1<<2)|(1<<4)|(1<<7), (1<<0)|(1<<2)|(1<<3)|(1<<7), (1<<0)|(1<<2)|(1<<4)|(1<<7)|(1<<10), (1<<0)|(1<<2)|(1<<3)|(1<<7)|(1<<10), (1<<0)|(1<<2)|(1<<4)|(1<<7)|(1<<11), (1<<0)|(1<<3)|(1<<6)|(1<<9) };
  int out=0;for(int n=0;n<12;++n)if(masks[type]&(1<<n))out|=1<<((n+root)%12);return out;
 }
 static std::pair<int,int> dkRecogniseChord(int mask,int bass){
  if(bass>=0&&bass<12)for(int t=0;t<18;++t)if(mask==dkChordMask(bass,t))return {bass,t};
  for(int r=0;r<12;++r)for(int t=0;t<18;++t)if(mask==dkChordMask(r,t))return {r,t};return {bass,-1};
 }
 static juce::String dkChordLabel(int mask,int bass){
  if(!mask||bass<0||bass>=12)return u("Vide");
  const char* names[]={"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};const char* suffix[]={"","m","7","maj7","m7","dim","sus4","sus2","aug","m7b5","mMaj7","6","add9","madd9","9","m9","maj9","dim7"};auto c=dkRecogniseChord(mask,bass);
  if(c.second<0)return juce::String(names[bass])+u(" / notes");
  return juce::String(names[c.first])+suffix[c.second]+(c.first!=bass?juce::String("/")+names[bass]:juce::String());
 }
 bool dkAnalyseMidi(juce::MidiFile& midi,int source,const juce::String& name){
  int ticks=midi.getTimeFormat();if(ticks<=0||source<0||source>1)return false;
  std::array<int,128> drums{};auto velocities=dkDefaultVelocities();std::array<int,8> harmony{},roots{},lowest{};roots.fill(-1);lowest.fill(128);const double barBeats=dkStepsPerBar()/4.0,limit=dkBars*barBeats;int accepted=0;bool channel10=false;
  for(int t=0;t<midi.getNumTracks();++t){auto* seq=midi.getTrack(t);if(!seq)continue;for(int e=0;e<seq->getNumEvents();++e){const auto& m=seq->getEventPointer(e)->message;if(m.isTimeSignatureMetaEvent()&&m.getTimeStamp()/ticks<limit){int n=0,d=0;m.getTimeSignatureInfo(n,d);if(n!=(dkMeter==0?4:dkMeter==1?3:6)||d!=(dkMeter==2?8:4)){dkNotice=u("Signature MIDI incompatible avec la sélection.");return false;}}}}
  if(source==0)for(int t=0;t<midi.getNumTracks();++t){auto* seq=midi.getTrack(t);if(!seq)continue;for(int e=0;e<seq->getNumEvents();++e){const auto& m=seq->getEventPointer(e)->message;double beat=m.getTimeStamp()/ticks;if(m.isNoteOn()&&m.getChannel()==10&&dkDrumBit(m.getNoteNumber())&&std::isfinite(beat)&&beat>=0&&beat<limit)channel10=true;}}
  for(int t=0;t<midi.getNumTracks();++t){auto* seq=midi.getTrack(t);if(!seq)continue;for(int e=0;e<seq->getNumEvents();++e){const auto& m=seq->getEventPointer(e)->message;if(!m.isNoteOn())continue;double beat=m.getTimeStamp()/ticks;if(!std::isfinite(beat)||beat<0||beat>=limit)continue;int step=int(beat),n=m.getNoteNumber();
   if(source==0){if(channel10&&m.getChannel()!=10)continue;int bit=dkDrumBit(n);if(bit){int at=juce::jlimit(0,dkBars*dkStepsPerBar()-1,int(beat*4)),row=bit==1?0:bit==2?1:2;auto& v=velocities[size_t(at*3+row)];int incoming=int(m.getVelocity());v=(drums[size_t(at)]&bit)?juce::jmax(v,incoming):incoming;drums[size_t(at)]|=bit;++accepted;}}
   else if(m.getChannel()!=10){int first=int(beat/barBeats),last=first;int endIndex=seq->getIndexOfMatchingKeyUp(e);if(endIndex>=0&&endIndex<seq->getNumEvents()){double end=seq->getEventPointer(endIndex)->message.getTimeStamp()/ticks;if(std::isfinite(end)&&end>beat)last=juce::jlimit(last,dkBars-1,int(std::ceil(juce::jmin(limit,end)/barBeats))-1);}
    for(int bar=first;bar<=last;++bar){harmony[size_t(bar)]|=1<<(n%12);if(n<lowest[size_t(bar)]){lowest[size_t(bar)]=n;roots[size_t(bar)]=n%12;}}++accepted;}
  }}
  if(!accepted)return false;
  if(source==0){dkSteps=drums;dkVelocities=velocities;dkDrumName=name.substring(0,80);}else{dkHarmony=harmony;dkRoots=roots;dkKeyName=name.substring(0,80);}dkPlaying=false;dkNotice=u("Source importée · ")+juce::String(dkBars)+u(" premières mesures en ")+dkMeterLabel()+". ";repaint();return true;
 }
 bool dkImport(const juce::File& file,int source){if(!file.hasFileExtension("mid;midi")||file.getSize()<=0||file.getSize()>2*1024*1024){dkNotice=u("Fichier MIDI invalide ou supérieur à 2 Mio.");repaint();return false;}juce::FileInputStream in(file);juce::MidiFile midi;if(!in.openedOk()||!midi.readFrom(in)||!dkAnalyseMidi(midi,source,file.getFileName())){dkNotice=u("Aucune note compatible dans la durée sélectionnée.");repaint();return false;}return true;}
 void dkChoose(int source){dkChooser=std::make_unique<juce::FileChooser>(u("Importer une source MIDI"),juce::File{},"*.mid;*.midi");dkChooser->launchAsync(juce::FileBrowserComponent::openMode|juce::FileBrowserComponent::canSelectFiles,[safe=juce::Component::SafePointer<FoundationEditor>(this),source](const juce::FileChooser& f){if(safe==nullptr||safe->tab!=3||safe->presetOpen)return;auto file=f.getResult();if(file.existsAsFile()){safe->syncUi();safe->dkImport(file,source);safe->publishUi();}});}
 bool isInterestedInFileDrag(const juce::StringArray& files) override{return !presetOpen&&files.size()==1&&((tab==3&&juce::File(files[0]).hasFileExtension("mid;midi"))||(tab==4&&juce::File(files[0]).hasFileExtension("wav;aif;aiff;flac")));}
 void filesDropped(const juce::StringArray& files,int x,int y) override{if(!isInterestedInFileDrag(files))return;auto pos=juce::Point<float>(x*1542.0f/getWidth(),y*960.0f/getHeight());if(tab==4){if(R(51,248,385,34).contains(pos)){syncUi();atImport(juce::File(files[0]));publishUi();}return;}int source=R(54,291,454,44).contains(pos)?0:R(543,291,455,44).contains(pos)?1:-1;if(source>=0){syncUi();dkImport(juce::File(files[0]),source);publishUi();}}
 EditNotes dkPhrase()const{
  EditNotes out;const int pulse=dkPulseSteps(),perBar=dkStepsPerBar()/pulse;for(int i=0;i<dkBars*perBar;++i){int start=i*pulse,drum=0,bar=i/perBar;for(int j=0;j<pulse;++j)drum|=dkSteps[size_t(start+j)];bool accent=dkFollow[0]&&((dkFollow[1]&&(drum&1))||(dkFollow[2]&&(drum&2))||(!dkFollow[1]&&!dkFollow[2]&&drum));int score=(i*37+dkTake*19+dkVariation*13)%100;bool base=score<dkValues[1]||i%perBar==0||accent;if(!base)continue;
   int root=dkFollow[3]&&dkRoots[size_t(bar)]>=0?dkRoots[size_t(bar)]:4;if(dkFollow[3]&&dkFollow[4]&&dkRoots[size_t(bar)]>=0)root=dkRecogniseChord(dkHarmony[size_t(bar)],dkRoots[size_t(bar)]).first;int pitch=36+root;
   if(!dkFollow[5]&&score<dkValues[0]){int mask=dkHarmony[size_t(bar)];int interval=(i+dkTake+dkVariation)%2?7:3;if(dkFollow[4]&&dkFollow[3]&&mask){for(int k=1;k<12;++k)if(mask&(1<<((root+interval+k-1)%12))){interval=(interval+k-1)%12;break;}}pitch+=interval;}
   pitch=juce::jlimit(28,64,pitch);int offset=i%perBar!=0&&score<dkValues[2]?1:0;if(accent){for(int j=0;j<pulse;++j){int bits=dkSteps[size_t(start+j)];if((dkFollow[1]&&(bits&1))||(dkFollow[2]&&(bits&2))||(!dkFollow[1]&&!dkFollow[2]&&bits)){offset=j;break;}}}int at=start+offset;int len=juce::jmin(pulse-offset,dkTake?2:3);int sourceBits=dkSteps[size_t(at)]&((dkFollow[1]?1:0)|(dkFollow[2]?2:0));if(!dkFollow[1]&&!dkFollow[2])sourceBits=dkSteps[size_t(at)];int dynamics=accent?(dkSourceVelocity(at,sourceBits)-96)*dkValues[3]/100:0;int vel=juce::jlimit(1,127,68+dkValues[3]/3+(accent?12:0)+dynamics+(dkVariation==1&&accent?6:0)-(dkVariation==2&&i%2?4:0)+((i*11+dkTake)%7-3)*dkValues[4]/15);out.push_back({at,len,pitch,vel,0,editorStringForPitch(pitch)});
   if(dkTake==1&&dkFollow[0]&&(drum&4)&&score<dkValues[1]&&dkValues[2]>=40&&at==start){int second=at+pulse/2;for(int j=pulse/2;j<pulse;++j)if(dkSteps[size_t(start+j)]&4){second=start+j;break;}int response=juce::jlimit(1,127,vel-12+(dkSourceVelocity(second,dkSteps[size_t(second)]&4)-96)*dkValues[3]/100);out.push_back({second,1,pitch,response,0,editorStringForPitch(pitch)});}
  }return out;
 }
 bool dkCanAdd()const{return selectedBar>=0&&selectedBar<=16-dkBars&&clipAt(trackClips,selectedBar)<0&&canPlaceClip(trackClips,selectedBar,dkBars);}
 bool dkAdd(){if(!dkCanAdd()){dkNotice=u("Sélectionnez ")+juce::String(dkBars)+u(" mesures libres dans la Song Track.");repaint();return false;}TrackClip c{dkTake?u("Performance B"):u("Performance A"),dkBars};c.meter=dkMeter;c.customNotes=true;c.notes=dkPhrase();if(c.notes.empty()||!putClip(selectedBar,c))return false;dkNotice=u("Bloc graphique ajouté · disponible dans ÉDITEUR.");repaint();return true;}
 juce::var encodeDK()const{auto o=std::make_unique<juce::DynamicObject>();auto ints=[](const auto& values){juce::Array<juce::var> a;for(auto v:values)a.add(juce::var(v));return juce::var(a);};std::array<int,16> legacy{};std::array<int,4> legacyHarmony{},legacyRoots{};for(int i=0;i<16;++i)legacy[size_t(i)]=dkBeatMask(i);for(int i=0;i<4;++i){legacyHarmony[size_t(i)]=dkHarmony[size_t(i)];legacyRoots[size_t(i)]=dkRoots[size_t(i)];}o->setProperty("drums",ints(legacy));o->setProperty("harmony",ints(legacyHarmony));o->setProperty("roots",ints(legacyRoots));o->setProperty("steps128",ints(dkSteps));o->setProperty("velocities384",ints(dkVelocities));o->setProperty("meter",dkMeter);o->setProperty("harmony8",ints(dkHarmony));o->setProperty("roots8",ints(dkRoots));o->setProperty("bars",dkBars);o->setProperty("values",ints(dkValues));o->setProperty("follow",ints(dkFollow));o->setProperty("take",dkTake);o->setProperty("variation",dkVariation);o->setProperty("drumName",dkDrumName);o->setProperty("keyName",dkKeyName);return juce::var(o.release());}
 bool restoreDK(const juce::var& data){auto* o=data.getDynamicObject();if(!o)return false;auto steps=dkSteps;auto velocities=dkDefaultVelocities();auto harmony=dkHarmony,roots=dkRoots;int bars=4,meter=0;auto values=dkValues;auto follow=dkFollow;
  auto read=[&](const char* key,auto& target,int lo,int hi){auto v=o->getProperty(key);auto* a=v.getArray();if(!a||a->size()!=int(target.size()))return false;for(int i=0;i<a->size();++i){auto n=a->getReference(i);if(!n.isInt()&&!n.isInt64())return false;auto x=static_cast<juce::int64>(n);if(x<lo||x>hi)return false;target[size_t(i)]=int(x);}return true;};
  if(o->hasProperty("steps128")){auto bv=o->getProperty("bars");if(!bv.isInt()||(int(bv)!=2&&int(bv)!=4&&int(bv)!=8)||!read("steps128",steps,0,7)||!read("harmony8",harmony,0,4095)||!read("roots8",roots,-1,11))return false;bars=int(bv);}else{std::array<int,16> drums{};std::array<int,4> h{},r{};if(!read("drums",drums,0,7)||!read("harmony",h,0,4095)||!read("roots",r,-1,11))return false;steps.fill(0);harmony.fill(0);roots.fill(-1);for(int i=0;i<16;++i)steps[size_t(i*4)]=drums[size_t(i)];for(int i=0;i<4;++i){harmony[size_t(i)]=h[size_t(i)];roots[size_t(i)]=r[size_t(i)];}}if(o->hasProperty("velocities384")&&!read("velocities384",velocities,1,127))return false;if(o->hasProperty("meter")){auto m=o->getProperty("meter");if(!m.isInt()||int(m)<0||int(m)>2)return false;meter=int(m);}if(!read("values",values,0,100))return false;auto fv=o->getProperty("follow");auto* fa=fv.getArray();if(!fa||fa->size()!=6)return false;for(int i=0;i<6;++i){if(!fa->getReference(i).isBool())return false;follow[size_t(i)]=bool(fa->getReference(i));}
  auto t=o->getProperty("take"),v=o->getProperty("variation");if(!t.isInt()||!v.isInt()||int(t)<0||int(t)>1||int(v)<0||int(v)>2)return false;dkSteps=steps;dkVelocities=velocities;dkMeter=meter;dkBars=bars;dkPage=0;dkHarmony=harmony;dkRoots=roots;dkValues=values;dkFollow=follow;dkTake=int(t);dkVariation=int(v);dkDrumName=o->getProperty("drumName").toString().substring(0,80);dkKeyName=o->getProperty("keyName").toString().substring(0,80);return true;}
 R dkSliderBounds(int i)const{const float x[]={456,805,1155,456,805};return {x[i],i<3?575.0f:623.0f,331,15};}
 void dkSetSlider(int i,float x){if(i<0||i>=5)return;auto r=dkSliderBounds(i);dkValues[size_t(i)]=juce::roundToInt(100*juce::jlimit(0.0f,1.0f,(x-r.getX())/r.getWidth()));repaint();}
 void dkGrid(juce::Graphics& g,R r,int rows,int bars=0){box(g,r,bg,border,2);int count=(bars?bars:dkVisibleBars())*dkStepsPerBar();for(int j=1;j<count;++j){g.setColour(border.withAlpha(j%dkStepsPerBar()==0?.95f:j%dkPulseSteps()==0?.65f:.2f));g.drawVerticalLine(int(r.getX()+r.getWidth()*j/count),r.getY(),r.getBottom());}for(int j=1;j<rows;++j){g.setColour(border.withAlpha(.42f));g.drawHorizontalLine(int(r.getY()+r.getHeight()*j/rows),r.getX(),r.getRight());}}
 void dkHeader(juce::Graphics& g,float x,const char* index,const juce::String& name,const juce::String& sub){box(g,{x,242,479,289},panel,border,4);box(g,{x+12,252,22,18},bg,border,2);tracked(g,index,{x+12,252,22,18},10,copper,juce::Justification::centred);label(g,name,{x+42,246,170,28},13,ink,true);tracked(g,sub,{x+213,246,190,28},10,muted);g.setColour(border);g.drawHorizontalLine(280,x+1,x+478);}
 void dkDrop(juce::Graphics& g,float x,int source){R r(x,291,454,44);box(g,r,bg,border.withAlpha(.45f),3);g.setColour(border.brighter(.22f));for(float j=x+5;j<x+449;j+=7){g.drawHorizontalLine(292,j,juce::jmin(j+3,x+449));g.drawHorizontalLine(334,j,juce::jmin(j+3,x+449));}for(int j=297;j<330;j+=7){g.drawVerticalLine(int(x+1),float(j),float(j+3));g.drawVerticalLine(int(x+453),float(j),float(j+3));}g.setColour(copper);g.drawLine(x+20,303,x+20,313,1.3f);g.drawLine(x+16,309,x+20,313,1.3f);g.drawLine(x+24,309,x+20,313,1.3f);g.drawLine(x+15,317,x+25,317,1.2f);auto name=source==0?dkDrumName:dkKeyName;label(g,name.isEmpty()?u("Déposer un fichier MIDI"):name,{x+37,294,405,22},12,ink,true);tracked(g,"MID / MIDI · "+juce::String(dkBars)+u(" MESURES · ")+dkMeterLabel(),{x+37,317,405,13},9,muted);hit(r,[this,source]{dkChoose(source);});}
 void drumsKeys(juce::Graphics& g){
  box(g,{20,138,1500,550},bg,border,4);tracked(g,"04 / PERFORMANCE",{42,151,110,23},11,copper);box(g,{156,152,59,18},bg,border,3);g.setColour(ice);g.fillEllipse(162,159,4,4);tracked(g,u("APERÇU"),{171,152,42,18},9,muted);
  label(g,u("Batterie & Claviers"),{42,176,740,39},28,ink,true);label(g,u("Imaginez une basse qui suit le rythme et l'harmonie de votre morceau."),{42,216,1000,20},14,muted);
  for(int j=0;j<3;++j){const char* meters[]={"4/4","3/4","6/8"};button(g,{790+52.0f*j,194,48,32},meters[j],dkMeter==j,[this,j]{dkSetMeter(j);});}button(g,{950,194,70,32},u("Réinit."),false,[this]{dkInitSources();dkNotice=u("Sources remplacées par les exemples.");repaint();});
  for(int j=0;j<3;++j){int bars=2<<j;button(g,{1030+59.0f*j,194,54,32},juce::String(bars)+" mes.",dkBars==bars,[this,bars]{dkSetBars(bars);});}
  button(g,{1244,194,111,32},dkPlaying?u("Arrêter"):u("Écouter basse"),dkPlaying,[this]{if(dkPlaying)stopLocal();else if(startLocal(dkPhrase(),dkBars*dkStepsPerBar(),bpm,true,3))dkPreviewStart=juce::Time::getMillisecondCounterHiRes();});
  {R r(1362,194,136,32);bool on=dkCanAdd();box(g,r,on?copper:panel,on?copper.brighter(.1f):border,3);label(g,u("+ Ajouter le bloc A/B"),r.reduced(5,0),12,on?bg:muted,true,juce::Justification::centred);if(on)hit(r,[this]{dkAdd();});}
  dkHeader(g,42,"01",u("Entrée batterie"),"MIDI");dkHeader(g,531,"02",u("Entrée claviers"),"MIDI");dkHeader(g,1020,"03",u("Performance basse"),"");
  dkDrop(g,54,0);dkDrop(g,543,1);
  tracked(g,"GRILLE / 1/16",{54,342,170,18},10,muted);if(dkBars==8){button(g,{243,342,24,18},"<",false,dkPage?std::function<void()>([this]{dkPage=0;}):std::function<void()>{});label(g,dkPage?"5 - 8":"1 - 4",{269,342,61,18},10,muted,false,juce::Justification::centred);button(g,{332,342,24,18},">",false,!dkPage?std::function<void()>([this]{dkPage=1;}):std::function<void()>{});}label(g,juce::String(dkVisibleBars()*dkStepsPerBar())+" PAS",{408,342,99,18},10,muted,false,juce::Justification::centredRight);
  R dr(54,364,454,126);dkGrid(g,dr,4);for(int i=0;i<dkVisibleBars()*dkStepsPerBar();++i)for(int row=0;row<3;++row){int bit=1<<row,step=dkPage*4*dkStepsPerBar()+i;float y=dr.getY()+32+row*27;float dx=dr.getWidth()/(dkVisibleBars()*dkStepsPerBar());R cell(dr.getX()+i*dx,y-10,dx,25);if(dkSteps[size_t(step)]&bit){int v=dkVelocities[size_t(step*3+row)];float h=3+8*v/127.0f;g.setColour(ice.withAlpha(.32f+.65f*v/127.0f));g.fillRoundedRectangle(R(cell.getX()+1,y+8-h,juce::jmax(2.0f,dx-2),h),1);}hit(cell,[this,step,bit,row]{dkSteps[size_t(step)]^=bit;if(dkSteps[size_t(step)]&bit){dkVelocities[size_t(step*3+row)]=96;dkNotice=u("Pas ajouté · vélocité 96 / 127.");}else dkNotice=u("Pas supprimé.");});}
  const char* drumLabels[]={"Grosse caisse","Caisse claire","Charleston"};for(int j=0;j<3;++j){g.setColour(ice.withAlpha(.85f-j*.14f));g.fillEllipse(57+j*145.0f,508,5,5);label(g,u(drumLabels[j]),{67+j*145.0f,497,132,25},11,muted);}
  tracked(g,dkKeyName.isEmpty()?u("HARMONIE / EXEMPLE"):u("HARMONIE / SOURCE"),{543,342,400,18},10,muted);
  R kr(543,364,455,121);dkGrid(g,kr,6);for(int j=0;j<dkVisibleBars();++j){int b=dkPage*4+j;float x=kr.getX()+kr.getWidth()*j/dkVisibleBars();for(int n=0;n<12;++n)if(dkHarmony[size_t(b)]&(1<<n)){g.setColour(juce::Colour(0xff9cb59a).withAlpha(.8f));g.fillRoundedRectangle(R(x+5,kr.getBottom()-9-n*8,kr.getWidth()/dkVisibleBars()-11,6),1);}R badge(x+2,493,kr.getWidth()/dkVisibleBars()-4,26);auto tint=juce::Colour(0xff9cb59a);box(g,badge,tint.withAlpha(.13f).overlaidWith(bg.withAlpha(.35f)),tint.withAlpha(.35f),2);label(g,dkChordLabel(dkHarmony[size_t(b)],dkRoots[size_t(b)]),badge.reduced(3,0),12,tint,true,juce::Justification::centred);}
  button(g,{1430,246,29,30},"A",dkTake==0,[this]{dkTake=0;});button(g,{1461,246,29,30},"B",dkTake==1,[this]{dkTake=1;});tracked(g,dkTake?"TAKE B":"TAKE A",{1033,287,440,18},10,copper);label(g,dkTake?u("Réponse syncopée"):u("Ancrage souple"),{1033,307,440,32},22,ink,true);tracked(g,u("PHRASE / DÉMONSTRATION"),{1033,342,350,18},10,muted);label(g,juce::String(dkBars)+" MES.",{1410,342,76,18},10,muted,false,juce::Justification::centredRight);
  R pr(1033,363,454,127);dkGrid(g,pr,4,dkBars);for(const auto& n:dkPhrase()){float x=pr.getX()+2+pr.getWidth()*n.start/float(dkBars*dkStepsPerBar()),y=pr.getBottom()-15-(n.pitch-28)*2.8f;R nr=R(x,y,juce::jmax(2.0f,pr.getWidth()*n.length/float(dkBars*dkStepsPerBar())-2),11).getIntersection(pr);if(!nr.isEmpty()){auto tint=copper.withAlpha(.65f+n.vel/400.0f);g.setGradientFill(juce::ColourGradient(tint.brighter(.14f),nr.getX(),nr.getY(),tint.darker(.12f),nr.getX(),nr.getBottom(),false));g.fillRoundedRectangle(nr,1);g.setColour(tint.brighter(.2f));g.drawHorizontalLine(int(nr.getY()+1),nr.getX()+1,nr.getRight()-1);}}
  if(dkPlaying){float f=float(std::fmod((juce::Time::getMillisecondCounterHiRes()-dkPreviewStart)/1000.0*bpm/60.0,double(dkBars*dkStepsPerBar())/4.0)/(double(dkBars*dkStepsPerBar())/4.0));g.setColour(ice);g.drawVerticalLine(int(pr.getX()+f*pr.getWidth()),pr.getY(),pr.getBottom());}
  label(g,u("Doigts  ·  Jeu alternatif A/B"),{1033,497,305,25},11,muted);label(g,juce::String(int(dkPhrase().size()))+" notes",{1345,497,142,25},11,copper,true,juce::Justification::centredRight);
  box(g,{42,541,1456,112},panel,border,4);tracked(g,"RELATION AUX SOURCES",{54,546,375,20},10,muted);
  const char* flags[]={"Suivre la batterie","Grosse caisse","Caisse claire","Suivre les claviers","Suivre les accords","Fondamentales"};const float xx[]={54,153,238,317,54,160},yy[]={573,573,573,573,609,609},ww[]={94,79,73,98,100,100};for(int i=0;i<6;++i)button(g,{xx[i],yy[i],ww[i],31},u(flags[i]),dkFollow[size_t(i)],[this,i]{dkFollow[size_t(i)]=!dkFollow[size_t(i)];});
  g.setColour(border);g.drawVerticalLine(440,553,641);const char* names[]={ "Complexité de jeu","Densité rythmique","Syncope","Force du groove","Humanisation" };for(int i=0;i<5;++i){auto r=dkSliderBounds(i);label(g,u(names[i]),{r.getX(),r.getY()-19,230,18},12,muted);label(g,juce::String(dkValues[size_t(i)])+"%",{r.getRight()-70,r.getY()-19,70,18},11,copper,true,juce::Justification::centredRight);g.setColour(bg);g.fillRoundedRectangle(R(r.getX(),r.getCentreY()-2,r.getWidth(),4),2);g.setColour(copper);g.fillRoundedRectangle(R(r.getX()+r.getWidth()*dkValues[size_t(i)]/100.0f-4,r.getCentreY()-4,8,8),2);hit(r,[this,i]{dkSlider=i;dkSetSlider(i,hover.x);});}
  label(g,"Variation",{1155,610,140,30},12,muted);const char* vars[]={"01 / Original","02 / Accent","03 / Alternance"};button(g,{1298,611,188,28},vars[dkVariation],false,[this]{dkVariation=(dkVariation+1)%3;});
  g.setColour(ice);g.fillEllipse(42,675,4,4);label(g,dkNotice.isEmpty()?u("Maquette A/B · ")+dkMeterLabel()+u(" · aperçu graphique · aucune sortie MIDI"):dkNotice,{52,661,1130,28},12,muted);tracked(g,"MIDI / DRUMS + KEYS",{1210,661,288,28},10,muted,juce::Justification::centredRight);
 }


 // AUDIO TRACKER: offline waveform inspection; no real-time recording or audio output.
 static std::array<int,256> atDemoPeaks(){std::array<int,256> a{};const int starts[]={0,24,44,72,100,124,148,174,204,232};const double amp[]={.78,.65,.83,.94,.61,.87,.72,.95,.66,.85};for(int i=0;i<256;++i){double env=.022;for(int j=0;j<10;++j)if(i>=starts[j]){int t=i-starts[j];env+=amp[j]*std::exp(-t*(.078+.006*(j%3)))*(.62+.38*std::abs(std::sin(t*1.41+j*.83)));}a[size_t(i)]=juce::jlimit(0,1000,int(1000*env*(.42+.58*std::abs(std::sin(i*2.17+.19*std::sin(i*.33))))));}return a;}
 static std::array<int,256> atDemoRms(){auto a=atDemoPeaks();for(int& v:a)v=v*54/100;return a;}
 std::array<int,256> atPeaks=atDemoPeaks(),atRms=atDemoRms(),atPitch{},atConfidence{},atPitchLevel{};bool atHasAnalysis=false;
 std::array<int,7> atValues={72,54,88,48,28,44,14};
 juce::String atName,atNotice;int atRate=44100,atBits=24,atDuration=8889,atZoom=0,atStart=0,atQuant=0,atSlider=-1;bool atMarkers=true,atPlaying=false;double atPlayStart=0;
 std::unique_ptr<juce::FileChooser> atChooser;
 void atReset(){
#ifdef LIBERTY_AT_HYBRID_PREVIEW
 atHdClear();
#endif
#ifdef STYLE_UI_QA
 atQARecovered.fill(false);
#endif
 atEditClear();atPeaks=atDemoPeaks();atRms=atDemoRms();atPitch.fill(0);atConfidence.fill(0);atPitchLevel.fill(0);atHasAnalysis=false;atValues={72,54,88,48,28,44,14};atName.clear();atNotice.clear();atRate=44100;atBits=24;atDuration=8889;atZoom=atStart=atQuant=0;atSlider=-1;atMarkers=true;atPlaying=false;}
 int atWindow()const{return 256/(1<<atZoom);}
 void atChangeZoom(int delta){int centre=atStart+atWindow()/2;atZoom=juce::jlimit(0,2,atZoom+delta);atStart=juce::jlimit(0,256-atWindow(),centre-atWindow()/2);atPlaying=false;repaint();}
 std::vector<int> atTransients()const{std::vector<int> out;int gap=juce::jmax(2,2+atValues[4]/10+int(double(atValues[5])*256/atDuration));double noise=1000*std::pow(10.0,(atValues[3]-100)/20.0);int threshold=juce::jmax(25,atValues[1]*4+(100-atValues[0])*2);for(int i=0;i<256;++i){int v=atPeaks[size_t(i)],before=i?atPeaks[size_t(i-1)]:0;if(i>1)before=juce::jmin(before,atPeaks[size_t(i-2)]);if(v>=noise&&v-before>=threshold&&(out.empty()||i-out.back()>=gap))out.push_back(i);}return out;}
 juce::String atTimeLabel(int bin)const{return juce::String(bin*atDuration/256000.0,2)+" s";}
 EditNotes atDemoNotes()const{EditNotes out;if(atName.isNotEmpty())return out;const int starts[]={0,6,11,18,25,31,37,44,51,58},pitches[]={40,43,42,47,43,40,45,48,43,40};int grid=1<<atQuant;for(int i=0;i<10;++i){int confidence=100-(i*7%25);if(confidence<100-atValues[2]||confidence<100-atValues[0])continue;int start=juce::jlimit(0,63,juce::roundToInt(float(starts[i])/grid)*grid);int len=juce::jmin(64-start,juce::jmax(1,4-atValues[4]/34));if(len*atDuration/64<atValues[5])continue;int vel=juce::jlimit(1,127,96+((i*17)%11-5)*atValues[6]/10);out.push_back({start,len,pitches[i],vel,0,editorStringForPitch(pitches[i])});}return out;}
 bool atCanAdd()const{int bars=atClipBars();return !atCompareOriginal&&bars>0&&selectedBar>=0&&selectedBar<=16-bars&&clipAt(trackClips,selectedBar)<0&&canPlaceClip(trackClips,selectedBar,bars)&&!atTransferNotes().empty();}
 bool atAdd(){if(!atCanAdd()){atNotice=atTransferStatus();repaint();return false;}TrackClip c{atName.isEmpty()?u("Analyse démo"):u("Audio transcrit"),atClipBars()};c.tempo=bpm;c.customNotes=true;c.notes=atTransferNotes();if(!putClip(selectedBar,c))return false;atNotice=atName.isEmpty()?u("Notes de démonstration ajoutées · aucune sortie MIDI."):u("Notes estimées transférées dans ÉDITEUR · aucune sortie MIDI.");repaint();return true;}
 // Offline normalized autocorrelation at approximately 4 kHz, with DC removal.
 struct ATPitchResult{int cents=0,confidence=0,level=0;};
#ifdef LIBERTY_AT_HYBRID_PREVIEW
 static constexpr int atDefaultImportMode=2;
#else
 static constexpr int atDefaultImportMode=120;
#endif
#ifdef STYLE_UI_QA
 int atQAShortFrames=0,atQAShortEvaluated=0,atQARescuedFrames=0,atQARecoveryTried=0,atQARecoveryAccepted=0;std::array<bool,256> atQARecovered{};
#endif
 static ATPitchResult atEstimatePitch(const std::vector<float>& input,double rate,int periods=3,bool cacheCentred=false){
  if(input.size()<(periods==2?80u:128u)||rate<3500||rate>5000)return {};int n=int(input.size());double mean=0;for(float v:input)mean+=v;mean/=n;double energy=0;for(float v:input){double x=v-mean;energy+=x*x;}int level=juce::roundToInt(1000*std::sqrt(energy/n));if(level<2)return {};
  int lo=juce::jmax(2,int(rate/500.0)),hi=juce::jmin(n/periods,int(std::ceil(rate/30.0)));if(hi<=lo+2)return {};std::vector<double> corr(size_t(hi+2),0.0);
#if defined(STYLE_UI_QA) || defined(LIBERTY_AT_HYBRID_PREVIEW)
  if(cacheCentred){std::vector<double> centred(size_t(n),0.0);for(int i=0;i<n;++i)centred[size_t(i)]=double(input[size_t(i)])-mean;
   for(int lag=lo-1;lag<=hi+1;++lag){double ab=0,aa=0,bb=0;for(int i=0;i<n-lag;++i){const double a=centred[size_t(i)],b=centred[size_t(i+lag)];ab+=a*b;aa+=a*a;bb+=b*b;}if(aa>1e-12&&bb>1e-12)corr[size_t(lag)]=ab/std::sqrt(aa*bb);}
  }else
#else
  juce::ignoreUnused(cacheCentred);
#endif
  {for(int lag=lo-1;lag<=hi+1;++lag){double ab=0,aa=0,bb=0;for(int i=0;i<n-lag;++i){double a=input[size_t(i)]-mean,b=input[size_t(i+lag)]-mean;ab+=a*b;aa+=a*a;bb+=b*b;}if(aa>1e-12&&bb>1e-12)corr[size_t(lag)]=ab/std::sqrt(aa*bb);}}
  // Compare interpolated peak heights rather than integer-lag heights: reduces
  // selection of a longer period merely because it lies closer to a sample.
  struct Peak{int lag;double offset,score;};std::vector<Peak> candidates;double best=0;
  for(int lag=lo;lag<=hi;++lag){double a=corr[size_t(lag-1)],b=corr[size_t(lag)],c=corr[size_t(lag+1)];if(b<a||b<c)continue;double den=a-2*b+c;double offset=std::abs(den)>1e-9?juce::jlimit(-.5,.5,.5*(a-c)/den):0;double score=juce::jlimit(-1.0,1.0,b-.25*(a-c)*offset);candidates.push_back({lag,offset,score});best=juce::jmax(best,score);}
  if(best<.65)return {};for(const auto& peak:candidates){if(peak.score<.65||peak.score<best*.985)continue;double hz=rate/(peak.lag+peak.offset);int cents=juce::roundToInt(100*(69+12*std::log2(hz/440.0)));if(cents<2250||cents>7100)return {};return {cents,juce::jlimit(0,100,juce::roundToInt(100*peak.score)),juce::jlimit(0,1000,level)};}return {};
 }
 bool atPitchVisible(int i)const{return atHasAnalysis&&atPitch[size_t(i)]>0&&atConfidence[size_t(i)]>=juce::jlimit(55,95,55+atValues[2]*40/100)&&atPitchLevel[size_t(i)]>=1000*std::pow(10.0,(atValues[3]-100)/20.0);}
 struct ATDetectedNote{int start=0,end=0,pitch=0;bool reattack=false;int manualArt=-1;int vel=0,origin=0;bool operator==(const ATDetectedNote&)const=default;};
 bool atReattackAt(int i)const{if(i<2||i>=256||atValues[4]<20)return false;auto rebound=[i](const auto& a){int floor=a[size_t(i-1)],shoulder=juce::jmin(a[size_t(i-2)],a[size_t(i)]);return shoulder>=150&&floor*2<=shoulder&&a[size_t(i)]-floor>=100;};return rebound(atRms)&&rebound(atPitchLevel);}

 int atSourceVelocity(int start,int end)const{int level=0;for(int i=juce::jmax(0,start);i<juce::jmin(256,end);++i)level=juce::jmax(level,atPitchLevel[size_t(i)]);return juce::jlimit(1,127,juce::roundToInt(127*std::sqrt(level/1000.0)));}
 int atNoteVelocity(const ATDetectedNote& n)const{return n.vel>0?n.vel:atSourceVelocity(n.start,n.end);}
 std::vector<ATDetectedNote> atDetectedNotes()const{
  std::array<int,256> filtered{};for(int i=0;i<256;++i)if(atPitchVisible(i))filtered[size_t(i)]=juce::roundToInt(atPitch[size_t(i)]/100.0);
  // Remove isolated voiced semitone glitches, never fill unvoiced gaps.
  if(atValues[4]>=20){auto raw=filtered;for(int i=1;i<255;++i)if(raw[size_t(i)]>0&&raw[size_t(i-1)]>0&&raw[size_t(i-1)]==raw[size_t(i+1)])filtered[size_t(i)]=raw[size_t(i-1)];}
  std::vector<ATDetectedNote> out;int start=-1,note=0;bool reattack=false;auto finish=[&](int end){if(start<0)return;double minMs=juce::jmax(1,atValues[5]);
#ifdef STYLE_UI_QA
  bool recoveredOnly=end-start>=3;for(int j=start;j<end;++j)if(!atQARecovered[size_t(j)]||juce::roundToInt(atPitch[size_t(j)]/100.0)!=note)recoveredOnly=false;
  if(recoveredOnly)minMs=juce::jmin(minMs,20.0);
#endif
  if((end-start)*atDuration/256.0>=minMs)out.push_back({start,end,note,reattack,-1,atSourceVelocity(start,end),start+1});};for(int i=0;i<=256;++i){int pitch=i<256?filtered[size_t(i)]:0;bool split=pitch>0&&pitch==note&&start>=0&&i-start>=2&&atReattackAt(i);if(pitch!=note||split){finish(i);start=pitch?i:-1;note=pitch;reattack=split;}}return out;
 }
 // Offline descriptors only: these are evidence scores, not calibrated probabilities
 // and never modify the graphical MIDI transfer or assign playing techniques.
 enum class ATArt{none,reattack,vibrato,slideUp,slideDown,linkUp,linkDown,shortDecay};
 struct ATArtResult{ATArt kind=ATArt::none;int score=0;double rateHz=0;int excursionCents=0,durationMs=0;};
 ATArtResult atArticulation(const ATDetectedNote& n)const{
  if(n.start<0||n.end>256||n.end<=n.start||!atHasAnalysis||atName.isEmpty())return {};
  const double bin=atDuration/256.0,ms=(n.end-n.start)*bin;
  int quality=100,minPitch=10000,maxPitch=0;double sum=0;
  for(int i=n.start;i<n.end;++i){if(!atPitchVisible(i))return {};int p=atPitch[size_t(i)];minPitch=juce::jmin(minPitch,p);maxPitch=juce::jmax(maxPitch,p);sum+=p;quality=juce::jmin(quality,atConfidence[size_t(i)]);}
  auto result=[quality](ATArt kind,int evidence){return ATArtResult{kind,juce::jmin(quality,evidence)};};
  if(n.reattack)return result(ATArt::reattack,85);
  if(n.start>=3&&n.start+3<=256&&bin*5>=25&&bin*5<=400){
   int first=n.start-3,last=n.start+2;bool continuous=true;int positive=0,negative=0,largest=0;
   for(int i=first;i<=last;++i){if(!atPitchVisible(i))continuous=false;if(i>first){int delta=atPitch[size_t(i)]-atPitch[size_t(i-1)];largest=juce::jmax(largest,std::abs(delta));if(delta>=8)++positive;if(delta<=-8)++negative;}}
   int change=atPitch[size_t(last)]-atPitch[size_t(first)];
   if(continuous&&std::abs(change)>=100&&largest<=80&&((change>0&&positive>=4&&negative==0)||(change<0&&negative>=4&&positive==0))){auto r=result(change>0?ATArt::slideUp:ATArt::slideDown,80);for(int i=first;i<=last;++i)r.score=juce::jmin(r.score,atConfidence[size_t(i)]);r.excursionCents=change;r.durationMs=juce::roundToInt((last-first)*bin);return r;}
   int jump=atPitch[size_t(n.start)]-atPitch[size_t(n.start-1)];
   // A simultaneous envelope rebound is evidence against an unpicked link.
   bool newAttack=atRms[size_t(n.start)]-atRms[size_t(n.start-1)]>=100||atPeaks[size_t(n.start)]-atPeaks[size_t(n.start-1)]>=180;
   if(continuous&&!newAttack&&std::abs(jump)>=100&&std::abs(jump)<=500&&largest==std::abs(jump)&&atRms[size_t(n.start-1)]>=150&&std::abs(atRms[size_t(n.start)]-atRms[size_t(n.start-1)])<=50&&std::abs(atPitch[size_t(first)]-atPitch[size_t(n.start-1)])<=35&&std::abs(atPitch[size_t(last)]-atPitch[size_t(n.start)])<=35){auto r=result(jump>0?ATArt::linkUp:ATArt::linkDown,60);for(int i=first;i<=last;++i)r.score=juce::jmin(r.score,atConfidence[size_t(i)]);r.excursionCents=jump;return r;}
  }
  if(ms>=250&&n.end-n.start>=12&&bin<=40&&maxPitch-minPitch>=25&&maxPitch-minPitch<=100){
   double mean=sum/(n.end-n.start);int lastSign=0;std::vector<int> crossings;for(int i=n.start;i<n.end;++i){double dev=atPitch[size_t(i)]-mean;int sign=dev>=8?1:dev<=-8?-1:0;if(!sign)continue;if(lastSign&&sign!=lastSign)crossings.push_back(i);lastSign=sign;}
   if(crossings.size()>=4){double halfPeriod=(crossings.back()-crossings.front())*bin/(crossings.size()-1);double hz=halfPeriod>0?500.0/halfPeriod:0;bool regular=halfPeriod>0;for(size_t i=1;i<crossings.size();++i){double interval=(crossings[i]-crossings[i-1])*bin;if(std::abs(interval-halfPeriod)>juce::jmax(2*bin,.35*halfPeriod))regular=false;}if(regular&&hz>=3&&hz<=10){auto r=result(ATArt::vibrato,80);r.rateHz=hz;r.excursionCents=maxPitch-minPitch;r.durationMs=juce::roundToInt(ms);return r;}}
  }
  if(ms>=35&&ms<=160&&n.end-n.start>=4&&maxPitch-minPitch<=50){
   int peak=0;for(int i=n.start;i<n.end;++i)peak=juce::jmax(peak,atRms[size_t(i)]);int tail=atRms[size_t(n.end-1)];bool ends=n.end==256||!atPitchVisible(n.end);if(ends&&peak>=150&&tail*4<=peak&&atRms[size_t(n.start)]*2>=peak)return result(ATArt::shortDecay,55);
  }
  return {};
 }
 // A short isolated unpitched transient is only a ghost-note candidate.
 // Keep it outside the pitched note list and MIDI conversion.
 struct ATUnpitched{int start=0,end=0,score=0;};
 std::vector<ATUnpitched> atUnpitchedEvents()const{
  std::vector<ATUnpitched> out;if(!atHasAnalysis||atName.isEmpty())return out;double bin=atDuration/256.0;if(bin>25)return out;
  int threshold=juce::jmax(45,juce::roundToInt(1000*std::pow(10.0,(atValues[3]-100)/20.0)));
  for(int i=1;i<255;){if(atPitch[size_t(i)]!=0||atRms[size_t(i)]<threshold){++i;continue;}int start=i,peak=0,rms=0;while(i<255&&atPitch[size_t(i)]==0&&atRms[size_t(i)]>=threshold){peak=juce::jmax(peak,atPeaks[size_t(i)]);rms=juce::jmax(rms,atRms[size_t(i)]);++i;}double ms=(i-start)*bin;if(i<255&&ms>=15&&ms<=100&&peak>=120&&peak>=2*rms&&atRms[size_t(start-1)]<threshold&&atRms[size_t(i)]<threshold&&atPitch[size_t(start-1)]==0&&atPitch[size_t(i)]==0)out.push_back({start,i,45});}
  return out;
 }
 juce::String atArtMetrics(const ATArtResult& r)const{if(r.kind==ATArt::vibrato)return juce::String(r.rateHz,1)+u(" Hz / ")+juce::String(r.excursionCents)+u(" ct");if(r.kind==ATArt::slideUp||r.kind==ATArt::slideDown)return juce::String(r.excursionCents)+u(" ct / ")+juce::String(r.durationMs)+u(" ms");return {};}
 juce::String atArtLabel(ATArt kind)const{switch(kind){case ATArt::reattack:return u("Réatt.");case ATArt::vibrato:return u("Vibrato");case ATArt::slideUp:return u("Gliss. +");case ATArt::slideDown:return u("Gliss. -");case ATArt::linkUp:return u("Lié + ?");case ATArt::linkDown:return u("Lié - ?");case ATArt::shortDecay:return u("Court ?");default:return {};}}
 // Non-destructive editable copy. The imported pitch and envelope arrays remain immutable.
 using ATNotes=std::vector<ATDetectedNote>;
 ATNotes atEdited;std::vector<ATNotes> atEditUndo,atEditRedo;bool atEditing=false;int atSelected=-1;
 bool atMulti=false,atDragging=false,atCompareOriginal=false,atMarquee=false;juce::Point<float> atMarqueeStart{},atMarqueeEnd{};std::vector<int> atSelection;int atDragMode=0,atDragDelta=0;float atDragX=0;
 void atEditClear(){atEdited.clear();atEditUndo.clear();atEditRedo.clear();atEditing=false;atSelected=-1;atMulti=false;atSelection.clear();atDragging=false;atCompareOriginal=false;atMarquee=false;atDragDelta=0;}
 ATNotes atEffectiveNotes()const{return atEditing&&!atCompareOriginal?atEdited:atDetectedNotes();}
 static bool atValidEdited(const ATNotes& notes){if(notes.size()>256)return false;int end=0;for(const auto& n:notes){if(n.start<end||n.end<=n.start||n.end>256||n.pitch<22||n.pitch>71||n.manualArt< -1||n.manualArt>29||n.vel<0||n.vel>127||n.origin<0||n.origin>256)return false;end=n.end;}return true;}
 void atBeginEdit(){if(atEditing||!atHasAnalysis||atName.isEmpty())return;auto notes=atDetectedNotes();if(notes.empty()||!atValidEdited(notes))return;atEdited=std::move(notes);atEditing=true;atSelected=-1;atNotice.clear();repaint();}
 static void atEditPush(std::vector<ATNotes>& history,const ATNotes& notes){history.push_back(notes);size_t total=0;for(const auto& snapshot:history)total+=snapshot.size();while(history.size()>64||total>4096){total-=history.front().size();history.erase(history.begin());}}
 bool atEditApply(ATNotes next,int selected){if(!atEditing||atCompareOriginal||!atValidEdited(next)||next==atEdited)return false;atEditPush(atEditUndo,atEdited);atEditRedo.clear();atEdited=std::move(next);atSelected=selected>=0&&selected<int(atEdited.size())?selected:-1;atSelection.erase(std::remove_if(atSelection.begin(),atSelection.end(),[this](int i){return i<0||i>=int(atEdited.size());}),atSelection.end());if(atSelected<0)atSelection.clear();else if(atMulti&&atSelection.size()<=1)atSelection={atSelected};atNotice.clear();repaint();return true;}
 void atEditHistory(bool redo){auto& from=redo?atEditRedo:atEditUndo;auto& to=redo?atEditUndo:atEditRedo;if(!atEditing||atCompareOriginal||from.empty())return;atEditPush(to,atEdited);atEdited=std::move(from.back());from.pop_back();atSelected=-1;atSelection.clear();atNotice.clear();repaint();}
 bool atEditOperation(int op){if(atMulti&&atSelection.size()>1){if(op>=0&&op<=5)return atGroupEdit(op);if(op==9){atChooseArt();return true;}if(op==8){auto ids=atTargets();auto next=atEdited;std::sort(ids.rbegin(),ids.rend());for(int i:ids){if(i<0||i>=int(next.size()))return false;next.erase(next.begin()+i);}return atEditApply(std::move(next),-1);}return false;}if(!atEditing||atSelected<0||atSelected>=int(atEdited.size()))return false;auto next=atEdited;int index=atSelected;auto& n=next[size_t(index)];switch(op){
 case 0:--n.pitch;break;case 1:++n.pitch;break;
 case 2:--n.start;break;case 3:++n.start;break;
 case 4:--n.end;break;case 5:++n.end;break;
 case 6:{if(n.end-n.start<2)return false;auto second=n;int mid=(n.start+n.end)/2;n.end=mid;second.start=mid;second.reattack=false;if(second.manualArt<0)second.manualArt=0;next.insert(next.begin()+index+1,second);break;}
 case 7:{if(index+1>=int(next.size())||next[size_t(index+1)].pitch!=n.pitch||next[size_t(index+1)].start!=n.end)return false;if(n.origin!=next[size_t(index+1)].origin)n.origin=0;n.end=next[size_t(index+1)].end;next.erase(next.begin()+index+1);break;}
 case 8:next.erase(next.begin()+index);return atEditApply(std::move(next),-1);
 case 9:n.manualArt=n.manualArt>=7?0:n.manualArt+1;return atEditApply(std::move(next),index);
 default:return false;}
 next[size_t(index)].reattack=false;if(next[size_t(index)].manualArt<0)next[size_t(index)].manualArt=0;return atEditApply(std::move(next),index);}
 std::vector<int> atTargets()const{if(atMulti&&!atSelection.empty())return atSelection;if(atSelected>=0&&atSelected<int(atEdited.size()))return {atSelected};return {};}
 bool atGroupEdit(int op){auto ids=atTargets();auto next=atEdited;if(ids.empty()||op<0||op>5)return false;for(int i:ids){if(i<0||i>=int(next.size()))return false;auto& n=next[size_t(i)];switch(op){case 0:--n.pitch;break;case 1:++n.pitch;break;case 2:--n.start;break;case 3:++n.start;break;case 4:--n.end;break;case 5:++n.end;break;}if(n.manualArt<0)n.manualArt=0;n.reattack=false;}return atEditApply(std::move(next),atSelected);}
 bool atChangeVelocity(int delta){auto ids=atTargets();auto next=atEdited;if(ids.empty()||!delta)return false;for(int i:ids){if(i<0||i>=int(next.size()))return false;auto& n=next[size_t(i)];n.vel=juce::jlimit(1,127,atNoteVelocity(n)+juce::jlimit(-127,127,delta));}return atEditApply(std::move(next),atSelected);}
 bool atSetManualArt(int kind){if(kind< -1||kind>29)return false;auto next=atEdited;auto ids=atTargets();if(ids.empty())return false;for(int i:ids){if(i<0||i>=int(next.size()))return false;next[size_t(i)].manualArt=kind;}return atEditApply(std::move(next),atSelected);}
 void atChooseArt(){if(atTargets().empty())return;juce::PopupMenu m;m.addItem(1,u("Estimation automatique"));m.addItem(2,u("Sans articulation"));m.addSeparator();for(int i=0;i<22;++i)m.addItem(i+10,u(arts[size_t(i)]));auto before=atEdited;auto ids=atTargets();m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this),[safe=juce::Component::SafePointer<FoundationEditor>(this),before,ids](int r){if(safe==nullptr||(r!=1&&r!=2&&(r<10||r>31)))return;safe->syncUi();if(safe->tab!=4||safe->presetOpen||!safe->atEditing||safe->atEdited!=before||safe->atTargets()!=ids)return;safe->atSetManualArt(r-2);safe->publishUi();safe->repaint();});}
 bool atRestoreOriginal(){if(!atEditing)return false;auto notes=atDetectedNotes();return atEditApply(std::move(notes),-1);}
 bool atRestoreOne(){if(!atEditing||atTargets().size()!=1)return false;auto next=atEdited;int i=atTargets().front();const auto n=next[size_t(i)];auto original=atDetectedNotes();int match=-1;if(n.origin>0){for(int j=0;j<int(original.size());++j)if(original[size_t(j)].origin==n.origin){match=j;break;}}else{for(int j=0;j<int(original.size());++j)if(original[size_t(j)].start==n.start&&original[size_t(j)].end==n.end){match=j;break;}if(match<0)for(int j=0;j<int(original.size());++j)if(original[size_t(j)].start<n.end&&original[size_t(j)].end>n.start){if(match>=0)return false;match=j;}}if(match<0)return false;auto restored=original[size_t(match)];next.erase(next.begin()+i);auto pos=std::lower_bound(next.begin(),next.end(),restored.start,[](const auto& a,int start){return a.start<start;});int index=int(pos-next.begin());next.insert(pos,restored);return atEditApply(std::move(next),index);}
 void atToggleMulti(){atMulti=!atMulti;atSelection.clear();if(atMulti&&atSelected>=0)atSelection.push_back(atSelected);repaint();}
 void atNoteDown(int index,float x){if(index<0||index>=int(atEdited.size()))return;atSelected=index;atDragging=false;if(atMulti){auto it=std::find(atSelection.begin(),atSelection.end(),index);if(it==atSelection.end()){atSelection.push_back(index);repaint();return;}}else atSelection.clear();const auto& n=atEdited[size_t(index)];float dx=1034.0f/atWindow(),left=148+(n.start-atStart)*dx,right=148+(n.end-atStart)*dx;float edge=juce::jmin(7.0f,(right-left)*.25f);atDragMode=x-left<edge?1:right-x<edge?2:0;atDragX=x;atDragDelta=0;atDragging=true;repaint();}
 bool atMoveNote(int index,int mode,int delta){if(index<0||index>=int(atEdited.size())||!delta||mode<0||mode>2||delta< -256||delta>256)return false;auto next=atEdited;auto& n=next[size_t(index)];if(mode!=2)n.start+=delta;if(mode!=1)n.end+=delta;if(n.manualArt<0)n.manualArt=0;n.reattack=false;return atEditApply(std::move(next),index);}
 void atFinishDrag(){if(!atDragging)return;atDragging=false;if(atMulti){if(atDragDelta)atMoveGroup(atDragMode,atDragDelta);else{auto it=std::find(atSelection.begin(),atSelection.end(),atSelected);if(it!=atSelection.end())atSelection.erase(it);atSelected=atSelection.empty()?-1:atSelection.back();}}else atMoveNote(atSelected,atDragMode,atDragDelta);atDragDelta=0;repaint();}
 bool atMoveGroup(int mode,int delta){if(!delta||mode<0||mode>2||delta< -256||delta>256)return false;auto ids=atTargets();auto next=atEdited;if(ids.empty())return false;for(int i:ids){if(i<0||i>=int(next.size()))return false;auto& n=next[size_t(i)];if(mode!=2)n.start+=delta;if(mode!=1)n.end+=delta;if(n.manualArt<0)n.manualArt=0;n.reattack=false;}return atEditApply(std::move(next),atSelected);}
 bool atDuplicate(){auto ids=atTargets();if(ids.empty()||atEdited.size()+ids.size()>256)return false;int first=256,end=0;for(int i:ids){if(i<0||i>=int(atEdited.size()))return false;first=juce::jmin(first,atEdited[size_t(i)].start);end=juce::jmax(end,atEdited[size_t(i)].end);}int offset=end-first;auto next=atEdited;ATNotes copies;for(int i:ids){auto n=atEdited[size_t(i)];n.start+=offset;n.end+=offset;copies.push_back(n);next.push_back(n);}std::sort(next.begin(),next.end(),[](const auto& a,const auto& b){return a.start<b.start;});if(!atEditApply(next,-1))return false;for(int i=0;i<int(atEdited.size());++i)if(std::find(copies.begin(),copies.end(),atEdited[size_t(i)])!=copies.end())atSelection.push_back(i);atSelected=atSelection.empty()?-1:atSelection.back();return true;}
 void atStartMarquee(juce::Point<float> p){atMarquee=true;atMarqueeStart=atMarqueeEnd=p;atSelection.clear();atSelected=-1;}
 R atMarqueeRect()const{return R(juce::jmin(atMarqueeStart.x,atMarqueeEnd.x),juce::jmin(atMarqueeStart.y,atMarqueeEnd.y),std::abs(atMarqueeStart.x-atMarqueeEnd.x),std::abs(atMarqueeStart.y-atMarqueeEnd.y)).getIntersection({148,570,1034,29});}
 void atUpdateMarquee(juce::Point<float> p){atMarqueeEnd=p;auto r=atMarqueeRect();atSelection.clear();float dx=1034.0f/atWindow();for(int i=0;i<int(atEdited.size());++i){const auto& n=atEdited[size_t(i)];if(r.intersects(R(148+(n.start-atStart)*dx,574,(n.end-n.start)*dx,21)))atSelection.push_back(i);}atSelected=atSelection.empty()?-1:atSelection.back();repaint();}
 void atToggleCompare(){atCompareOriginal=!atCompareOriginal;atSelected=-1;atSelection.clear();atDragging=atMarquee=false;atNotice.clear();repaint();}
 juce::String atEditedArtLabel(const ATDetectedNote& n)const{if(n.manualArt<0)return {};if(n.manualArt==0)return u("Sans articulation");if(n.manualArt>=8&&n.manualArt<=29)return u(arts[size_t(n.manualArt-8)]);return atArtLabel(static_cast<ATArt>(n.manualArt));}
 static juce::var atEncodeNotes(const ATNotes& notes){juce::Array<juce::var> rows;for(const auto& n:notes){juce::Array<juce::var> row;row.add(n.start);row.add(n.end);row.add(n.pitch);row.add(n.reattack?1:0);row.add(n.manualArt);row.add(n.vel);row.add(n.origin);rows.add(juce::var(row));}return juce::var(rows);}
 juce::var atEncodeEdited()const{return atEncodeNotes(atEdited);}
 static juce::var atEncodeHistory(const std::vector<ATNotes>& history){juce::Array<juce::var> rows;size_t total=0;for(auto it=history.rbegin();it!=history.rend();++it){if(total+it->size()>4096)break;total+=it->size();rows.insert(0,atEncodeNotes(*it));}return juce::var(rows);}
 static bool atDecodeHistory(const juce::var& value,std::vector<ATNotes>& out){auto* rows=value.getArray();if(!rows||rows->size()>64)return false;size_t total=0;std::vector<ATNotes> next;for(const auto& row:*rows){ATNotes notes;if(!atDecodeEdited(row,notes))return false;total+=notes.size();if(total>4096)return false;next.push_back(std::move(notes));}out=std::move(next);return true;}
 static bool atDecodeEdited(const juce::var& value,ATNotes& out){auto* rows=value.getArray();if(!rows||rows->size()>256)return false;ATNotes next;for(const auto& row:*rows){auto* a=row.getArray();if(!a||(a->size()!=5&&a->size()!=7))return false;for(const auto& v:*a)if(!v.isInt())return false;int r=int((*a)[3]);if(r!=0&&r!=1)return false;next.push_back({int((*a)[0]),int((*a)[1]),int((*a)[2]),r!=0,int((*a)[4]),a->size()==7?int((*a)[5]):0,a->size()==7?int((*a)[6]):0});}if(!atValidEdited(next))return false;out=std::move(next);return true;}
 double atPreviewBin(int step)const{const double steps=atDuration*bpm/15000.0;return steps>0?step*256.0/steps:0.0;}
 int atClipBars()const{if(atName.isEmpty())return 4;if(!atHasAnalysis||beatsPerBar!=4)return 0;double steps=atDuration*bpm/15000.0;return steps<=32.0?2:steps<=64.0?4:steps<=128.0?8:0;}
 // Values 0..7 are legacy tracker descriptors; 8..29 are explicit native art IDs.
 static int atTransferArt(const ATDetectedNote& n){if(n.manualArt>=8&&n.manualArt<=29)return n.manualArt-8;switch(n.manualArt){case 2:return 15;case 3:return 10;case 4:return 11;default:return 0;}}
 EditNotes atTransferNotes()const{
  if(atName.isEmpty())return atDemoNotes();EditNotes out;int capacity=atClipBars()*16;if(!capacity)return out;
  int grid=1<<atQuant;double steps=atDuration*bpm/15000.0;auto detected=atEffectiveNotes();
  for(const auto& n:detected){int string=editorStringForPitch(n.pitch);if(n.pitch<28||n.pitch>64||string<0)return {};int start=juce::roundToInt(n.start*steps/(256*grid))*grid;int end=juce::roundToInt(n.end*steps/(256*grid))*grid;if(start>=capacity)return {};end=juce::jlimit(start+1,capacity,juce::jmax(start+grid,end));if(!out.empty()){auto& prior=out.back();if(start<=prior.start)return {};prior.length=juce::jmin(prior.length,start-prior.start);}int vel=atNoteVelocity(n);EditNote note{start,end-start,n.pitch,vel,atTransferArt(n),string};if(!validEditNote(note))return {};out.push_back(note);}return out;
 }
 juce::String atTransferStatus()const{if(atCompareOriginal)return u("Comparaison A : original · revenir à B pour transférer.");if(atName.isEmpty())return u("Maquette · sélectionner quatre mesures libres.");if(!atHasAnalysis)return u("Réimporter le fichier pour analyser les hauteurs.");if(!atClipBars())return u("Transfert limité au 4/4 et à huit mesures au tempo actuel.");auto notes=atEffectiveNotes();if(notes.empty())return u("Aucune note suffisamment fiable.");for(const auto& n:notes)if(n.pitch<28||n.pitch>64||editorStringForPitch(n.pitch)<0)return u("Notes hors du manche quatre cordes · transfert bloqué sans transposition.");if(atTransferNotes().empty())return u("Quantification incompatible · choisir une grille plus fine.");return u("Sélectionner un emplacement libre de ")+juce::String(atClipBars())+u(" mesures.");}
 bool atAnalyseReader(juce::AudioFormatReader& reader,const juce::String& name,int windowMs=120,bool cacheCentred=false){
#ifdef STYLE_UI_QA
 if(windowMs!=120&&windowMs!=100&&windowMs!=0&&windowMs!=1&&windowMs!=2&&windowMs!=3&&windowMs!=4&&windowMs!=5)return false;
#elif defined(LIBERTY_AT_HYBRID_PREVIEW)
 if(windowMs!=120&&windowMs!=2)return false;
#else
 if(windowMs!=120)return false;
#endif
 if(name.isEmpty()||!std::isfinite(reader.sampleRate)||reader.sampleRate<8000||reader.sampleRate>192000||reader.bitsPerSample<1||reader.bitsPerSample>64||reader.numChannels<1||reader.numChannels>2||reader.lengthInSamples<256||reader.lengthInSamples>reader.sampleRate*30.0)return false;std::array<int,256> peaks{},rms{};for(int i=0;i<256;++i){auto begin=reader.lengthInSamples*i/256,end=reader.lengthInSamples*(i+1)/256;int count=int(end-begin);juce::AudioBuffer<float> data(int(reader.numChannels),count);data.clear();if(!reader.read(&data,0,count,begin,true,reader.numChannels>1))return false;float peak=0;double sum=0;for(int ch=0;ch<data.getNumChannels();++ch){const float* samples=data.getReadPointer(ch);for(int n=0;n<count;++n){float v=samples[n];if(!std::isfinite(v))return false;peak=juce::jmax(peak,std::abs(v));sum+=double(v)*v;}}peaks[size_t(i)]=juce::roundToInt(1000*juce::jlimit(0.0f,1.0f,peak));rms[size_t(i)]=juce::jlimit(0,peaks[size_t(i)],juce::roundToInt(1000*juce::jlimit(0.0,1.0,std::sqrt(sum/(count*data.getNumChannels())))));}std::array<int,256> pitch{},confidence{},level{};const int decimation=juce::jmax(1,juce::roundToInt(reader.sampleRate/4000.0));double rate=reader.sampleRate/decimation;int frame=juce::roundToInt(rate*((windowMs==100||windowMs==1||windowMs==2||windowMs==3||windowMs==4||windowMs==5)?.100:.120)),raw=frame*decimation;juce::AudioBuffer<float> window(int(reader.numChannels),raw);std::vector<float> mono(size_t(frame),0.0f);
 for(int i=0;i<256;++i){if(reader.lengthInSamples<raw)break;if(rms[size_t(i)]<2)continue;auto center=reader.lengthInSamples*(2*i+1)/512;auto begin=juce::jlimit(juce::int64(0),juce::int64(reader.lengthInSamples-raw),juce::int64(center-raw/2));window.clear();if(!reader.read(&window,0,raw,begin,true,reader.numChannels>1))return false;
 int channel=0;if(reader.numChannels==2&&window.getRMSLevel(1,0,raw)>window.getRMSLevel(0,0,raw))channel=1;const float* samples=window.getReadPointer(channel);for(int j=0;j<frame;++j){double sum=0;for(int k=0;k<decimation;++k){float v=samples[j*decimation+k];if(!std::isfinite(v))return false;sum+=v;}mono[size_t(j)]=float(sum/decimation);}auto result=atEstimatePitch(mono,rate,3,cacheCentred);pitch[size_t(i)]=result.cents;confidence[size_t(i)]=result.confidence;level[size_t(i)]=result.level;}
 #if defined(STYLE_UI_QA) || defined(LIBERTY_AT_HYBRID_PREVIEW)
 // Offline hybrid: preserve the selected long-window result for low or conflicting estimates.
 if(windowMs==0||windowMs==1||windowMs==2||windowMs==3||windowMs==4||windowMs==5){
  const int shortFrame=juce::roundToInt(rate*.080),shortRaw=shortFrame*decimation;
  if(reader.lengthInSamples>=raw&&reader.lengthInSamples>=shortRaw){
   juce::AudioBuffer<float> shortWindow(int(reader.numChannels),shortRaw);std::vector<float> shortMono(size_t(shortFrame),0.0f);std::array<ATPitchResult,256> secondary{};
   const int confFloor=juce::jlimit(55,95,55+atValues[2]*40/100);const double noise=1000*std::pow(10.0,(atValues[3]-100)/20.0);
   for(int j=0;j<256;++j){if(rms[size_t(j)]<juce::jmax(2.0,noise))continue;
    if(windowMs>=2){bool needed=false;for(int k=juce::jmax(0,j-1);k<=juce::jmin(255,j+1);++k){const int lp=pitch[size_t(k)];if(rms[size_t(k)]>=juce::jmax(2.0,noise)&&(lp==0||lp>=3300))needed=true;}if(!needed)continue;}
    #ifdef STYLE_UI_QA
    ++atQAShortEvaluated;
    #endif
    auto center=reader.lengthInSamples*(2*j+1)/512;auto begin=juce::jlimit(juce::int64(0),juce::int64(reader.lengthInSamples-shortRaw),juce::int64(center-shortRaw/2));shortWindow.clear();if(!reader.read(&shortWindow,0,shortRaw,begin,true,reader.numChannels>1))return false;
    int channel=0;if(reader.numChannels==2&&shortWindow.getRMSLevel(1,0,shortRaw)>shortWindow.getRMSLevel(0,0,shortRaw))channel=1;const float* samples=shortWindow.getReadPointer(channel);for(int k=0;k<shortFrame;++k){double sum=0;for(int z=0;z<decimation;++z){float v=samples[k*decimation+z];if(!std::isfinite(v))return false;sum+=v;}shortMono[size_t(k)]=float(sum/decimation);}secondary[size_t(j)]=atEstimatePitch(shortMono,rate,3,cacheCentred);
   }
   const auto longPitch=pitch,longConfidence=confidence,longLevel=level;
   auto usable=[&](const ATPitchResult& v){return v.cents>=3300&&v.confidence>=juce::jmax(90,confFloor)&&v.level>=noise;};
   auto visible=[&](int j){return longPitch[size_t(j)]>0&&longConfidence[size_t(j)]>=confFloor&&longLevel[size_t(j)]>=noise;};
   for(int j=0;j<256;++j){const auto& v=secondary[size_t(j)];if(!usable(v))continue;const int lp=longPitch[size_t(j)];if(lp>0&&lp<3300)continue;const bool agree=visible(j)&&std::abs(v.cents-lp)<=45;bool neighbor=false,conflict=false;
    for(int k: {j-1,j+1}){if(k<0||k>=256)continue;const auto& n=secondary[size_t(k)];if(usable(n)&&std::abs(v.cents-n.cents)<=45)neighbor=true;if(visible(k)&&std::abs(v.cents-longPitch[size_t(k)])>75)conflict=true;}
    if(!agree&&(visible(j)||!neighbor||conflict))continue;
    pitch[size_t(j)]=v.cents;confidence[size_t(j)]=v.confidence;level[size_t(j)]=v.level;
    #ifdef STYLE_UI_QA
    ++atQAShortFrames;
    #endif
   }
  }
 }
 #endif
 #ifdef STYLE_UI_QA
 // QA-only recovery: two-period 70 ms estimation for currently invisible,
 // locally voiced bins. Never replace a visible pitch; no bridging silent bins.
 if(windowMs==3||windowMs==4||windowMs==5){
  const bool shortExperiment=windowMs==4||windowMs==5,upperExperiment=windowMs==5;
  const int count=juce::roundToInt(rate*(upperExperiment?.040:shortExperiment?.050:.070)),size=count*decimation;
  const int floor=juce::jlimit(55,95,55+atValues[2]*40/100);
  const double noise=1000*std::pow(10.0,(atValues[3]-100)/20.0);
  if(reader.lengthInSamples>=size&&reader.lengthInSamples>=raw){
   juce::AudioBuffer<float> w(int(reader.numChannels),size);std::vector<float> m(size_t(count),0.0f);
   std::array<ATPitchResult,256> rescue{};
   for(int j=0;j<256;++j){
    if(rms[size_t(j)]<juce::jmax(2.0,noise))continue;
    if(pitch[size_t(j)]>0&&confidence[size_t(j)]>=floor&&level[size_t(j)]>=noise)continue;
    const auto center=reader.lengthInSamples*(2*j+1)/512;
    const auto begin=juce::jlimit(juce::int64(0),juce::int64(reader.lengthInSamples-size),juce::int64(center-size/2));
    w.clear();if(!reader.read(&w,0,size,begin,true,reader.numChannels>1))return false;
    int channel=0;if(reader.numChannels==2&&w.getRMSLevel(1,0,size)>w.getRMSLevel(0,0,size))channel=1;
    const float* samples=w.getReadPointer(channel);
    for(int k=0;k<count;++k){double sum=0;for(int z=0;z<decimation;++z){const float v=samples[k*decimation+z];if(!std::isfinite(v))return false;sum+=v;}m[size_t(k)]=float(sum/decimation);}
    ++atQARecoveryTried;const auto r=atEstimatePitch(m,rate,upperExperiment?3:2);
    if(r.cents>=(upperExperiment?4000:shortExperiment?2800:2300)&&r.confidence>=juce::jmax(upperExperiment?97:shortExperiment?95:97,floor)&&r.level>=noise){rescue[size_t(j)]=r;++atQARecoveryAccepted;}
   }
   for(int j=0;j<256;){
    const auto first=rescue[size_t(j)];if(first.cents==0){++j;continue;}
    int end=j+1;while(end<256&&rescue[size_t(end)].cents>0&&std::abs(rescue[size_t(end)].cents-first.cents)<=35&&juce::roundToInt(rescue[size_t(end)].cents/100.0)==juce::roundToInt(first.cents/100.0))++end;
    if(end-j>=3&&(end-j)*1000.0*reader.lengthInSamples/(256.0*reader.sampleRate)>=(shortExperiment?20.0:12.0)){
     for(int k=j;k<end;++k){const auto& r=rescue[size_t(k)];pitch[size_t(k)]=r.cents;confidence[size_t(k)]=r.confidence;level[size_t(k)]=r.level;++atQARescuedFrames;if(shortExperiment)atQARecovered[size_t(k)]=true;}
    }
    j=end;
   }
  }
 }
 #endif
 atEditClear();atPeaks=peaks;atRms=rms;atPitch=pitch;atConfidence=confidence;atPitchLevel=level;atHasAnalysis=true;atName=name.substring(0,80);atRate=juce::roundToInt(reader.sampleRate);atBits=int(reader.bitsPerSample);atDuration=juce::jmax(1,juce::roundToInt(1000.0*reader.lengthInSamples/reader.sampleRate));atZoom=atStart=0;atPlaying=false;atNotice=u("Analyse monophonique hors ligne · notes estimées · aucune sortie MIDI.");repaint();return true;}
 bool atImport(const juce::File& file,int windowMs=atDefaultImportMode,bool dense=false,bool recover=false){if(!file.hasFileExtension("wav;aif;aiff;flac")||file.getSize()<=0||file.getSize()>64*1024*1024){atNotice=u("Audio invalide ou supérieur à 64 Mio.");repaint();return false;}juce::AudioFormatManager fm;fm.registerBasicFormats();std::unique_ptr<juce::AudioFormatReader> reader(fm.createReaderFor(file));if(!reader||!atAnalyseReader(*reader,file.getFileName(),windowMs)){atNotice=u("Audio illisible ou hors limites : mono/stéréo, 30 s maximum.");repaint();return false;}
#ifdef LIBERTY_AT_HYBRID_PREVIEW
  atHdClear();
  if(windowMs==atDefaultImportMode){
   const bool projected=atHdFromImport(reader->lengthInSamples);
   if(dense){
    if(atHdFromDense(*reader,file.getFileName(),recover)){atHdOpen=true;atNotice=recover?u("Analyse dense + récupération expérimentale · ")+juce::String(atHdRecovered)+u(" note(s) ajoutée(s)."):u("Analyse dense hors ligne · source HD disponible.");}
    else atNotice=projected?u("Analyse dense indisponible · projection classique conservée."):u("Analyse dense indisponible · analyse classique conservée.");
   }
  }
#else
  juce::ignoreUnused(dense,recover);
#endif
  return true;}
 void atChoose(bool dense=false,bool recover=false){atChooser=std::make_unique<juce::FileChooser>(u("Importer une prise audio"),juce::File{},"*.wav;*.aif;*.aiff;*.flac");atChooser->launchAsync(juce::FileBrowserComponent::openMode|juce::FileBrowserComponent::canSelectFiles,[safe=juce::Component::SafePointer<FoundationEditor>(this),dense,recover](const juce::FileChooser& f){if(safe==nullptr||safe->tab!=4||safe->presetOpen)return;auto file=f.getResult();if(file.existsAsFile()){safe->syncUi();safe->atImport(file,atDefaultImportMode,dense,recover);safe->publishUi();}});}
 juce::var encodeAT()const{auto o=std::make_unique<juce::DynamicObject>();juce::Array<juce::var> peaks,rms,vals,pitch,confidence,level;for(int v:atPitch)pitch.add(v);for(int v:atConfidence)confidence.add(v);for(int v:atPitchLevel)level.add(v);for(int v:atPeaks)peaks.add(v);for(int v:atRms)rms.add(v);for(int v:atValues)vals.add(v);o->setProperty("peaks",peaks);o->setProperty("rms",rms);o->setProperty("pitch",pitch);o->setProperty("confidence",confidence);o->setProperty("pitchLevel",level);o->setProperty("hasAnalysis",atHasAnalysis);o->setProperty("values",vals);o->setProperty("name",atName);o->setProperty("rate",atRate);o->setProperty("bits",atBits);o->setProperty("duration",atDuration);o->setProperty("zoom",atZoom);o->setProperty("start",atStart);o->setProperty("quant",atQuant);o->setProperty("markers",atMarkers);if(atEditing){o->setProperty("editedNotes",atEncodeEdited());o->setProperty("editUndo",atEncodeHistory(atEditUndo));o->setProperty("editRedo",atEncodeHistory(atEditRedo));}return juce::var(o.release());}
 bool restoreAT(const juce::var& state){auto* o=state.getDynamicObject();if(!o)return false;auto peaks=atPeaks,rms=atRms;std::array<int,256> pitch{},confidence{},level{};bool analysed=false;auto vals=atValues;auto read=[&](const char* key,auto& a,int max){auto v=o->getProperty(key);auto* list=v.getArray();if(!list||list->size()!=int(a.size()))return false;for(int i=0;i<list->size();++i){auto n=list->getReference(i);if(!n.isInt()||int(n)<0||int(n)>max)return false;a[size_t(i)]=int(n);}return true;};auto num=[&](const char* key,int lo,int hi,int& dst){auto v=o->getProperty(key);if(!v.isInt()||int(v)<lo||int(v)>hi)return false;dst=int(v);return true;};int rate,bits,duration,zoom,start,quant;auto name=o->getProperty("name"),markers=o->getProperty("markers");if(!read("peaks",peaks,1000)||!read("values",vals,100)||!num("rate",8000,192000,rate)||!num("bits",1,64,bits)||!num("duration",1,30000,duration)||!num("zoom",0,2,zoom)||!num("start",0,255,start)||start>256-256/(1<<zoom)||!num("quant",0,3,quant)||!name.isString()||!markers.isBool())return false;if(o->hasProperty("rms")){if(!read("rms",rms,1000))return false;for(int i=0;i<256;++i)if(rms[size_t(i)]>peaks[size_t(i)])return false;}else rms.fill(0);if(o->hasProperty("hasAnalysis")){auto v=o->getProperty("hasAnalysis");if(!v.isBool()||!read("pitch",pitch,7100)||!read("confidence",confidence,100)||!read("pitchLevel",level,1000))return false;analysed=bool(v);for(int i=0;i<256;++i)if((pitch[size_t(i)]!=0&&pitch[size_t(i)]<2250)||(pitch[size_t(i)]==0&&confidence[size_t(i)]!=0))return false;}ATNotes edited;bool editing=o->hasProperty("editedNotes");if(editing&&(!analysed||name.toString().isEmpty()||!atDecodeEdited(o->getProperty("editedNotes"),edited)))return false;std::vector<ATNotes> undo,redo;if(!editing&&(o->hasProperty("editUndo")||o->hasProperty("editRedo")))return false;if(editing&&((o->hasProperty("editUndo")&&!atDecodeHistory(o->getProperty("editUndo"),undo))||(o->hasProperty("editRedo")&&!atDecodeHistory(o->getProperty("editRedo"),redo))))return false;atEditClear();atEditing=editing;atEdited=std::move(edited);atEditUndo=std::move(undo);atEditRedo=std::move(redo);atPeaks=peaks;atRms=rms;atPitch=pitch;atConfidence=confidence;atPitchLevel=level;atHasAnalysis=analysed;atValues=vals;atName=name.toString().substring(0,80);atRate=rate;atBits=bits;atDuration=duration;atZoom=zoom;atStart=start;atQuant=quant;atMarkers=bool(markers);atPlaying=false;atNotice.clear();if(atEditing){auto migrate=[this](ATNotes& notes){for(auto& n:notes)if(n.vel==0)n.vel=atSourceVelocity(n.start,n.end);};migrate(atEdited);for(auto& notes:atEditUndo)migrate(notes);for(auto& notes:atEditRedo)migrate(notes);}return true;}
 R atSliderBounds(int i)const{const float ys[]={354,390,426,462,499,535,597};return {1207,ys[i],277,13};}
 void atSetSlider(int i,float x){if(i<0||i>=7)return;auto r=atSliderBounds(i);atValues[size_t(i)]=juce::roundToInt(100*juce::jlimit(0.0f,1.0f,(x-r.getX())/r.getWidth()));atNotice.clear();repaint();}
#if defined(STYLE_UI_QA) || defined(LIBERTY_AT_HYBRID_PREVIEW)
 // Native HD view shared by QA and the opt-in hybrid preview.
 at_timeline::Timeline qaHdTimeline;
 bool qaHdSnapshot=false,qaHdOriginal=false;
 int qaHdSelected=-1,qaHdZoom=0;
 at_timeline::Tick qaHdCentre=0;
 bool qaHdDragging=false,qaHdCandidateValid=false,qaHdSplitArmed=false;
 float qaHdAnchor=0;
 at_timeline::Timeline::View qaHdDragView{};
 at_timeline::Timeline::Edge qaHdEdge=at_timeline::Timeline::Edge::move;
 at_timeline::Notes qaHdCandidate;
 bool hdVisible()const{
#ifdef LIBERTY_AT_HYBRID_PREVIEW
  return qaHdSnapshot||(atHdReady&&atHdOpen);
#else
  return qaHdSnapshot;
#endif
 }
#ifdef LIBERTY_AT_HYBRID_PREVIEW
 bool atHdReady=false,atHdOpen=false;
 int atHdFrames=0,atHdRecovered=0;
 bool atHdRecoveryMode=false;
 bool atHdFromDense(juce::AudioFormatReader& reader,const juce::String& name,bool recover=false){
  // Save the full-file overview before using the same offline analyser on subsections.
  const auto overview=encodeAT();ATDenseResult result;
  const bool analysed=atAnalyseDense(reader,name,true,true,false,result);
  if(!restoreAT(overview)||!analysed)return false;
  if(recover&&!atRecoverDenseShort(reader,result))return false;
  at_timeline::Timeline model;
  if(!model.reset(at_timeline::Tick(reader.lengthInSamples)*256,atDenseNativeNotes(result),atRate)||model.save().size()>atHdWordLimit)return false;
  auto old=std::move(qaHdTimeline);const bool oldReady=atHdReady;const int oldFrames=atHdFrames,oldRecovered=atHdRecovered;const bool oldRecovery=atHdRecoveryMode;
  qaHdTimeline=std::move(model);atHdReady=true;atHdFrames=result.frames;atHdRecoveryMode=recover;atHdRecovered=result.shortRecovered;
  if(captureUi().getNumBytesAsUTF8()>524288){qaHdTimeline=std::move(old);atHdReady=oldReady;atHdFrames=oldFrames;atHdRecoveryMode=oldRecovery;atHdRecovered=oldRecovered;return false;}
  qaHdCentre=qaHdTimeline.length()/2;qaHdZoom=0;qaHdSelected=-1;qaHdOriginal=false;return true;
 }
 juce::String atHdNotice;
 int atHdBars()const{
  if(!atHdReady||beatsPerBar!=4||qaHdTimeline.rate()<=0)return 0;
  const double steps=double(qaHdTimeline.length())*bpm/(double(qaHdTimeline.rate())*256*15);
  return steps<=32?2:steps<=64?4:steps<=128?8:0;
 }
 EditNotes atHdTransferNotes()const{
  if(!atHdBars()||qaHdOriginal||qaHdSnapshot)return {};
  std::vector<at_timeline::Timeline::MidiNote> midi;
  if(!qaHdTimeline.quantize(bpm,beatsPerBar,1<<atQuant,midi))return {};
  EditNotes out;
  for(const auto& n:midi){
   EditNote item{n.start,n.length,n.pitch,n.velocity,n.art,editorStringForPitch(n.pitch)};
   if(!validEditNote(item)||item.start+item.length>atHdBars()*16)return {};
   out.push_back(item);
  }
  return out;
 }
 bool atHdCanAdd()const{
  const int bars=atHdBars();
  return bars>0&&selectedBar>=0&&selectedBar<=16-bars&&clipAt(trackClips,selectedBar)<0&&canPlaceClip(trackClips,selectedBar,bars)&&!atHdTransferNotes().empty();
 }
 bool atHdAdd(){
  if(!atHdCanAdd())return false;
  TrackClip clip{u("Audio transcrit HD"),atHdBars()};clip.tempo=bpm;clip.customNotes=true;clip.notes=atHdTransferNotes();
  if(!putClip(selectedBar,clip))return false;
  atHdNotice=u("Clip HD ajouté · charger dans ÉDITEUR.");
  return true;
 }
 juce::String atHdTransferStatus()const{
  if(qaHdOriginal)return u("A : original en lecture seule.");
  if(qaHdTimeline.current().empty())return u("Aucune note HD à transférer.");
  if(!atHdBars())return u("Transfert limité au 4/4 et à huit mesures.");
  if(std::any_of(qaHdTimeline.current().begin(),qaHdTimeline.current().end(),[](const auto& n){return n.pitch<28||n.pitch>64;}))return u("MIDI 28–64 · corrigez la hauteur si souhaité.");
  if(atHdTransferNotes().empty())return u("Notes ou quantification incompatibles.");
  if(!atHdCanAdd())return u("Choisissez un emplacement libre.");
  return u("Prêt · ")+juce::String(atHdBars())+u(" mesures · grille 1/")+juce::String(16/(1<<atQuant));
 }
 static constexpr size_t atHdWordLimit=12000;
 void atHdClear(){atHdFrames=0;atHdRecovered=0;atHdRecoveryMode=false;atHdNotice.clear();atHdReady=atHdOpen=false;qaHdDragging=false;qaHdSplitArmed=false;qaHdCandidate.clear();qaHdTimeline={};qaHdSelected=-1;qaHdZoom=0;qaHdCentre=0;qaHdOriginal=false;}
 bool atHdFromImport(juce::int64 samples){
  using namespace at_timeline;
  Notes notes;for(const auto& n:atDetectedNotes())notes.push_back({Tick(samples)*n.start,Tick(samples)*n.end,n.pitch,atNoteVelocity(n),int(notes.size()+1),false,-1});
  if(!qaHdTimeline.reset(Tick(samples)*256,std::move(notes),atRate))return false;
  atHdReady=true;atHdFrames=256;atHdRecovered=0;atHdRecoveryMode=false;qaHdCentre=qaHdTimeline.length()/2;return true;
 }
 juce::var atHdEncode()const{
  juce::Array<juce::var> words;
  for(auto word:qaHdTimeline.save())words.add(juce::var(juce::int64(word)));
  auto object=std::make_unique<juce::DynamicObject>();object->setProperty("name",atName);object->setProperty("frames",atHdFrames);object->setProperty("recoveryMode",atHdRecoveryMode);object->setProperty("recovered",atHdRecovered);object->setProperty("words",words);
  return juce::var(object.release());
 }
 bool atHdRestore(const juce::var& state){
  auto* o=state.getDynamicObject();if(!o||!atHasAnalysis||atName.isEmpty()||o->getProperty("name").toString()!=atName)return false;
  auto value=o->getProperty("words");auto* words=value.getArray();if(!words||size_t(words->size())>atHdWordLimit)return false;
  at_timeline::Timeline::State data;data.reserve(size_t(words->size()));
  for(const auto& word:*words){if(!word.isInt()&&!word.isInt64())return false;data.push_back(at_timeline::Tick(juce::int64(word)));}
  at_timeline::Timeline model;if(!model.restore(data)||model.rate()!=atRate||model.length()%256!=0||std::abs(1000.0*model.length()/(256.0*atRate)-atDuration)>0.501)return false;
  int frames=256;
  if(o->hasProperty("frames")){auto v=o->getProperty("frames");if(!v.isInt()||int(v)<256||int(v)>5120||int(v)%256!=0)return false;frames=int(v);}
  bool recovery=false;int recovered=0;
  if(o->hasProperty("recoveryMode")||o->hasProperty("recovered")){
   auto mode=o->getProperty("recoveryMode"),number=o->getProperty("recovered");
   if(!mode.isBool()||!number.isInt()||int(number)<0||size_t(int(number))>model.source().size()||(!bool(mode)&&int(number)!=0))return false;
   recovery=bool(mode);recovered=int(number);
  }
  qaHdTimeline=std::move(model);atHdReady=true;atHdFrames=frames;atHdRecoveryMode=recovery;atHdRecovered=recovered;atHdOpen=false;qaHdCentre=qaHdTimeline.length()/2;return true;
 }
#endif
 bool qaHdCommit(at_timeline::Notes candidate){
#ifdef LIBERTY_AT_HYBRID_PREVIEW
  if(atHdReady&&!qaHdSnapshot){
    auto next=qaHdTimeline;if(!next.apply(std::move(candidate)))return false;
    if(next.save().size()>atHdWordLimit){atHdNotice=u("Historique HD plein · annulez des corrections.");return false;}
    auto old=std::move(qaHdTimeline);qaHdTimeline=std::move(next);
    if(captureUi().getNumBytesAsUTF8()>524288){qaHdTimeline=std::move(old);atHdNotice=u("Limite de sauvegarde atteinte · correction refusée.");return false;}
    atHdNotice.clear();return true;
   }
#endif
  return qaHdTimeline.apply(std::move(candidate));
 }
 bool qaHdBegin(juce::Point<float> p){
  if(!R(148,368,1034,45).contains(p))return false;
  if(qaHdOriginal){qaHdSplitArmed=false;return true;}
  using T=at_timeline::Timeline;
  auto view=qaHdTimeline.viewport(qaHdZoom,qaHdCentre);
  if(qaHdSplitArmed){const auto tick=T::fromPixel(p.x-148,view,1034);qaHdSplitArmed=false;qaHdSplitAt(tick);return true;}
  qaHdSelected=qaHdTimeline.noteAt(T::fromPixel(p.x-148,view,1034));
  if(qaHdSelected<0)return true;
  const auto& n=qaHdTimeline.current()[size_t(qaHdSelected)];
  const auto left=T::toPixel(n.start,view,1034),right=T::toPixel(n.end,view,1034);
  const double handle=std::min(7.0,(right-left)/3.0);
  qaHdEdge=n.start>=view.start&&std::abs(p.x-148-left)<=handle?T::Edge::start:
      n.end<=view.end&&std::abs(p.x-148-right)<=handle?T::Edge::end:T::Edge::move;
  qaHdAnchor=p.x;qaHdDragView=view;qaHdDragging=true;qaHdCandidateValid=true;qaHdCandidate=qaHdTimeline.current();return true;
 }
 void qaHdUpdate(juce::Point<float> p){
  if(!qaHdDragging)return;
  using T=at_timeline::Timeline;
  const auto delta=T::fromPixel(p.x-148,qaHdDragView,1034)-T::fromPixel(qaHdAnchor-148,qaHdDragView,1034);
  qaHdCandidate=qaHdTimeline.current();
  auto& n=qaHdCandidate[size_t(qaHdSelected)];
  if(qaHdEdge!=T::Edge::end)n.start+=delta;
  if(qaHdEdge!=T::Edge::start)n.end+=delta;
  qaHdCandidateValid=qaHdTimeline.provenance(qaHdCandidate);repaint();
 }
 void qaHdFinish(juce::Point<float> p){
  if(!qaHdDragging)return;
  qaHdUpdate(p);
  if(qaHdCandidateValid&&!qaHdOriginal)qaHdCommit(std::move(qaHdCandidate));
  qaHdDragging=false;qaHdCandidate.clear();repaint();
 }
 bool qaHdHasSelection()const{
  return !qaHdOriginal&&qaHdSelected>=0&&size_t(qaHdSelected)<qaHdTimeline.current().size();
 }
 // Apply only explicit user corrections; the acoustic source stays immutable.
 bool qaHdAdjust(int pitchDelta,int velocityDelta,int moveMs,int endMs){
  if(!qaHdHasSelection()||qaHdDragging||qaHdSplitArmed)return false;
  auto candidate=qaHdTimeline.current();auto& n=candidate[size_t(qaHdSelected)];
  const int pitch=n.pitch+pitchDelta,velocity=n.velocity+velocityDelta;
  if(pitch<23||pitch>64||velocity<1||velocity>127)return false;
  const auto unit=at_timeline::Tick(qaHdTimeline.rate())*256;
  const auto move=unit*moveMs/1000,edge=unit*endMs/1000;
  n.pitch=pitch;n.velocity=velocity;n.start+=move;n.end+=move+edge;
  return qaHdCommit(std::move(candidate));
 }
 bool qaHdSetArt(int art){
  if(!qaHdHasSelection()||qaHdDragging||qaHdSplitArmed||art< -1||art>=22)return false;
  auto notes=qaHdTimeline.current();notes[size_t(qaHdSelected)].manualArt=art;return qaHdCommit(std::move(notes));
 }
 void qaHdChooseArt(){
  if(!qaHdHasSelection()||qaHdDragging||qaHdSplitArmed)return;
  juce::PopupMenu menu;const auto before=qaHdTimeline.save();const int index=qaHdSelected;
  menu.addItem(1,u("Sans affectation manuelle"),true,qaHdTimeline.current()[size_t(index)].manualArt<0);
  for(int i=0;i<22;++i)menu.addItem(i+2,u(arts[size_t(i)]),true,qaHdTimeline.current()[size_t(index)].manualArt==i);
  menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this),[safe=juce::Component::SafePointer<FoundationEditor>(this),before,index](int r){
   if(safe==nullptr||r<1||r>23)return;safe->syncUi();
   if(safe->tab!=4||safe->presetOpen||safe->qaHdSelected!=index||safe->qaHdTimeline.save()!=before)return;
   safe->qaHdSetArt(r-2);safe->publishUi();safe->repaint();
  });
 }
 bool qaHdNavigate(int direction){
  if(qaHdOriginal||qaHdDragging||qaHdSplitArmed||qaHdTimeline.current().empty()||(direction!=1&&direction!=-1))return false;
  const auto& notes=qaHdTimeline.current();
  const int index=qaHdHasSelection()?qaHdSelected+direction:(direction>0?0:int(notes.size())-1);
  if(index<0||size_t(index)>=notes.size())return false;
  qaHdSelected=index;const auto& n=notes[size_t(index)];qaHdCentre=n.start+(n.end-n.start)/2;return true;
 }
 bool qaHdDeleteSelected(){
  if(!qaHdHasSelection()||qaHdDragging||qaHdSplitArmed)return false;
  auto notes=qaHdTimeline.current();notes.erase(notes.begin()+qaHdSelected);
  if(!qaHdCommit(std::move(notes)))return false;
  qaHdSelected=-1;return true;
 }
 bool qaHdRestoreSource(){
  if(qaHdOriginal||qaHdDragging||qaHdSplitArmed)return false;
  if(!qaHdCommit(qaHdTimeline.source()))return false;
  qaHdSelected=-1;return true;
 }
 bool qaHdSplitAt(at_timeline::Tick tick){
  if(qaHdOriginal||qaHdTimeline.current().size()>=at_timeline::Timeline::capacity)return false;
  const int index=qaHdTimeline.noteAt(tick);
  if(index<0)return false;
  auto candidate=qaHdTimeline.current();auto& n=candidate[size_t(index)];
  if(tick<=n.start||tick>=n.end)return false;
  auto right=n;right.start=tick;n.end=tick;candidate.insert(candidate.begin()+index+1,right);
  if(!qaHdCommit(std::move(candidate)))return false;
  qaHdSelected=index;return true;
 }
 bool qaHdSplitMiddle(){
  if(qaHdOriginal||qaHdSelected<0||size_t(qaHdSelected)>=qaHdTimeline.current().size())return false;
  const auto& n=qaHdTimeline.current()[size_t(qaHdSelected)];
  return qaHdSplitAt(n.start+(n.end-n.start)/2);
 }
 at_timeline::Tick qaHdStep()const{return at_timeline::Tick(qaHdTimeline.rate())*256/100;}
 void qaHdSetup(bool zoomed){
  using namespace at_timeline;
  const Tick sec=16000*256;
  Notes n{{sec/4,sec,40,90,1,false,-1},{sec*5/4,sec*2,43,86,2,true,-1,2,80},{sec*9/4,sec*3,45,95,3,false,-1}};
  qaHdDragging=false;qaHdSplitArmed=false;qaHdCandidate.clear();qaHdTimeline.reset(4*sec,n,16000);qaHdSelected=zoomed?0:-1;qaHdZoom=zoomed?2:0;qaHdCentre=zoomed?sec/2:sec;qaHdOriginal=false;
 }
 void qaHdPaint(juce::Graphics& g){
  box(g,{20,138,1500,550},bg,border,4);label(g,u("AUDIO TRACKER · Qualification HD"),{42,151,1100,38},25,ink,true);
  label(g,u("Vue expérimentale native · modèle temporel indépendant"),{42,194,1100,25},14,muted);
#ifdef LIBERTY_AT_HYBRID_PREVIEW
  if(atHdOpen&&!qaHdSnapshot){
   box(g,{42,151,1100,70},bg,bg,0);label(g,u("AUDIO TRACKER · Édition HD"),{42,151,1100,38},25,ink,true);
   label(g,atName+u(" · ")+juce::String(atHdFrames)+u(" segments analysés · corrections HD"),{42,194,1100,25},14,muted);
   if(atHdRecoveryMode)label(g,u("Récupération expérimentale : ")+juce::String(atHdRecovered)+u(" note(s) ajoutée(s)"),{42,219,1100,19},13,ice,true);
   button(g,{1210,155,270,40},u("Retour à l’analyse"),false,[this]{atHdOpen=false;atNotice=u("Corrections HD conservées · transfert classique indépendant.");});
  }
#endif
  box(g,{42,242,1141,411},panel,border,4);
  auto view=qaHdTimeline.viewport(qaHdZoom,qaHdCentre);
  using T=at_timeline::Timeline;
  button(g,{880,240,38,30},"<",false,[this]{auto v=qaHdTimeline.viewport(qaHdZoom,qaHdCentre);qaHdCentre=juce::jmax(at_timeline::Tick(0),qaHdCentre-(v.end-v.start)/2);});
  button(g,{922,240,38,30},">",false,[this]{auto v=qaHdTimeline.viewport(qaHdZoom,qaHdCentre);qaHdCentre=juce::jmin(qaHdTimeline.length(),qaHdCentre+(v.end-v.start)/2);});
  button(g,{980,240,28,30},"-",false,[this]{qaHdZoom=juce::jmax(0,qaHdZoom-1);});
  button(g,{1012,240,28,30},"+",false,[this]{qaHdZoom=juce::jmin(8,qaHdZoom+1);});
  label(g,juce::String(1<<qaHdZoom)+"x",{1048,240,100,30},15,ice,true);
  const auto& notes=qaHdOriginal?qaHdTimeline.source():(qaHdDragging&&qaHdCandidateValid?qaHdCandidate:qaHdTimeline.current());
  label(g,juce::String(int(notes.size()))+u(" notes · coordonnées haute résolution"),{148,280,690,24},14,muted);
  const bool navigation=!qaHdOriginal&&!qaHdDragging&&!qaHdSplitArmed&&!notes.empty();
  const bool prev=navigation&&(!qaHdHasSelection()||qaHdSelected>0);
  const bool next=navigation&&(!qaHdHasSelection()||size_t(qaHdSelected+1)<notes.size());
  button(g,{848,277,160,29},u("Note précédente"),false,prev?std::function<void()>([this]{qaHdNavigate(-1);}):std::function<void()>{});
  button(g,{1018,277,160,29},u("Note suivante"),false,next?std::function<void()>([this]{qaHdNavigate(1);}):std::function<void()>{});
  // Absolute source times are derived from ticks, never from rounded MIDI.
  for(int i=0;i<=8;++i){
   const float x=148+i*1034.0f/8;g.setColour(border);g.drawVerticalLine(int(x),315,560);
   if(i%2!=0)continue; // alternate ticks stay unlabelled to prevent adjacent labels overlapping
   const auto tick=view.start+(view.end-view.start)*i/8;
   const double ms=qaHdTimeline.rate()>0?1000.0*tick/(256.0*qaHdTimeline.rate()):0.0;
   const auto time=juce::String(ms,view.end-view.start<qaHdTimeline.rate()*256?2:1)+" ms";
   const float left=i==8?x-120:x+3;
   label(g,time,{left,315,117,25},14,ink,false,i==8?juce::Justification::centredRight:juce::Justification::centredLeft);
  }
  box(g,{148,355,1034,70},bg,border,3);
  for(size_t i=0;i<notes.size();++i){const auto& n=notes[i];if(n.end<=view.start||n.start>=view.end)continue;
   const float x=148+float(T::toPixel(juce::jmax(n.start,view.start),view,1034));
   const float end=148+float(T::toPixel(juce::jmin(n.end,view.end),view,1034));
   R rect{x,368,juce::jmax(1.0f,end-x),45};
   box(g,rect,int(i)==qaHdSelected&&!qaHdOriginal?ice:copper,border,3);
   if(rect.getWidth()>70)label(g,noteName(n.pitch)+(n.ambiguous?" ?":""),rect.reduced(4,0),12,bg,true);
   if(!qaHdOriginal&&rect.getWidth()>18){
    g.setColour(bg.withAlpha(.65f));
    if(n.start>=view.start)g.drawVerticalLine(int(x+5),378,403);
    if(n.end<=view.end)g.drawVerticalLine(int(end-5),378,403);
   }
  }
  label(g,qaHdDragging&&!qaHdCandidateValid?u("Déplacement refusé · chevauchement ou limite"):u("Glissez la note ou ses extrémités · précision HD"),{148,445,1034,25},15,ink);
  if(!qaHdOriginal&&qaHdSelected>=0&&size_t(qaHdSelected)<qaHdTimeline.current().size()){
   const auto& n=notes[size_t(qaHdSelected)];const double scale=1000.0/(256.0*qaHdTimeline.rate());
   label(g,noteName(n.pitch)+u(" · Début : ")+juce::String(n.start*scale,2)+u(" ms · Durée : ")+juce::String((n.end-n.start)*scale,2)+u(" ms · Vélocité : ")+juce::String(n.velocity),{148,523,1034,28},15,ice,true);
  }
  box(g,{1194,242,304,411},panel,border,4);label(g,u("CORRECTIONS HD"),{1210,258,270,26},16,ink,true);
  if(qaHdHasSelection()){const int art=qaHdTimeline.current()[size_t(qaHdSelected)].manualArt;label(g,art>=0&&art<22?u(arts[size_t(art)]):u("Sans affectation manuelle"),{1210,288,270,18},12,muted);}
  const bool selected=qaHdHasSelection()&&!qaHdDragging&&!qaHdSplitArmed;
  auto correction=[&](R bounds,const juce::String& name,int pitch,int velocity,int move,int end){
   button(g,bounds,name,false,selected?std::function<void()>([this,pitch,velocity,move,end]{qaHdAdjust(pitch,velocity,move,end);}):std::function<void()>{});
  };
  correction({1210,310,270,40},u("Déplacer +10 ms"),0,0,10,0);
  correction({1210,355,270,40},u("Allonger +10 ms"),0,0,0,10);
  button(g,{1210,400,270,40},u("Annuler"),false,[this]{if(!qaHdOriginal)qaHdTimeline.step(false);});
  button(g,{1210,445,270,40},u("Rétablir"),false,[this]{if(!qaHdOriginal)qaHdTimeline.step(true);});
  button(g,{1210,490,270,40},qaHdOriginal?u("A · Original"):u("B · Corrigé"),qaHdOriginal,[this]{qaHdSplitArmed=false;qaHdOriginal=!qaHdOriginal;});
  // A reversible manual split handles reattacks that acoustic analysis misses.
  const bool splitEnabled=!qaHdOriginal&&qaHdSelected>=0&&size_t(qaHdSelected)<qaHdTimeline.current().size()&&qaHdTimeline.current().size()<T::capacity;
  button(g,{148,572,230,38},u("Scinder au milieu"),false,splitEnabled?std::function<void()>([this]{qaHdSplitArmed=false;qaHdSplitMiddle();}):std::function<void()>{});
  const bool canArm=!qaHdOriginal&&!qaHdTimeline.current().empty()&&qaHdTimeline.current().size()<T::capacity;
  if(!canArm)qaHdSplitArmed=false;
  button(g,{390,572,230,38},qaHdSplitArmed?u("Annuler la scission"):u("Scinder au clic"),qaHdSplitArmed,canArm?std::function<void()>([this]{qaHdSplitArmed=!qaHdSplitArmed;}):std::function<void()>{});
  correction({148,618,157,30},u("Hauteur −1"),-1,0,0,0);
  correction({318,618,157,30},u("Hauteur +1"),1,0,0,0);
  correction({488,618,157,30},u("Vélocité −5"),0,-5,0,0);
  correction({658,618,157,30},u("Vélocité +5"),0,5,0,0);
  correction({828,618,167,30},u("Déplacer −10 ms"),0,0,-10,0);
  correction({1008,618,174,30},u("Raccourcir −10 ms"),0,0,0,-10);
  if(!qaHdSplitArmed){
   button(g,{632,572,230,38},u("Supprimer la note"),false,selected?std::function<void()>([this]{qaHdDeleteSelected();}):std::function<void()>{});
   button(g,{874,572,308,38},u("Restaurer toutes les notes"),false,(!qaHdOriginal&&!qaHdDragging&&qaHdTimeline.current()!=qaHdTimeline.source())?std::function<void()>([this]{qaHdRestoreSource();}):std::function<void()>{});
  }
  button(g,{1320,581,160,28},u("Articulation"),false,(selected&&!qaHdSplitArmed)?std::function<void()>([this]{qaHdChooseArt();}):std::function<void()>{});
  if(qaHdSplitArmed){
   label(g,u("Cliquez dans une note pour la scinder."),{632,572,535,38},15,ice);
   if(R(148,368,1034,45).contains(hover)){
    const auto tick=T::fromPixel(hover.x-148,view,1034);const int index=qaHdTimeline.noteAt(tick);
    if(index>=0&&tick>qaHdTimeline.current()[size_t(index)].start){
     g.setColour(ice);g.drawVerticalLine(int(hover.x),355,425);
    }
   }
  }
#ifdef LIBERTY_AT_HYBRID_PREVIEW
  if(atHdOpen&&!qaHdSnapshot){
   button(g,{1210,535,270,40},u("Vers Song Track · HD"),atHdCanAdd(),atHdCanAdd()?std::function<void()>([this]{atHdAdd();}):std::function<void()>{});
   button(g,{1210,581,100,28},"1/"+juce::String(16/(1<<atQuant)),false,[this]{atQuant=(atQuant+1)%4;atHdNotice.clear();});
   label(g,atHdTransferStatus(),{1210,613,270,32},11,muted);
   label(g,atHdNotice,{148,486,1034,36},13,ice);
  }else
#endif
  label(g,u("Qualification uniquement"),{1210,613,270,22},12,muted);
 }
#endif
 void audioTracker(juce::Graphics& g){
  box(g,{20,138,1500,550},bg,border,4);tracked(g,"05 / TRANSCRIPTION",{42,151,126,23},11,copper);box(g,{170,152,59,18},bg,border,3);g.setColour(ice);g.fillEllipse(176,159,4,4);tracked(g,u("APERÇU"),{185,152,42,18},9,muted);
  label(g,u("Analyse audio"),{42,176,920,39},28,ink,true);if(atName.isNotEmpty()&&atHasAnalysis){auto detected=atEffectiveNotes();int hints=int(std::count_if(detected.begin(),detected.end(),[this](const auto& n){return n.manualArt>0||(n.manualArt<0&&atArticulation(n).kind!=ATArt::none);}));label(g,juce::String(int(detected.size()))+u(" notes / ")+juce::String(hints)+u(" articulations"),{920,176,260,22},13,ice,true,juce::Justification::centredRight);}label(g,u("Visualisez les transitoires, les inflexions et les notes d'une prise de basse."),{42,216,1100,20},14,muted);
#ifdef LIBERTY_AT_HYBRID_PREVIEW
  if(atHdReady)button(g,{1190,151,145,32},u("Édition HD"),false,[this]{atHdOpen=true;atPlaying=false;});
  button(g,{1343,151,155,32},u("Importer dense"),false,[this]{atChoose(true);});
  button(g,{976,151,206,32},u("Dense + notes courtes"),false,[this]{atChoose(true,true);});
#endif
  button(g,{1190,194,113,32},"Transitoires",atMarkers,[this]{atMarkers=!atMarkers;});
  button(g,{1310,194,188,32},atName.isEmpty()?u("MIDI · Maquette"):u("Vers Song Track"),atCanAdd(),atCanAdd()?std::function<void()>([this]{atAdd();}):std::function<void()>{});
  box(g,{42,242,1141,411},panel,border,4);box(g,{51,248,385,34},bg,border,3);g.setColour(copper.withAlpha(.55f));for(int x=55;x<431;x+=8){g.drawHorizontalLine(249,float(x),float(x+4));g.drawHorizontalLine(280,float(x),float(x+4));}
  g.setColour(copper);g.drawLine(65,255,65,267,1.5f);g.drawLine(61,263,65,267,1.5f);g.drawLine(69,263,65,267,1.5f);label(g,atName.isEmpty()?u("Déposer un fichier audio"):atName,{79,249,346,17},12,ink,true);tracked(g,"WAV / AIFF / FLAC",{79,266,346,14},9,muted);hit({51,248,385,34},[this]{atChoose();});
  button(g,{443,248,80,34},u("Réinit."),false,[this]{atReset();});
  button(g,{531,248,103,34},u("Corriger"),atEditing,(!atEditing&&atHasAnalysis&&atName.isNotEmpty()&&!atDetectedNotes().empty())?std::function<void()>([this]{atBeginEdit();}):std::function<void()>{});
  button(g,{642,248,98,34},atCompareOriginal?u("A · Original"):u("B · Corrigé"),atCompareOriginal,atEditing?std::function<void()>([this]{atToggleCompare();}):std::function<void()>{});
  button(g,{748,248,82,34},u("Multi"),atMulti,atEditing?std::function<void()>([this]{atToggleMulti();}):std::function<void()>{});
  button(g,{838,248,92,34},u("1/")+juce::String(16/(1<<atQuant)),false,atEditing?std::function<void()>([this]{atQuant=(atQuant+1)%4;atNotice.clear();}):std::function<void()>{});
  button(g,{938,248,72,34},atPlaying?u("Arrêt"):u("Basse"),atPlaying,[this]{if(atPlaying)stopLocal();else if(startLocal(atTransferNotes(),atName.isEmpty()?64:atClipBars()*16,bpm,true,4))atPlayStart=juce::Time::getMillisecondCounterHiRes();else atNotice=u("Aucune transcription jouable à écouter.");});
  button(g,{1018,248,28,34},"<",false,atStart>0?std::function<void()>([this]{atStart=juce::jmax(0,atStart-atWindow()/2);atPlaying=false;}):std::function<void()>{});
  button(g,{1050,248,28,34},">",false,atStart+atWindow()<256?std::function<void()>([this]{atStart=juce::jmin(256-atWindow(),atStart+atWindow()/2);atPlaying=false;}):std::function<void()>{});
  button(g,{1084,248,26,34},"-",false,atZoom>0?std::function<void()>([this]{atChangeZoom(-1);}):std::function<void()>{});
  label(g,juce::String(100*(1<<atZoom))+"%",{1112,248,33,34},10,muted,false,juce::Justification::centred);
  button(g,{1148,248,26,34},"+",false,atZoom<2?std::function<void()>([this]{atChangeZoom(1);}):std::function<void()>{});
  const float left=148,width=1034;float dx=width/atWindow();g.setColour(bg);g.fillRect(R(left,288,width,364));
  tracked(g,atName.isEmpty()?u("MES. / TEMPS"):u("TEMPS"),{52,289,92,20},9,muted);for(int j=0;j<=atWindow();++j){int k=atStart+j;if(k%16&&j!=0)continue;float x=left+j*dx;g.setColour(border.withAlpha(k%64==0?.9f:.4f));g.drawVerticalLine(int(x),288,652);if(j<atWindow()&&(k%16==0||j==0)){auto t=atName.isEmpty()?(k%64==0?juce::String(k/64+1).paddedLeft('0',2):juce::String(".")+juce::String((k%64)/16+1)):atTimeLabel(k);if(left+width-x>35)label(g,t,{x+4,289,juce::jmin(60.0f,left+width-x-4),20},10,muted,k%64==0);}}
  const float lines[]={311,487,569,600,652};for(float y:lines){g.setColour(border);g.drawHorizontalLine(int(y),42,1182);}g.drawVerticalLine(148,288,652);
  tracked(g,"AUDIO",{52,330,92,20},11,copper);label(g,atName.isEmpty()?"STYLE DI":u("Fichier"),{52,354,92,20},11,muted);label(g,juce::String(atRate/1000.0,1)+" kHz",{52,378,92,20},11,muted);
  tracked(g,u("HAUTEUR"),{52,494,92,20},10,ice);label(g,atName.isEmpty()?"E2 - C3":atHasAnalysis?"30 - 500 Hz":"--",{52,520,92,20},11,muted);tracked(g,u("NOTES RELEVÉES"),{50,571,95,28},9,copper);tracked(g,u("APERÇU MIDI"),{50,611,95,22},10,juce::Colour(0xff9cb59a));
  g.setColour(border);g.drawHorizontalLine(399,left,left+width);
  for(int j=0;j<atWindow();++j){int k=atStart+j;float h=atPeaks[size_t(k)]*.083f,rms=atRms[size_t(k)]*.083f;float x=left+j*dx;R bar(x+.7f,399-h,juce::jmax(1.0f,dx-1.4f),juce::jmax(1.0f,h*2));g.setColour(copper.withAlpha(.62f));g.fillRoundedRectangle(bar,.9f);if(rms>.5f){g.setColour(copper.brighter(.22f).withAlpha(.92f));g.fillRoundedRectangle(R(bar.getX(),399-rms,bar.getWidth(),rms*2),.9f);}}
  if(atMarkers){int index=0;float lastLabel=-100;for(int k:atTransients()){++index;if(k<atStart||k>=atStart+atWindow())continue;float x=left+(k-atStart)*dx;g.setColour(ice.withAlpha(.75f));for(int y=317;y<487;y+=9)g.drawVerticalLine(int(x),float(y),float(y+5));juce::Path tri;tri.addTriangle(x-3,312,x+3,312,x,319);g.fillPath(tri);if(x-lastLabel>24&&x<left+width-24){label(g,juce::String(index),{x+3,318,22,15},9,ice);lastLabel=x;}}}
  if(atName.isEmpty()){auto notes=atDemoNotes();{juce::Graphics::ScopedSaveState save(g);g.reduceClipRegion(148,488,1034,80);juce::Path curve;bool first=true;float prevY=548;for(const auto& n:notes){float x=left+(n.start*4-atStart)*dx,nw=n.length*4*dx,y=557-(n.pitch-28)*1.6f;if(first){curve.startNewSubPath(x,y+3);first=false;}else curve.lineTo(x,y+3);curve.lineTo(x+nw*.16f,y-2);curve.lineTo(x+nw*.45f,y+.7f);curve.lineTo(x+nw*.72f,y-1.1f);curve.lineTo(x+nw,y+1.5f);prevY=y;}if(!first){g.setColour(ice.withAlpha(.85f));g.strokePath(curve,juce::PathStrokeType(1.6f));auto bounds=curve.getBounds();curve.lineTo(bounds.getRight(),568);curve.lineTo(bounds.getX(),568);curve.closeSubPath();g.setColour(ice.withAlpha(.1f));g.fillPath(curve);}}for(const auto& n:notes){float x=left+(n.start*4-atStart)*dx,nw=n.length*4*dx;R nr=R(x,574,nw-1,21).getIntersection({left,570,width,29});if(!nr.isEmpty()){box(g,nr,copper.withAlpha(.7f),copper,2);if(nr.getWidth()>28)label(g,noteName(n.pitch),nr.reduced(3,0),10,bg,true);}R mr=R(x,645-(n.pitch-28)*.95f,nw-1,3).getIntersection({left,601,width,51});g.setColour(juce::Colour(0xff9cb59a));if(!mr.isEmpty())g.fillRect(mr);}}
  else if(atHasAnalysis){auto notes=atEffectiveNotes();if(atEditing&&atMulti&&!atCompareOriginal)hit({148,570,1034,29},[this]{atStartMarquee(hover);});{juce::Graphics::ScopedSaveState save(g);g.reduceClipRegion(148,488,1034,80);juce::Path curve;bool active=false;for(int j=0;j<atWindow();++j){int k=atStart+j;if(!atPitchVisible(k)){active=false;continue;}float x=left+(j+.5f)*dx,y=563-(atPitch[size_t(k)]-2250)*72.0f/4850.0f;if(!active){curve.startNewSubPath(x,y);active=true;}else curve.lineTo(x,y);g.setColour(ice.withAlpha(.7f));g.fillEllipse(x-1,y-1,2,2);}g.setColour(ice);g.strokePath(curve,juce::PathStrokeType(1.7f));}for(size_t ni=0;ni<notes.size();++ni){const auto& n=notes[ni];float x=left+(n.start-atStart)*dx,nw=(n.end-n.start)*dx;R nr=R(x,574,juce::jmax(1.0f,nw-1),21).getIntersection({left,570,width,29});if(!nr.isEmpty()){bool selected=atEditing&&!atCompareOriginal&&(atMulti?std::find(atSelection.begin(),atSelection.end(),int(ni))!=atSelection.end():int(ni)==atSelected);box(g,nr,selected?ice:copper.withAlpha(.7f),selected?ink:copper,2);if(atEditing&&!atCompareOriginal)hit(nr,[this,ni]{atNoteDown(int(ni),hover.x);});if(selected&&atDragging&&atDragDelta){float gx=x+(atDragMode==2?0:atDragDelta*dx),gw=nw+(atDragMode==1?-atDragDelta*dx:atDragMode==2?atDragDelta*dx:0);if(gw>0){auto ghost=R(gx,571,gw,25).getIntersection({left,570,width,29});if(!ghost.isEmpty()){g.setColour(ice);g.drawRect(ghost,1.0f);}}}auto artHint=n.manualArt<0?atArticulation(n):ATArtResult{};if(nr.getWidth()>132&&artHint.kind!=ATArt::none){auto desc=noteName(n.pitch)+u(" · ")+atArtLabel(artHint.kind)+u(" ")+juce::String(artHint.score)+"/100";if(nr.getWidth()>245&&atArtMetrics(artHint).isNotEmpty())desc+=u(" · ")+atArtMetrics(artHint);label(g,desc,nr.reduced(5,0),10,bg,true);}else if(nr.getWidth()>28)label(g,noteName(n.pitch)+(n.manualArt>=0&&nr.getWidth()>145?u(" · Manuel : ")+atEditedArtLabel(n):juce::String{}),nr.reduced(3,0),10,bg,true);if(artHint.kind!=ATArt::none&&nr.getWidth()>9){g.setColour(ice.withAlpha(.4f+.006f*artHint.score));g.fillRect(nr.getX()+1,nr.getY()+2,2.0f,nr.getHeight()-4);}}}if(atMarquee){auto r=atMarqueeRect();g.setColour(ice.withAlpha(.2f));g.fillRect(r);g.setColour(ice);g.drawRect(r,1.0f);}if(!atEditing||atCompareOriginal)for(const auto& event:atUnpitchedEvents()){float x=left+(event.start-atStart)*dx,nw=(event.end-event.start)*dx;R nr=R(x,574,juce::jmax(1.0f,nw-1),21).getIntersection({left,570,width,29});if(!nr.isEmpty()){box(g,nr,ice.withAlpha(.22f),ice,2);if(nr.getWidth()>70)label(g,u("Ghost ? 45"),nr.reduced(3,0),10,ink,true);}}const auto preview=atTransferNotes();for(const auto& n:preview){float x=left+float(atPreviewBin(n.start)-atStart)*dx,nw=float(atPreviewBin(n.start+n.length)-atPreviewBin(n.start))*dx;R mr=R(x,648-(n.pitch-22)*.95f,juce::jmax(1.0f,nw-1),3).getIntersection({left,601,width,51});g.setColour(juce::Colour(0xff9cb59a));if(!mr.isEmpty())g.fillRect(mr);}if(preview.empty())label(g,u("Transfert indisponible"),{left+16,606,width-32,36},11,muted);if(notes.empty()&&(atEditing||atUnpitchedEvents().empty()))label(g,u("Aucune note suffisamment fiable"),{left+16,570,width-32,29},11,muted);}
  else {label(g,u("Ancienne analyse · réimporter le fichier pour estimer les hauteurs"),{left+16,495,width-32,32},13,muted);label(g,u("Aucune note calculée pour cette source"),{left+16,570,width-32,29},11,muted);label(g,u("Aperçu MIDI indisponible"),{left+16,606,width-32,36},12,muted);}
  if(atPlaying){float f=float(std::fmod((juce::Time::getMillisecondCounterHiRes()-atPlayStart)/(atDuration*atWindow()/256.0),1.0));g.setColour(ice);g.drawVerticalLine(int(left+f*width),288,652);}
  box(g,{1193,242,305,411},panel,border,4);tracked(g,"IN",{1207,252,25,23},11,copper);label(g,u("Détection"),{1239,249,165,30},17,ink,true);label(g,juce::String(int(atTransients().size()))+" TR.",{1403,249,81,30},10,ice,true,juce::Justification::centredRight);
  tracked(g,atName.isEmpty()?u("NIVEAU / ILLUSTRATION"):u("CRÊTE DU FICHIER"),{1207,291,277,19},10,muted);int peak=*std::max_element(atPeaks.begin(),atPeaks.end());for(int j=0;j<24;++j){g.setColour(j<peak*24/1000?(j<19?juce::Colour(0xff9cb59a):copper):bg);g.fillRect(R(1207+j*11.55f,314,9.5f,10));}
  if(atEditing&&!atCompareOriginal){
   bool chosen=atSelected>=0&&atSelected<int(atEdited.size());label(g,u("CORRECTIONS"),{1207,333,118,22},12,ice,true);button(g,{1330,333,29,22},"-",false,chosen?std::function<void()>([this]{atChangeVelocity(-1);}):std::function<void()>{});label(g,chosen?u("Vél. ")+juce::String(atNoteVelocity(atEdited[size_t(atSelected)])):u("Vél. —"),{1362,333,90,22},11,ink,true,juce::Justification::centred);button(g,{1455,333,29,22},"+",false,chosen?std::function<void()>([this]{atChangeVelocity(1);}):std::function<void()>{});
   label(g,chosen?noteName(atEdited[size_t(atSelected)].pitch)+u(" · ")+juce::String(atEdited[size_t(atSelected)].start*atDuration/256.0,0)+u(" ms · ")+juce::String((atEdited[size_t(atSelected)].end-atEdited[size_t(atSelected)].start)*atDuration/256.0,0)+u(" ms long"):u("Sélectionner une note"),{1207,359,277,23},12,ink,true);
   auto editButton=[&](R r,const juce::String& name,int op){bool enabled=chosen&&(!(op==6||op==7)||atTargets().size()==1);button(g,r,name,false,enabled?std::function<void()>([this,op]{atEditOperation(op);}):std::function<void()>{});};
   editButton({1207,390,135,28},u("Hauteur -"),0);editButton({1349,390,135,28},u("Hauteur +"),1);
   editButton({1207,425,135,28},u("Début -"),2);editButton({1349,425,135,28},u("Début +"),3);
   editButton({1207,460,135,28},u("Fin -"),4);editButton({1349,460,135,28},u("Fin +"),5);
   editButton({1207,495,135,28},u("Scinder"),6);editButton({1349,495,135,28},u("Fusionner"),7);
   editButton({1207,530,135,28},u("Supprimer"),8);button(g,{1349,530,135,28},u("Articulation"),false,chosen?std::function<void()>([this]{atChooseArt();}):std::function<void()>{});
   label(g,atMulti?juce::String(int(atSelection.size()))+u(" notes"):chosen&&atEdited[size_t(atSelected)].manualArt>=0?atEditedArtLabel(atEdited[size_t(atSelected)]):u("Articulation estimée"),{1207,561,135,22},11,muted);button(g,{1349,561,135,25},u("Note originale"),false,chosen&&atTargets().size()==1?std::function<void()>([this]{atRestoreOne();}):std::function<void()>{});
   button(g,{1207,622,135,26},u("Dupliquer"),false,chosen?std::function<void()>([this]{atDuplicate();}):std::function<void()>{});button(g,{1349,622,135,26},u("Tout restaurer"),false,atEdited!=atDetectedNotes()?std::function<void()>([this]{atRestoreOriginal();}):std::function<void()>{});
   button(g,{1207,592,135,29},u("Annuler"),false,!atEditUndo.empty()?std::function<void()>([this]{atEditHistory(false);}):std::function<void()>{});button(g,{1349,592,135,29},u("Rétablir"),false,!atEditRedo.empty()?std::function<void()>([this]{atEditHistory(true);}):std::function<void()>{});
  }else if(atCompareOriginal){label(g,u("A · Analyse originale"),{1207,350,277,30},14,ice,true);label(g,u("Corrections conservées en B"),{1207,390,277,26},12,muted);label(g,juce::String(int(atDetectedNotes().size()))+u(" notes originales"),{1207,425,277,24},12,ink);label(g,juce::String(int(atEdited.size()))+u(" notes corrigées"),{1207,455,277,24},12,ink);}
  else{
  const char* names[]={"Sensibilité de détection","Seuil des transitoires","Précision de hauteur","Seuil de bruit","Séparation des notes","Longueur minimale","Humanisation"};
  for(int i=0;i<7;++i){auto r=atSliderBounds(i);bool enabled=atName.isEmpty()||(i!=6&&(i!=2||atHasAnalysis));auto val=juce::String(i==3?atValues[size_t(i)]-100:atValues[size_t(i)])+(i==3?" dB":i==5?" ms":"%");label(g,u(names[i]),{r.getX(),r.getY()-19,205,18},11,enabled?muted:border);label(g,val,{r.getRight()-66,r.getY()-19,66,18},11,enabled?copper:muted,true,juce::Justification::centredRight);g.setColour(bg);g.fillRoundedRectangle(R(r.getX(),r.getCentreY()-2,r.getWidth(),4),2);g.setColour(enabled?copper:border);g.fillRoundedRectangle(R(r.getX()+r.getWidth()*atValues[size_t(i)]/100.0f-3,r.getCentreY()-4,6,8),2);if(enabled)hit(r,[this,i]{atSlider=i;atSetSlider(i,hover.x);});}
  label(g,"Quantification",{1207,550,140,25},11,(atName.isEmpty()||atHasAnalysis)?muted:border);button(g,{1357,550,127,25},"1/"+juce::String(16/(1<<atQuant)),false,(atName.isEmpty()||atHasAnalysis)?std::function<void()>([this]{atQuant=(atQuant+1)%4;atNotice.clear();}):std::function<void()>{});
  }
  g.setColour(ice);g.fillEllipse(42,675,4,4);label(g,atNotice.isNotEmpty()?atNotice:atName.isEmpty()?u("Signal et notes de démonstration · aucun enregistrement ni sortie MIDI"):atTransferStatus(),{52,661,1100,28},12,muted);tracked(g,juce::String(atRate/1000.0,1)+" kHz / "+juce::String(atBits)+" BIT / "+juce::String(atDuration/1000.0,2)+" s",{1190,661,308,28},10,muted,juce::Justification::centredRight);
 }

 void songTrack(juce::Graphics& g){
  float top=collapsed?839.0f:700.0f;
  box(g,{20,top,1500,876-top});tracked(g,"SONG TRACK",{35,top+3,120,31},12,copper);
  g.setColour(border);g.drawVerticalLine(156,top+7,top+31);label(g,"Late Night Session",{166,top+3,230,31},13,ink);
  button(g,{942,top+3,78,32},"+ Groove",false,[this]{chooseTrack(0);});button(g,{1026,top+3,83,32},"+ Section",false,[this]{chooseTrack(1);});button(g,{1115,top+3,84,32},"+ Accord",false,[this]{chooseTrack(2);});box(g,{1212,top+5,126,28},bg,border,3);label(g,"Mes. "+juce::String(selectedBar+1)+" / 16",{1218,top+5,114,28},11.5f,muted,false,juce::Justification::centred);
  button(g,{1480,top+3,30,32},collapsed?"+":u("−"),false,[this]{collapsed=!collapsed;});
  if(collapsed)return;
  const float start=159,step=84.7f,gy=top+39;
  label(g,"MESURE",{30,gy,110,19},10,muted,true);
  for(int i=0;i<16;++i){float x=start+step*i;g.setColour(border);g.drawVerticalLine(int(x),gy,870);for(int j=1;j<beatsPerBar;++j){g.setColour(border.withAlpha(.34f));g.drawVerticalLine(int(x+step*j/beatsPerBar),gy,870);}label(g,juce::String(i+1),{x+5,gy,step-10,19},11,muted);}g.setColour(border.withAlpha(.75f));for(float line:{gy+20,gy+49,gy+68})g.drawHorizontalLine(int(line),30,1514);
  g.setColour(copper.withAlpha(.85f));g.fillRoundedRectangle(R(31,gy+31,7,7),1);g.setColour(ice.withAlpha(.75f));g.fillRoundedRectangle(R(31,gy+55,7,7),1);label(g,"Sections",{45,gy+20,96,29},11,ink);label(g,"Accords",{45,gy+49,96,18},11,ink);g.setColour(copper);drawTabIcon(g,0,35,gy+87);label(g,"Style - Basse",{48,gy+68,101,39},12,copper,true);
  for(int i=0;i<4;++i){
   float x=start+step*4*i;auto col=i==1?ice:i==2?juce::Colour(0xffc6b184):copper;
   if(sectionNames[size_t(i)].isNotEmpty()){box(g,{x,gy+21,step*4-2,28},bg.overlaidWith(col.withAlpha(.20f)),col.withAlpha(.45f),2);label(g,sectionNames[size_t(i)],{x+8,gy+21,step*4-16,28},12,col,true);}
  }
  for(int i=0;i<16;){
   const auto& c=trackClips[size_t(i)];float x=start+step*i;int len=c.bars;
   if(!len){int next=i+1;while(next<16&&!trackClips[size_t(next)].bars)++next;float w=step*(next-i)-2;box(g,{x,gy+70,w,61},bg,border,2);g.setColour(muted.withAlpha(.20f));for(float dx=4;dx<w-5;dx+=8){g.fillRect(x+dx,gy+74,4.0f,1.0f);g.fillRect(x+dx,gy+126,4.0f,1.0f);}label(g,u("+ Glisser un groove"),{x+3,gy+70,w-6,61},12,muted,false,juce::Justification::centred);i=next;continue;}
   const float w=step*len-2;auto col=(i/4)%3==1?ice:(i/4)%3==2?juce::Colour(0xffc6b184):copper;
   box(g,{x,gy+70,w,61},bg.overlaidWith(col.withAlpha(.11f)),col.withAlpha(.5f),2);label(g,c.name,{x+9,gy+74,w-65,24},13,col,true);label(g,juce::String(len)+" mes.",{x+w-52,gy+74,46,24},10,muted,false,juce::Justification::centredRight);
   if(c.customNotes){for(const auto& n:c.notes){float nx=x+10+(w-20)*n.start/float(c.capacity()),ny=gy+101+20.0f*(64-n.pitch)/36.0f;g.setColour(col.withAlpha(.85f));g.fillRect(nx,ny,juce::jmax(1.0f,(w-20)*n.length/float(c.capacity())-1),2.0f);}label(g,u("Édité · ")+c.meterLabel(),{x+10,gy+91,w-20,13},10,muted);}else if(c.groove>=0){if(w>=300){label(g,juce::String::charToString(juce::juce_wchar(65+c.variation))+"  /  "+juce::String(c.tempo)+" BPM  /  S "+juce::String(c.swing)+"%  /  H "+juce::String(c.human)+"%",{x+10,gy+91,w-20,13},10,muted);}float st=(w-20)/16;for(int j=0;j<16;++j)if(grooveVisualNote(c.groove,j,c.variation)){g.setColour(col.withAlpha(.78f));g.fillRect(x+10+st*(j+grooveVisualOffset(c.groove,j,c.swing,c.human)),gy+(w>=300?106:100)+(w>=300?12:18)*grooveVisualPitch(c.groove,j,c.variation),st*.74f,2.0f);}}
   else {float st=(w-20)/14;for(int j=0;j<14;++j){g.setColour(col.withAlpha(.7f));g.fillRect(x+10+float(j)*st,gy+108+float((j*7)%4)*3,st*.68f,2.0f);}}
   i+=len;
  }
  for(int i=0;i<16;++i){float x=start+step*i;label(g,chordNames[size_t(i)],{x+4,gy+50,step-8,17},11,muted);hit({x,gy,step,132},[this,i]{selectedBar=i;});hit({x,gy,step,20},[this,i]{selectedBar=i;beatPosition=double(i*beatsPerBar);});}
  g.setColour(copper.withAlpha(.045f));g.fillRect(R(start+step*selectedBar,gy,step,132));g.setColour(copper.withAlpha(.55f));g.drawRect(R(start+step*selectedBar,gy,step,132),.8f);
  if(loop){g.setColour(copper);g.fillRect(start,gy,step*16,2.0f);}
  g.setColour(ice);const float playhead=start+step*float(beatPosition/beatsPerBar);g.drawVerticalLine(int(playhead),gy,870);juce::Path caret;caret.addTriangle(playhead-4,gy,playhead+4,gy,playhead,gy+6);g.fillPath(caret);

 }
 void transport(juce::Graphics& g){
  box(g,{20,885,1500,52});button(g,{32,895,95,32},"HOST SYNC",false,{});
  label(g,"TEMPO",{135,889,92,14},10,muted,true);box(g,{135,905,92,25},bg,border,3);button(g,{135,905,19,25},"-",false,[this]{bpm=juce::jmax(40,bpm-1);});label(g,juce::String(bpm),{155,905,52,25},14,ink,true,juce::Justification::centred);button(g,{208,905,19,25},"+",false,[this]{bpm=juce::jmin(240,bpm+1);});label(g,"BPM",{231,905,30,25},10,muted);
  field(g,{267,889,65,43},"MESURE",juce::String(beatsPerBar)+"/4");hit({267,889,65,43},[this]{beatsPerBar=beatsPerBar==4?3:4;beatPosition=0;});box(g,{584,889,110,43},bg,border,4);tracked(g,"POSITION",{594,892,90,14},10,muted);tracked(g,positionText(),{594,908,90,20},15,ice);
  button(g,{709,894,33,34},"|<",false,[this]{const bool was=play;stopLocal();beatPosition=0;if(was)startTransport();});button(g,{748,894,33,34},u("■"),false,[this]{stopLocal();uiStore.stopAudition();beatPosition=0;});
  button(g,{787,894,40,34},play?"II":u("▶"),play,[this]{if(play)stopLocal();else startTransport();});button(g,{930,894,300,34},songUsesActiveArt?u("SONG : ")+u(arts[size_t(art)]):u("SONG : articulations des notes"),songUsesActiveArt,[this]{songUsesActiveArt=!songUsesActiveArt;});button(g,{885,894,34,34},u("↔"),loop,[this]{loop=!loop;if(play)startTransport();});
  label(g,"SORTIE MASTER", {1248,890,125,25},10,muted,true);label(g,u("— dB"),{1376,890,61,25},11,muted,true);for(int i=0;i<18;++i){g.setColour(border);g.fillRect(1390.0f+i*6.2f,914.0f,4.0f,4.0f);g.fillRect(1390.0f+i*6.2f,920.0f,4.0f,4.0f);}
  label(g,u("G5.4 · doigts / médiator / ghost / staccato / slap / pop / mute"),{20,939,850,19},11,muted);
#ifdef LIBERTY_AT_HYBRID_PREVIEW
  label(g,"HYBRID PREVIEW / v0.1.6.14",{1120,939,400,19},11,muted,true,juce::Justification::centredRight);
#else
  label(g,"FACTORY BANK / G5.4 / v0.1.6.18",{1120,939,400,19},11,muted,true,juce::Justification::centredRight);
#endif
 }
};
#ifdef STYLE_UI_QA
#endif
const liberty::bass::Bank& factoryBassBank(){
    static const auto bank=[] {
        liberty::bass::Bank b;
        for(int t=0;t<2;++t)for(int root=28;root<=39+t;++root){
            const auto key=juce::String(t?"pick_":"finger_")+juce::String(root)+"_wav";
            int bytes=0;const char* data=BassFactoryData::getNamedResource(key.toRawUTF8(),bytes);
            b.put(t?liberty::bass::Touch::pick:liberty::bass::Touch::finger,root,
                liberty::bass::Sample::wav(data,bytes>0?std::size_t(bytes):0));
        }
        for(int t=0;t<2;++t)for(int root:liberty::bass::Bank::roots){
            auto touch=t?liberty::bass::Touch::pick:liberty::bass::Touch::finger;
            for(int layer=0;layer<liberty::bass::Bank::layers(touch);++layer)for(int rr=0;rr<2;++rr){
                auto key="ms_"+juce::String(t)+"_"+juce::String(root)+"_"+juce::String(layer)+"_"+juce::String(rr)+"_wav";
                int bytes=0;const char* data=BassMultisampleData::getNamedResource(key.toRawUTF8(),bytes);
                b.putMulti(touch,root,layer,rr,liberty::bass::Sample::wav(data,bytes>0?std::size_t(bytes):0));
            }
        }
        b.sealMulti();
        for(int id:liberty::bass::Bank::artIds)for(int root:liberty::bass::Bank::roots)
            for(int layer=0;layer<liberty::bass::Bank::artLayers(id);++layer)for(int rr=0;rr<2;++rr){
                const auto key="art_"+juce::String(id)+"_"+juce::String(root)+"_"+juce::String(layer)+"_"+juce::String(rr)+"_wav";
                int bytes=0;const char* data=BassArticulationData::getNamedResource(key.toRawUTF8(),bytes);
                b.putArt(id,root,layer,rr,liberty::bass::Sample::wav(data,bytes>0?std::size_t(bytes):0));
            }
        b.sealArt();
        for(int id:liberty::bass::Bank::perfIds)for(int root=28;root<=64;++root)
            if(liberty::bass::Bank::perfHasRoot(id,root))
              for(int layer=0;layer<liberty::bass::Bank::perfLayers(id);++layer)for(int rr=0;rr<liberty::bass::Bank::perfTakes(id);++rr){
                const auto key=id==19?("mute_"+juce::String(root)+"_"+juce::String(layer)+"_"+juce::String(rr)+"_wav"):
                    ("perf_"+juce::String(id)+"_"+juce::String(root)+"_wav");
                int bytes=0;const char* data=BassPerformanceData::getNamedResource(key.toRawUTF8(),bytes);
                b.putPerformance(id,root,layer,rr,liberty::bass::Sample::wav(data,bytes>0?std::size_t(bytes):0));
              }
        b.sealPerformance();
        int harmonicBytes=0;
        const char* harmonicData=BassHarmonicsData::getNamedResource("harmonic_60_wav",harmonicBytes);
        b.putHarmonic(liberty::bass::Sample::wav(harmonicData,harmonicBytes>0?std::size_t(harmonicBytes):0));
        for(int kind=0;kind<2;++kind)for(int rr=0;rr<5;++rr){
            const auto key=juce::String(kind?"fret_":"contact_")+juce::String(rr)+"_wav";
            int bytes=0;const char* data=BassNoiseData::getNamedResource(key.toRawUTF8(),bytes);
            b.putNoise(kind,rr,liberty::bass::Sample::wav(data,bytes>0?std::size_t(bytes):0));
        }
        b.sealNoise();
        return b;
    }();
    return bank;
}
class Processor final : public juce::AudioProcessor {
public:
    Processor() : AudioProcessor(BusesProperties().withOutput("Output",juce::AudioChannelSet::stereo(),true)) {}
    const juce::String getName() const override { return "LA BASSE"; }
    void prepareToPlay(double rate,int) override {sampleRate=rate;mixerEngine.reset(rate,MixerSettings::unpack(uiState.mixerWord.load(std::memory_order_acquire)));scheduler.reset();hostBass.reset(rate);clipBass.reset(rate);previewBass.reset(rate);localBass.reset(rate);localClock.reset();clipNoiseWasPlaying=false;audioEpoch=uiState.liveMidi.epoch.load(std::memory_order_acquire);}
    void releaseResources() override {mixerEngine.reset(sampleRate);scheduler.reset();hostBass.reset(sampleRate);clipBass.reset(sampleRate);previewBass.reset(sampleRate);localBass.reset(sampleRate);localClock.reset();}
    bool isBusesLayoutSupported(const BusesLayout& l) const override { return l.getMainOutputChannelSet()==juce::AudioChannelSet::stereo(); }
    void processBlock(juce::AudioBuffer<float>& b,juce::MidiBuffer& m) override {
        b.clear();
        if(b.getNumSamples()<=0){m.clear();return;}
        const unsigned epoch=uiState.liveMidi.epoch.load(std::memory_order_acquire);
        if(epoch!=audioEpoch){audioEpoch=epoch;clipBass.releaseAll();}
        const unsigned mix=uiState.noiseMix.load(std::memory_order_acquire);
        const float strings=float(mix&255u)/100.f,frets=float((mix>>8)&255u)/100.f;
        hostBass.setNoiseMix(strings,frets);previewBass.setNoiseMix(strings,frets);localBass.setNoiseMix(strings,frets);
        const int art=uiState.bassArt.load(std::memory_order_acquire);
        const auto touch=art==1?liberty::bass::Touch::pick:liberty::bass::Touch::finger;
        hostBass.setTouch(touch);hostBass.setArticulation(art);clipBass.setTouch(touch);
        mixerEngine.set(MixerSettings::unpack(uiState.mixerWord.load(std::memory_order_acquire)),
                        ToneSettings::unpack(uiState.toneWord.load(std::memory_order_acquire)));
        mixerEngine.beginBlock();
        auto render=[&](liberty::bass::Engine& engine,int source,int start,int end){
            for(int i=start;i<end;++i){const auto x=mixerEngine.strip(source,engine.next());
                if(b.getNumChannels()>0)b.addSample(0,i,x.l);
                if(b.getNumChannels()>1)b.addSample(1,i,x.r);}
        };
        auto renderMidi=[&](liberty::bass::Engine& engine,const juce::MidiBuffer& events){
            int pos=0;
            for(const auto e:events){
                const int next=juce::jlimit(pos,b.getNumSamples(),e.samplePosition);
                render(engine,0,pos,next);pos=next;
                if(e.numBytes==3)engine.event(e.data[0],e.data[1],e.data[2]);
            }
            render(engine,0,pos,b.getNumSamples());
        };
        renderMidi(hostBass,m);m.clear();
        const bool changed=uiState.liveMidi.consume();
        bool playing=false;double ppq=0,tempo=0;
        if(auto* host=getPlayHead())if(auto position=host->getPosition()){
            auto beat=position->getPpqPosition(),bpm=position->getBpm();
            if(beat&&bpm){playing=position->getIsPlaying();ppq=*beat;tempo=*bpm;}
        }
        const bool continuous=playing&&clipNoiseWasPlaying&&std::abs(ppq-clipNoiseExpected)<.0001;
        if(!continuous)clipBass.clearNoise();
        clipBass.setNoiseMix(continuous?strings:0.f,continuous?frets:0.f);
        clipNoiseWasPlaying=playing;
        clipNoiseExpected=sampleRate>0?ppq+b.getNumSamples()*tempo/(60.*sampleRate):ppq;
        const auto& soundPlan=uiState.liveMidi.current();
        int clipPos=0;
        scheduler.process(soundPlan.midi,changed,playing,ppq,tempo,sampleRate,b.getNumSamples(),
            uiState.liveMidi.epoch.load(std::memory_order_acquire),[&](const liberty::live::Event& e,int sample){
                const std::uint8_t data[]={e.status,e.d1,e.d2};m.addEvent(data,3,sample);
                const int next=juce::jlimit(clipPos,b.getNumSamples(),sample);
                render(clipBass,1,clipPos,next);clipPos=next;
                if(e.status==0x90&&e.d2&&e.d1>=28&&e.d1<=64)
                    clipBass.noteOnArt(0,e.d1,e.d2,soundPlan.resolve(e.d1,e.tick,ppq*liberty::piano::ppq));
                else clipBass.event(e.status,e.d1,e.d2);
            });
        render(clipBass,1,clipPos,b.getNumSamples());
        if(!continuous)clipBass.clearNoise();
        const auto request=uiState.preview.load(std::memory_order_acquire);
        if(request!=seenPreview){
            seenPreview=request;
            const int previewArt=int((request>>14)&31u);
            previewBass.setTouch(previewArt==1?liberty::bass::Touch::pick:liberty::bass::Touch::finger);
            if((request>>7)&127u)previewBass.audition(0,int(request&127u),int((request>>7)&127u),previewArt,int(sampleRate*.65));
            else previewBass.releaseAll();
        }
        const bool localChanged=uiState.localPlayback.consume();
        const auto& localPlan=uiState.localPlayback.current();
        auto releaseLocal=[&]{localBass.releaseAll();};
        if(localChanged)localClock.start(localPlan,epoch,releaseLocal);
        for(int i=0;i<b.getNumSamples();++i){
            localClock.next(localPlan,epoch,sampleRate,[&](const liberty::bass::local::Event& e){
                if(e.velocity){const int resolved=localPlan.articulation(e,uiState.songArtOverride.load(std::memory_order_acquire));localBass.setTouch(resolved==1?liberty::bass::Touch::pick:liberty::bass::Touch::finger);localBass.noteOnArt(0,e.note,e.velocity,resolved);}
                else localBass.noteOff(0,e.note);
            },releaseLocal);
            const auto v=mixerEngine.strip(2,previewBass.next()+localBass.next());
            if(b.getNumChannels()>0)b.addSample(0,i,v.l);if(b.getNumChannels()>1)b.addSample(1,i,v.r);
        }
        if(localClock.active())uiState.localPosition.store(unsigned(localClock.position()*1000.),std::memory_order_relaxed);
        else if(localPlan.generation)uiState.localFinished.store(localPlan.generation,std::memory_order_release);
        float peak=0.f;
        if(b.getNumChannels()>0)for(int i=0;i<b.getNumSamples();++i){
            auto x=mixerEngine.finish({b.getSample(0,i),b.getNumChannels()>1?b.getSample(1,i):b.getSample(0,i)});
            peak=std::max(peak,std::max(std::abs(x.l),std::abs(x.r)));
            b.setSample(0,i,x.l);if(b.getNumChannels()>1)b.setSample(1,i,x.r);
        }
        for(int i=0;i<3;++i)uiState.mixerPeak[i].store(unsigned(std::min(1.f,mixerEngine.meter(i))*10000.f),std::memory_order_relaxed);
        uiState.tonePeak.store(unsigned(peak*10000.f),std::memory_order_relaxed);
    }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 1.5; }
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override { return new FoundationEditor(*this,uiState); }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return "Style"; }
    void changeProgramName(int,const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock& b) override {const auto json=uiState.read().first;b.replaceAll(json.toRawUTF8(),size_t(json.getNumBytesAsUTF8()));}
    void setStateInformation(const void* data,int bytes) override {if(data==nullptr||bytes<=0||bytes>524288)return;auto json=juce::String::fromUTF8(static_cast<const char*>(data),bytes);auto parsed=juce::JSON::parse(json);if(auto* o=parsed.getDynamicObject();o&&int(o->getProperty("schema"))==1){uiState.bassArt.store(juce::jlimit(0,21,int(o->getProperty("articulation"))),std::memory_order_release);auto songMode=o->getProperty("songUsesActiveArt");uiState.songArtOverride.store(songMode.isBool()&&bool(songMode)?uiState.bassArt.load(std::memory_order_relaxed):-1,std::memory_order_release);auto vals=o->getProperty("values");float strings=.30f,frets=.50f;
        if(auto* a=vals.getArray();a&&a->size()==13){
            auto read=[&](int i,float fallback){const auto& v=a->getReference(i);return (v.isInt()||v.isInt64()||v.isDouble())&&std::isfinite(double(v))?float(juce::jlimit(0.,1.,double(v))):fallback;};
            strings=read(8,strings);frets=read(9,frets);
        }uiState.setNoiseMix(strings,frets);uiState.toneWord.store(decodeTone(o->getProperty("tone")).pack(),std::memory_order_release);uiState.mixerWord.store(decodeMixer(o->getProperty("mixer")).pack(),std::memory_order_release);uiState.restore(json);}}
private:
    UiStateStore uiState;
    liberty::live::Scheduler scheduler;
    liberty::bass::mixer::Engine mixerEngine;
    liberty::bass::Engine hostBass{factoryBassBank()},clipBass{factoryBassBank()},previewBass{factoryBassBank()};
    liberty::bass::Engine localBass{factoryBassBank()};
    liberty::bass::local::Clock localClock;
    unsigned seenPreview=0,audioEpoch=0;
    double sampleRate=0;
    bool clipNoiseWasPlaying=false;double clipNoiseExpected=0;
};
}
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Processor(); }

#ifdef STYLE_UI_QA
bool styleBassFactoryQA(){return factoryBassBank().complete()&&factoryBassBank().multisampleReady()&&factoryBassBank().articulationReady()&&factoryBassBank().performanceReady()&&factoryBassBank().harmonicReady()&&factoryBassBank().noiseReady();}
bool styleBassMixQA(juce::AudioProcessorEditor& e,int id,int mute){return static_cast<FoundationEditor&>(e).qaBassMix(id,mute);}
bool styleBassToneQA(juce::AudioProcessorEditor& e,int id){return static_cast<FoundationEditor&>(e).qaBassTone(id);}
void styleBassArtSelectQA(juce::AudioProcessorEditor& e,int id){static_cast<FoundationEditor&>(e).qaBassArtSelect(id);}
void styleBassArtPreviewQA(juce::AudioProcessorEditor& e,int id){static_cast<FoundationEditor&>(e).qaBassArtPreview(id);}
bool styleBassArtClipQA(juce::AudioProcessorEditor& e,int id){return static_cast<FoundationEditor&>(e).qaBassArtClip(id);}
bool styleLocalAudioClickQA(juce::AudioProcessorEditor& e,int action){return static_cast<FoundationEditor&>(e).qaLocalAudioClick(action);}
bool styleSongArtSetupQA(juce::AudioProcessorEditor& e,int mode,int id){return static_cast<FoundationEditor&>(e).qaSongArtSetup(mode,id);}
bool styleSongArtClickQA(juce::AudioProcessorEditor& e,int id){return static_cast<FoundationEditor&>(e).qaSongArtClick(id);}
void styleLocalAudioStopQA(juce::AudioProcessorEditor& e){static_cast<FoundationEditor&>(e).qaLocalAudioStop();}
void styleBassAuditionQA(juce::AudioProcessorEditor& e){static_cast<FoundationEditor&>(e).qaBassAudition();}
void setStyleQAState(juce::AudioProcessorEditor& e,int state){static_cast<FoundationEditor&>(e).qaState(state);}
bool runStyleFretQA(juce::AudioProcessorEditor& e,juce::String& report){return static_cast<FoundationEditor&>(e).qaFret(report);}
bool styleHasArtwork(juce::AudioProcessorEditor& e){return static_cast<FoundationEditor&>(e).qaArtwork();}
bool styleHasReferenceArtwork(juce::AudioProcessorEditor& e){return static_cast<FoundationEditor&>(e).qaReferenceArtwork();}
bool runStyleFretClickQA(juce::AudioProcessorEditor& e,juce::String& report){return static_cast<FoundationEditor&>(e).qaFretClicks(report);}
bool runStyleAcousticExport(juce::AudioProcessorEditor& e,const juce::File& file,juce::String& report,int windowMs){return static_cast<FoundationEditor&>(e).qaExportAcoustic(file,report,windowMs);}
bool seedStyleMidiProfileQA(juce::AudioProcessorEditor& e){return static_cast<FoundationEditor&>(e).qaProfileState();}
std::vector<std::uint8_t> styleMidiProfileBytesQA(juce::AudioProcessorEditor& e){return static_cast<FoundationEditor&>(e).qaProfileMidi().bytes;}
bool styleMidiProfileArmedQA(juce::AudioProcessorEditor& e){return static_cast<FoundationEditor&>(e).qaProfileIsArmed();}
bool armStyleMidiProfileQA(juce::AudioProcessorEditor& e){return static_cast<FoundationEditor&>(e).qaProfileArm();}
bool armStyleLiveMidiQA(juce::AudioProcessorEditor& e){return static_cast<FoundationEditor&>(e).qaArmLiveMidi();}
void disarmStyleLiveMidiQA(juce::AudioProcessorEditor& e){static_cast<FoundationEditor&>(e).qaDisarmLiveMidi();}
bool runStyleInteractionQA(juce::AudioProcessorEditor& e,juce::String& report){return static_cast<FoundationEditor&>(e).qaInteractions(report);}
void seedStyleUiState(juce::AudioProcessorEditor& e){static_cast<FoundationEditor&>(e).qaSeedState();}
juce::String snapshotStyleUiState(juce::AudioProcessorEditor& e){return static_cast<FoundationEditor&>(e).qaStateSnapshot();}
void syncStyleUiState(juce::AudioProcessorEditor& e){static_cast<FoundationEditor&>(e).qaSyncState();}
#endif
