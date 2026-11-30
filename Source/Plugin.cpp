#include <juce_audio_utils/juce_audio_utils.h>
#include <array>
#include <functional>
#include <vector>
#include <cmath>
#ifdef LA_BASSE_ARTWORK
#include "BinaryData.h"
#endif
namespace {
const auto bg=juce::Colour(0xff101821), panel=juce::Colour(0xff1b242e), border=juce::Colour(0xff34404a);
const auto copper=juce::Colour(0xffc58d62), ink=juce::Colour(0xffeffcfd), muted=juce::Colour(0xff9aa8b4), ice=juce::Colour(0xff79c9e2);
juce::String u(const char* s){return juce::String::fromUTF8(s);}
using R=juce::Rectangle<float>;
class FoundationEditor final: public juce::AudioProcessorEditor {
public:
 explicit FoundationEditor(juce::AudioProcessor& p):AudioProcessorEditor(p) {
#ifdef LA_BASSE_ARTWORK
 artwork=juce::ImageFileFormat::loadFrom(BinaryData::StyleArtwork_png,BinaryData::StyleArtwork_pngSize);
#endif
 setResizable(true,true);setResizeLimits(1000,622,2400,1494);
 if(auto* c=getConstrainer())c->setFixedAspectRatio(1542.0/960.0);
 setSize(1542,960);
 }
 void paint(juce::Graphics& g) override {
  g.fillAll(bg);g.addTransform(juce::AffineTransform::scale(getWidth()/1542.0f,getHeight()/960.0f));
  hits.clear();dragZones.clear();
  header(g);
  if(tab==0) bass(g);else {box(g,{20,138,1500,550});label(g,u(tabs[tab]),{44,156,1400,45},28,ink,true);label(g,u("Écran en attente de reconstruction native selon la référence."),{44,210,1400,30},16,muted);}
  songTrack(g);transport(g);
 }
 void mouseDown(const juce::MouseEvent& e) override {
  auto p=point(e);activeDrag=-1;
  for(int i=int(dragZones.size())-1;i>=0;--i)if(dragZones[size_t(i)].r.contains(p)){activeDrag=dragZones[size_t(i)].index;dragStart=p.y;dragValue=values[size_t(activeDrag)];return;}
  for(auto it=hits.rbegin();it!=hits.rend();++it)if(it->r.contains(p)){auto fn=it->fn;fn();repaint();return;}
 }
 void mouseDrag(const juce::MouseEvent& e) override {
  if(activeDrag>=0){values[size_t(activeDrag)]=juce::jlimit(0.0f,1.0f,dragValue+(dragStart-point(e).y)/160.0f);repaint();}
 }
 void mouseUp(const juce::MouseEvent&) override{activeDrag=-1;}
private:
 struct Hit{R r;std::function<void()> fn;};struct Drag{R r;int index;};
 std::vector<Hit> hits;std::vector<Drag> dragZones;
 static constexpr std::array<const char*,9> tabs={"BASS","GROOVES","ÉDITEUR","DRUMS & KEYS","AUDIO TRACKER","MIXEUR","EFFETS","BIBLIOTHÈQUES","RÉGLAGES"};
 static constexpr std::array<const char*,22> arts={"Jeu aux doigts","Médiator","Slap","Pop","Palm mute","Notes fantômes","Notes mortes","Hammer-on","Pull-off","Legato","Slide montant","Slide descendant","Slide long","Slide court","Harmoniques","Vibrato","Bend","Sustain","Staccato","Notes étouffées","Relâchement","Bruit de frette"};
 std::array<float,12> values={0.75f,.68f,.82f,.62f,.14f,.21f,.70f,.25f,.30f,.50f,.20f,.62f};
 int tab=0,art=0,mode=0,note=45,stringIndex=1,fret=12,velocity=96,activeDrag=-1,bpm=108;
 bool collapsed=false,allArts=false,follow=true,loop=true,play=false,hostSync=false,favourite=false;
 float dragStart=0,dragValue=0;
 juce::Image artwork;
 juce::Point<float> point(const juce::MouseEvent& e) const {return {e.position.x*1542.0f/getWidth(),e.position.y*960.0f/getHeight()};}
 void hit(R r,std::function<void()> fn){hits.push_back({r,std::move(fn)});}
 static void label(juce::Graphics& g,const juce::String& s,R r,float size=13,juce::Colour c=ink,bool bold=false,juce::Justification align=juce::Justification::centredLeft){
  g.setColour(c);g.setFont(juce::Font(juce::FontOptions(size,bold?juce::Font::bold:juce::Font::plain)));g.drawFittedText(s,r.toNearestInt(),align,1);
 }
 static void box(juce::Graphics& g,R r,juce::Colour fill=panel,juce::Colour edge=border,float radius=5){
  g.setColour(fill);g.fillRoundedRectangle(r,radius);g.setColour(edge);g.drawRoundedRectangle(r,radius,1);
 }
 void button(juce::Graphics& g,R r,const juce::String& s,bool active,std::function<void()> fn){
  box(g,r,active?copper.withAlpha(.16f).overlaidWith(panel.withAlpha(.25f)):panel,active?copper.darker(.35f):border,4);
  label(g,s,r.reduced(5,1),12,active?copper.brighter(.22f):ink,true,juce::Justification::centred);
  if(fn)hit(r,std::move(fn));
 }
 void field(juce::Graphics& g,R r,const juce::String& title,const juce::String& value){
  box(g,r);label(g,title,r.reduced(10,4).removeFromTop(15),10,muted,true);label(g,value,r.reduced(10,3).withTrimmedTop(16),15,ink,true);
 }
 void header(juce::Graphics& g){
  box(g,{0,0,1542,73},bg,border,0);box(g,{22,17,42,42},panel,copper,5);
  label(g,"LB",{22,17,42,42},18,copper,true,juce::Justification::centred);
  label(g,"LA BASSE",{76,10,172,40},30,ink,true);label(g,"LIBERTY MUSIC SOFTWARE",{78,47,175,15},10,muted,true);
  field(g,{259,17,133,43},"BANQUE","Factory Bank");field(g,{400,17,106,43},"INSTRUMENT","Style");
  field(g,{545,17,176,43},u("PRÉRÉGLAGE"),"Classic Fingerstyle");
  button(g,{513,17,31,43},"<",false,{});button(g,{722,17,31,43},">",false,{});
  button(g,{760,22,32,32},favourite?u("★"):u("☆"),favourite,[this]{favourite=!favourite;});
  button(g,{800,22,32,32},u("▦"),false,{});label(g,u("APERÇU UI"),{860,25,126,25},12,muted,true);
  button(g,{1006,22,33,32},u("↶"),false,{});button(g,{1044,22,33,32},u("↷"),false,{});
  button(g,{1093,22,33,32},"MIDI",false,{});button(g,{1132,22,33,32},u("⚙"),tab==8,[this]{tab=8;});
  button(g,{1170,22,33,32},"?",false,{});
  label(g,"MASTER",{1260,18,70,15},10,muted,true);
  for(int i=0;i<18;++i){g.setColour(border);g.fillRect(1260.0f+i*5.7f,39.0f,4.0f,5.0f);g.fillRect(1260.0f+i*5.7f,46.0f,4.0f,5.0f);}
  label(g,"CPU —",{1380,19,45,38},11,muted);button(g,{1425,22,54,32},"100%",false,{});button(g,{1487,22,32,32},u("□"),false,{});
  box(g,{0,74,1542,50},bg,border,0);const std::array<float,9> widths={92,119,112,154,163,108,102,161,125};
  float x=22;for(size_t i=0;i<tabs.size();++i){button(g,{x,75,widths[i],48},u(tabs[i]),int(i)==tab,[this,i]{tab=int(i);});x+=widths[i];}
  label(g,u("APERÇU GRAPHIQUE"),{1374,86,145,25},11,copper,true,juce::Justification::centred);
 }
 void chooseNote(int n){
  note=n;if(n<28||n>67)return;
  static constexpr std::array<int,4> open={28,33,38,43};
  int best=-1;for(int s=0;s<4;++s)if(n>=open[size_t(s)]&&n-open[size_t(s)]<=24)best=s;
  if(best>=0){stringIndex=best;fret=n-open[size_t(best)];}
 }
 juce::String noteName(int n) const {
  static constexpr std::array<const char*,12> names={"Do","Do#","Ré","Ré#","Mi","Fa","Fa#","Sol","Sol#","La","La#","Si"};
  return u(names[size_t(n%12)])+juce::String(n/12-1);
 }
 void bass(juce::Graphics& g){
  const float bottom=collapsed?828.0f:688.0f;
  const float keyboardY=bottom-101;
  R stage(20,138,1144,keyboardY-150);box(g,stage,juce::Colour(0xff211e1d),border);
  label(g,"FACTORY BANK / NO. 01",{49,155,400,21},13,copper,true);
  g.setColour(ink);g.setFont(juce::Font(juce::FontOptions("Georgia",76,juce::Font::italic)));g.drawFittedText("Style.",juce::Rectangle<int>(46,174,330,82),juce::Justification::centredLeft,1);
  label(g,u("BASSE ÉLECTRIQUE VINTAGE   |   4 cordes   ·   Finition tabac   ·   34 pouces"),{50,258,750,22},12,ink,true);
  button(g,{1030,155,115,31},u("Suivi du manche"),follow,[this]{follow=!follow;});
  R artBounds(73,281,1038,stage.getBottom()-328);
  if(artwork.isValid()){
   g.drawImage(artwork,artBounds,juce::RectanglePlacement::centred);
   if(follow&&note>=28&&note<=67){
    auto fitted=juce::RectanglePlacement(juce::RectanglePlacement::centred).appliedTo(artwork.getBounds().toFloat(),artBounds);
    const float t=float(1-std::pow(2.0,-fret/12.0));const float px=fitted.getX()+fitted.getWidth()*(.16f+.79f*t);
    const float py=fitted.getY()+fitted.getHeight()*(.30f+.27f*t+.035f*float(3-stringIndex));
    g.setColour(ice);g.fillEllipse(px-5,py-5,10,10);g.setColour(ink);g.drawEllipse(px-5,py-5,10,10,1);
    box(g,{px-20,py+10,40,19},bg,ice,3);label(g,noteName(note),{px-20,py+10,40,19},11,ice,true,juce::Justification::centred);
   }
  }else{
   box(g,artBounds,bg,border);
   label(g,u("Visuel Style original à intégrer"),artBounds.withHeight(40).withY(artBounds.getCentreY()-28),20,copper,true,juce::Justification::centred);
   label(g,"Assets/StyleArtwork.png",artBounds.withHeight(26).withY(artBounds.getCentreY()+12),13,muted,false,juce::Justification::centred);
  }
  float yy=stage.getBottom()-42;
  label(g,"CORDES",{42,yy,49,31},11,muted,true);
  static constexpr std::array<const char*,4> strings={"Mi","La","Ré","Sol"};
  for(int i=0;i<4;++i)button(g,{91.0f+31*i,yy,30,31},u(strings[size_t(i)]),stringIndex==i,[this,i]{stringIndex=i;static constexpr int opens[]={28,33,38,43};fret=juce::jlimit(0,24,note-opens[i]);note=opens[i]+fret;});
  button(g,{225,yy,87,31},"CASE "+juce::String(fret),false,[this]{fret=(fret+1)%25;static constexpr int opens[]={28,33,38,43};note=opens[stringIndex]+fret;});
  button(g,{317,yy,112,31},u("VÉLOCITÉ ")+juce::String(velocity),false,[this]{velocity=velocity>=127?1:juce::jmin(127,velocity+8);});
  keyboard(g,keyboardY);
  side(g,bottom);
 }
 void keyboard(juce::Graphics& g,float y){
  box(g,{20,y,1144,101});label(g,"CLAVIER",{34,y+5,75,24},12,copper,true);
  label(g,u("■ Articulations   "),{118,y+5,145,24},11,copper);label(g,u("■ Plage jouable"),{267,y+5,150,24},11,ice);
  label(g,noteName(note)+"  MIDI "+juce::String(note),{995,y+5,152,24},12,ice,true,juce::Justification::centredRight);
  R k(34,y+34,1116,56);std::vector<int> white;
  auto black=[](int n){int p=n%12;return p==1||p==3||p==6||p==8||p==10;};
  for(int n=12;n<=72;++n)if(!black(n))white.push_back(n);
  const float w=k.getWidth()/float(white.size());
  for(size_t i=0;i<white.size();++i){int n=white[i];R r(k.getX()+w*float(i),k.getY(),w-1,k.getHeight());box(g,r,n==note?ice:n<28?copper.brighter(.27f):n<=67?juce::Colour(0xffd4dedf):juce::Colour(0xff717b80),border,2);if(n%12==0)label(g,noteName(n),r.withTrimmedTop(40),9,bg,false,juce::Justification::centred);hit(r,[this,n]{if(n<28){art=(n-12)%int(arts.size());}chooseNote(n);});}
  for(size_t i=0;i+1<white.size();++i){int n=white[i]+1;if(!black(n))continue;R r(k.getX()+w*(float(i)+.69f),k.getY(),w*.61f,34);box(g,r,n==note?ice:juce::Colour(0xff24272a),border,2);hit(r,[this,n]{if(n<28)art=(n-12)%int(arts.size());chooseNote(n);});}
 }
 void knob(juce::Graphics& g,float x,float y,int idx,const juce::String& name,const juce::String& suffix="%"){
  R r(x-24,y-24,48,48);g.setGradientFill(juce::ColourGradient(juce::Colour(0xff48515a),x-18,y-20,bg,x+20,y+20,false));g.fillEllipse(r);g.setColour(border);g.drawEllipse(r,1.5f);
  juce::Path arc;arc.addCentredArc(x,y,25,25,0,3.8f,3.8f+4.9f*values[size_t(idx)],true);g.setColour(copper);g.strokePath(arc,juce::PathStrokeType(2));
  float a=3.8f+4.9f*values[size_t(idx)];g.drawLine(x+12*std::sin(a),y-12*std::cos(a),x+20*std::sin(a),y-20*std::cos(a),2);
  label(g,name,{x-53,y+30,106,18},12,ink,false,juce::Justification::centred);
  label(g,juce::String(juce::roundToInt(values[size_t(idx)]*100))+suffix,{x-53,y+47,106,17},11,copper,true,juce::Justification::centred);
  dragZones.push_back({r,idx});
 }
 void side(juce::Graphics& g,float bottom){
  box(g,{1176,138,344,bottom-138});label(g,"ARTICULATIONS",{1190,145,275,32},13,copper,true);
  box(g,{1189,188,306,61},copper.withAlpha(.1f).overlaidWith(panel.withAlpha(.2f)),copper);
  label(g,"ARTICULATION ACTIVE",{1202,193,270,18},10,copper,true);label(g,u(arts[size_t(art)]),{1202,211,228,27},17,ink,true);
  label(g,"A"+juce::String(art+1),{1440,208,42,28},13,copper,true,juce::Justification::centred);
  for(int i=0;i<6;++i)button(g,{1189.0f+(i%3)*103,255.0f+(i/3)*36,100,32},u(arts[size_t(i)]),art==i,[this,i]{art=i;});
  button(g,{1189,330,306,30},u("Toutes les articulations (22)"),allArts,[this]{allArts=!allArts;});
  button(g,{1189,367,151,33},u("SONORITÉ"),mode==0,[this]{mode=0;});button(g,{1343,367,152,33},"PERFORMANCE",mode==1,[this]{mode=1;});
  static constexpr std::array<const char*,6> sound={"Volume","Tonalité","Micro manche","Micro chevalet","Attaque","Relâchement"};
  static constexpr std::array<const char*,6> perf={"Dynamique","Humanisation","Bruit cordes","Bruit frettes","Position","Round robin"};
  for(int i=0;i<6;++i)knob(g,1240.0f+(i%3)*106,435.0f+(i/3)*88,mode*6+i,u((mode?perf:sound)[size_t(i)]));
  box(g,{1189,596,306,69});label(g,"BALANCE DES MICROS",{1201,600,280,18},11,copper,true);
  g.setColour(bg);g.fillRoundedRectangle({1203,625,278,8},4);g.setColour(copper);g.fillRoundedRectangle({1203,625,278*values[11],8},4);
  g.setColour(ink);g.fillEllipse(1197+278*values[11],621,16,16);
  hit({1203,618,278,20},[this]{values[11]=values[11]>=.95f?0:values[11]+.1f;});
  label(g,"MANCHE",{1202,640,110,18},10,muted);label(g,"CHEVALET",{1370,640,112,18},10,muted,false,juce::Justification::centredRight);
  if(allArts){
   box(g,{1185,185,326,484},bg,copper);
   label(g,"ARTICULATIONS",{1196,190,258,28},13,copper,true);button(g,{1470,190,30,27},"X",false,[this]{allArts=false;});
   for(int i=0;i<22;++i)button(g,{1196.0f+(i%2)*151,224.0f+(i/2)*39,148,34},u(arts[size_t(i)]),art==i,[this,i]{art=i;allArts=false;});
  }
 }
 void songTrack(juce::Graphics& g){
  float top=collapsed?839.0f:700.0f;
  box(g,{20,top,1500,876-top});label(g,"SONG TRACK",{35,top+3,120,31},13,copper,true);
  label(g,"Late Night Session",{166,top+3,230,31},13,ink);
  button(g,{942,top+3,78,32},"+ Groove",false,{});button(g,{1026,top+3,83,32},"+ Section",false,{});button(g,{1115,top+3,84,32},"+ Accord",false,{});
  button(g,{1480,top+3,30,32},collapsed?"+":u("−"),false,[this]{collapsed=!collapsed;});
  if(collapsed)return;
  const float start=159,step=84.7f,gy=top+39;
  label(g,"MESURE",{30,gy,110,19},10,muted,true);
  for(int i=0;i<16;++i){float x=start+step*i;g.setColour(border);g.drawVerticalLine(int(x),gy,870);label(g,juce::String(i+1),{x+5,gy,step-10,19},11,muted);}
  label(g,"Sections",{30,gy+20,110,29},11,ink);label(g,"Accords",{30,gy+49,110,18},11,ink);label(g,"Style - Basse",{30,gy+68,110,60},12,copper,true);
  const std::array<const char*,3> sections={"Intro","Couplet","Refrain"},clips={"Late Night","Pocket Motif","Open Lines"};
  for(int i=0;i<3;++i){float x=start+step*4*i;auto col=i==1?ice:copper;box(g,{x,gy+21,step*4-2,30},col.withAlpha(.12f).overlaidWith(bg),col.withAlpha(.45f),2);label(g,u(sections[size_t(i)]),{x+8,gy+22,step*4-16,28},12,col,true);box(g,{x,gy+70,step*4-2,61},bg,col.withAlpha(.5f),2);label(g,u(clips[size_t(i)]),{x+9,gy+74,step*4-18,24},13,col,true);for(int j=0;j<14;++j){g.setColour(col.withAlpha(.7f));g.fillRect(x+10+float(j)*22,gy+108+float((j*7)%4)*3,15.0f,2.0f);}}
  const std::array<const char*,12> chords={"Am7","Am7","Dm7","E7","Am7","Cmaj7","Dm7","G7","Fmaj7","G","Am7","Am7"};
  for(int i=0;i<12;++i)label(g,u(chords[size_t(i)]),{start+step*i+4,gy+50,step-8,17},11,muted);
  label(g,u("+ Glisser un groove"),{start+step*12,gy+70,step*4-4,61},12,muted,false,juce::Justification::centred);
 }
 void transport(juce::Graphics& g){
  box(g,{20,885,1500,52});button(g,{32,895,95,32},"HOST SYNC",hostSync,[this]{hostSync=!hostSync;});
  field(g,{135,889,77,43},"TEMPO",juce::String(bpm)+" BPM");hit({135,889,77,43},[this]{bpm=bpm>=180?60:bpm+1;});
  field(g,{218,889,65,43},"MESURE","4/4");field(g,{584,889,110,43},"POSITION","001.1.01");
  button(g,{709,894,33,34},"|<",false,[this]{play=false;});button(g,{748,894,33,34},u("■"),false,[this]{play=false;});
  button(g,{787,894,40,34},u("▶"),play,[this]{play=!play;});button(g,{885,894,34,34},u("↔"),loop,[this]{loop=!loop;});
  label(g,"SORTIE MASTER", {1250,895,125,32},11,muted,true);label(g,"— dB",{1378,895,61,32},12,muted,true);
  label(g,u("Interface uniquement · aucun son ni MIDI émis"),{20,939,850,19},11,muted);
  label(g,"FACTORY BANK / STYLE  /  v0.1.2",{1120,939,400,19},11,muted,true,juce::Justification::centredRight);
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
