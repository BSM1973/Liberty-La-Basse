#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "AudioTrackerTimeline.h"

// Experimental, reusable JUCE component. Owns an offline timeline copy.
// Not wired to the commercial plugin or host automation.
namespace at_piano {
class PianoRoll final : public juce::Component {
 using Tick=at_timeline::Tick;
 using Timeline=at_timeline::Timeline;
 using Notes=at_timeline::Notes;
 using Point=juce::Point<float>;
 using Edge=Timeline::Edge;

 Timeline model;
 std::vector<int> selected;
 Notes preview;
 bool previewValid=false, originalView=false;
 juce::TextButton all{"Tout"}, none, original{"Original"}, apply{"Quantifier"},
  undo{"Annuler"}, redo, restore{"Restaurer"}, split{"Scinder en 2"}, join{"Joindre"},
  removeNotes{"Supprimer"}, pitchDown{"-"}, pitchUp{"+"}, velocityDown{"-"}, velocityUp{"+"};
 juce::ComboBox division,articulation;
 juce::Slider strength,tempo;
 juce::Label status,pitchLabel,velocityLabel;
 juce::Rectangle<int> plot;
 int low=28,high=64;
 // Indices match the native editor's manual articulations. -1 = no override.
 static constexpr const char* articulations[]={
  "Jeu aux doigts","Médiator","Slap","Pop","Palm mute","Notes fantômes","Notes mortes",
  "Hammer-on","Pull-off","Legato","Slide montant","Slide descendant","Slide long","Slide court",
  "Harmoniques","Vibrato","Bend","Sustain","Staccato","Notes étouffées","Relâchement","Bruit de frette"
 };
 struct Gesture {
  int index=-1;
  Point anchor;
  Edge edge=Edge::move;
  bool active=false,valid=false,selectOnClick=false;
  Notes notes;
 } drag;
 static juce::String u(const char* x){return juce::String::fromUTF8(x);}
 bool isSelected(int index)const{return std::binary_search(selected.begin(),selected.end(),index);}
 bool canJoin()const{
  return selected.size()==2&&selected[1]==selected[0]+1&&model.canJoinSplit(selected[0]);
 }
 bool canSplit()const{
  if(selected.size()!=1||model.current().size()>=Timeline::capacity)return false;
  const auto& n=model.current()[std::size_t(selected[0])];
  return n.end-n.start>=2;
 }
 void refresh(){
  drag={};
  preview.clear();
  const bool edit=!originalView;
  const bool chosen=edit&&!selected.empty();
  previewValid=chosen&&model.previewQuantize(selected,int(tempo.getValue()),division.getSelectedId(),
                                            int(strength.getValue()),preview);
  apply.setEnabled(previewValid&&preview!=model.current());
  all.setEnabled(edit&&selected.size()<model.current().size());
  none.setEnabled(chosen);
  restore.setEnabled(edit&&model.current()!=model.source());
  undo.setEnabled(edit&&model.canUndo());redo.setEnabled(edit&&model.canRedo());
  division.setEnabled(edit);strength.setEnabled(edit);tempo.setEnabled(edit);
  original.setToggleState(originalView,juce::dontSendNotification);
  original.setButtonText(originalView?u("Modifié"):"Original");
  split.setEnabled(chosen&&canSplit());join.setEnabled(chosen&&canJoin());
  removeNotes.setEnabled(chosen);articulation.setEnabled(chosen);
  bool lower=chosen,higher=chosen,softer=chosen,louder=chosen;
  int art=chosen?model.current()[std::size_t(selected.front())].manualArt:-2;
  for(int index:selected){
   const auto& n=model.current()[std::size_t(index)];
   lower&=n.pitch>0;higher&=n.pitch<127;softer&=n.velocity>1;louder&=n.velocity<127;
   if(art!=n.manualArt)art=-2;
  }
  pitchDown.setEnabled(lower);pitchUp.setEnabled(higher);
  velocityDown.setEnabled(softer);velocityUp.setEnabled(louder);
  articulation.setTextWhenNothingSelected(chosen?"Jeux multiples":"Articulation");
  articulation.setSelectedId(art+2,juce::dontSendNotification);
  juce::String text;
  if(originalView)text=u("Original en lecture seule");
  else if(!chosen)text=u("Glissez une note pour la déplacer ou un bord pour ajuster sa durée. Maj + clic pour en sélectionner plusieurs.");
  else{
   if(selected.size()==1){
    const auto& n=model.current()[std::size_t(selected[0])];
    text=pitchName(n.pitch)+u("   ·   Vélocité ")+juce::String(n.velocity)+u("   ·   ")+
         juce::String(1000.0*(n.end-n.start)/(model.rate()*256.0),1)+" ms";
   }else text=juce::String(int(selected.size()))+u(" notes sélectionnées");
   if(!previewValid)text+=u("   |   Quantification impossible (chevauchement ou limite)");
   else if(apply.isEnabled())text+=u("   |   Contour turquoise = aperçu de la quantification");
  }
  status.setText(text,juce::dontSendNotification);
  repaint();
 }
 void clearAfterEdit(){selected.clear();refresh();}
 void updateRange(){
  // Fit the phrase, including its original pitches for A/B comparison.
  int bottom=127,top=0;
  auto include=[&](const Notes& notes){
   for(const auto& n:notes){bottom=std::min(bottom,n.pitch);top=std::max(top,n.pitch);}
  };
  include(model.source());include(model.current());
  if(bottom>top){low=28;high=64;return;}
  const int span=std::clamp(top-bottom+7,21,128);
  low=std::clamp((bottom+top+1-span)/2,0,128-span);
  high=low+span-1;
 }
 float x(Tick t)const{
  return float(plot.getX()+double(t)*plot.getWidth()/std::max<Tick>(1,model.length()));
 }
 float rowHeight()const{return float(plot.getHeight())/float(high-low+1);}
 juce::Rectangle<float> noteRect(const at_timeline::Note& n)const{
  const float h=rowHeight(),left=x(n.start),right=x(n.end);
  return {left,float(plot.getY())+(high-n.pitch)*h+0.5f,std::max(1.0f,right-left),std::max(1.0f,h-1.0f)};
 }
 int hitTestNote(Point p)const{
  if(originalView||!plot.toFloat().contains(p))return -1;
  for(std::size_t i=0;i<model.current().size();++i)
   if(noteRect(model.current()[i]).contains(p))return int(i);
  return -1;
 }
 Edge edgeAt(int hit,Point p)const{
  const auto r=noteBounds(hit);
  const float handle=std::min(6.0f,r.getWidth()/4);
  return p.x-r.getX()<handle?Edge::start:r.getRight()-p.x<handle?Edge::end:Edge::move;
 }
public:
 static juce::String pitchName(int pitch){
  static constexpr const char* names[]={"Do","Do#","Ré","Ré#","Mi","Fa","Fa#","Sol","Sol#","La","La#","Si"};
  return pitch<0||pitch>127?juce::String{}:u(names[pitch%12])+juce::String(pitch/12-1);
 }
 PianoRoll(){
  setWantsKeyboardFocus(true);
  for(auto* button:{&all,&none,&original,&apply,&undo,&redo,&restore,&split,&join,&removeNotes,
                    &pitchDown,&pitchUp,&velocityDown,&velocityUp}){
   addAndMakeVisible(*button);
   button->setColour(juce::TextButton::buttonColourId,juce::Colour(0xff263846));
   button->setColour(juce::TextButton::buttonOnColourId,juce::Colour(0xff166f70));
  }
  apply.setColour(juce::TextButton::buttonColourId,juce::Colour(0xff146760));
  none.setButtonText(u("Désélectionner"));redo.setButtonText(u("Rétablir"));
  restore.setTooltip(u("Restaurer toutes les notes d’origine"));
  join.setTooltip(u("Réunir deux fragments contigus et identiques de la même note"));
  for(auto* label:{&status,&pitchLabel,&velocityLabel}){
   addAndMakeVisible(*label);
   label->setColour(juce::Label::textColourId,juce::Colour(0xffc7dae7));
  }
  pitchLabel.setText("Hauteur",juce::dontSendNotification);
  velocityLabel.setText(u("Vélocité"),juce::dontSendNotification);
  pitchDown.setTitle("Baisser d'un demi-ton");pitchUp.setTitle("Monter d'un demi-ton");
  velocityDown.setTitle(u("Réduire la vélocité"));velocityUp.setTitle(u("Augmenter la vélocité"));
  addAndMakeVisible(articulation);addAndMakeVisible(division);
  addAndMakeVisible(strength);addAndMakeVisible(tempo);
  articulation.addItem("Sans correction de jeu",1);
  int id=2;
  for(auto* name:articulations)articulation.addItem(u(name),id++);
  for(int n:{4,8,16,32})division.addItem("1/"+juce::String(n),n);
  division.setSelectedId(16,juce::dontSendNotification);
  division.setTitle("Grille de quantification");articulation.setTitle("Articulation");
  strength.setTitle(u("Intensité de quantification"));tempo.setTitle("Tempo");
  strength.setRange(0,100,1);strength.setValue(50,juce::dontSendNotification);
  strength.setSliderStyle(juce::Slider::LinearHorizontal);
  strength.setTextBoxStyle(juce::Slider::TextBoxRight,false,60,24);strength.setTextValueSuffix(" %");
  tempo.setRange(20,400,1);tempo.setValue(120,juce::dontSendNotification);
  tempo.setSliderStyle(juce::Slider::LinearHorizontal);
  tempo.setTextBoxStyle(juce::Slider::TextBoxRight,false,80,24);tempo.setTextValueSuffix(" BPM");
  all.onClick=[this]{selectAll();};none.onClick=[this]{selectNone();};
  original.onClick=[this]{showOriginal(!originalView);};
  apply.onClick=[this]{applyPreview();};undo.onClick=[this]{history(false);};redo.onClick=[this]{history(true);};
  restore.onClick=[this]{restoreOriginal();};
  split.onClick=[this]{splitSelected();};join.onClick=[this]{joinSelected();};
  removeNotes.onClick=[this]{deleteSelected();};
  pitchDown.onClick=[this]{changeSelected(-1,0);};pitchUp.onClick=[this]{changeSelected(1,0);};
  velocityDown.onClick=[this]{changeSelected(0,-1);};velocityUp.onClick=[this]{changeSelected(0,1);};
  articulation.onChange=[this]{
   const int value=articulation.getSelectedId();
   if(value>0)changeSelected(0,0,value-2);
  };
  division.onChange=[this]{refresh();};strength.onValueChange=[this]{refresh();};tempo.onValueChange=[this]{refresh();};
  refresh();
 }
 bool load(Tick duration,int rate,const Notes& notes){
  Timeline next;
  if(!next.reset(duration,notes,rate))return false;
  model=std::move(next);originalView=false;updateRange();clearAfterEdit();return true;
 }
 const Timeline& timeline()const{return model;}
 const Notes& previewNotes()const{return preview;}
 bool canPreview()const{return previewValid;}
 const std::vector<int>& selection()const{return selected;}
 void selectAll(){if(!originalView){selected=model.selectRange(0,model.length());refresh();}}
 void selectNone(){if(!originalView)clearAfterEdit();}
 void showOriginal(bool enabled){originalView=enabled;clearAfterEdit();}
 bool isOriginal()const{return originalView;}
 void setQuantization(int bpm,int grid,int amount){
  if(originalView)return;
  tempo.setValue(bpm,juce::dontSendNotification);
  division.setSelectedId(grid,juce::dontSendNotification);
  strength.setValue(amount,juce::dontSendNotification);refresh();
 }
 bool applyPreview(){
  if(originalView||!previewValid||!model.apply(preview))return false;
  clearAfterEdit();return true;
 }
 bool history(bool forward){
  if(originalView||!model.step(forward))return false;
  updateRange();clearAfterEdit();return true;
 }
 bool restoreOriginal(){
  if(originalView||!model.restoreOriginalNotes())return false;
  updateRange();clearAfterEdit();return true;
 }
 bool changeSelected(int pitchDelta,int velocityDelta,int manualArt=-2){
  if(originalView||!model.editGroup(selected,0,pitchDelta,velocityDelta,manualArt))return false;
  updateRange();refresh();return true;
 }
 bool deleteSelected(){
  if(originalView||!model.eraseGroup(selected))return false;
  updateRange();clearAfterEdit();return true;
 }
 bool splitSelected(){
  if(originalView||!canSplit())return false;
  const int index=selected[0];
  const auto& n=model.current()[std::size_t(index)];
  if(!model.split(index,n.start+(n.end-n.start)/2))return false;
  selected={index,index+1};refresh();return true;
 }
 bool joinSelected(){
  if(originalView||!canJoin()||!model.joinSplit(selected[0]))return false;
  selected.resize(1);refresh();return true;
 }
 bool selectAt(Point p,bool additive){
  if(originalView||!plot.toFloat().contains(p))return false;
  const int hit=hitTestNote(p);
  if(!additive)selected.clear();
  if(hit>=0){
   auto it=std::lower_bound(selected.begin(),selected.end(),hit);
   if(it==selected.end()||*it!=hit)selected.insert(it,hit);else selected.erase(it);
  }
  refresh();return hit>=0;
 }
 juce::Rectangle<float> noteBounds(int index)const{
  return noteRect(model.current().at(std::size_t(index)));
 }
 Point noteCentre(int index)const{return noteBounds(index).getCentre();}

 // Build each preview from the unchanged edit. One release = at most one
 // history entry, regardless of how many mouseDrag events were delivered.
 bool beginEdit(Point p,bool additive){
  cancelEdit();
  const int hit=hitTestNote(p);
  if(hit<0){selectAt(p,additive);return false;}
  const bool collapse=!additive&&selected.size()>1&&isSelected(hit);
  if(additive||!isSelected(hit))selectAt(p,additive);
  if(!isSelected(hit))return false;
  drag.index=hit;drag.anchor=p;drag.edge=edgeAt(hit,p);
  drag.selectOnClick=collapse;
  return true;
 }
 bool previewEdit(Point p){
  if(originalView||drag.index<0||plot.isEmpty())return false;
  const auto dx=p.x-drag.anchor.x,dy=p.y-drag.anchor.y;
  // A click with a small amount of pointer jitter should not edit timing.
  drag.active=std::abs(dx)>=2.0f||std::abs(dy)>=2.0f;
  drag.valid=false;
  if(!drag.active){drag.notes.clear();repaint();return false;}
  drag.notes=model.current();
  const Tick delta=std::abs(dx)<2.0f?0:std::llround(double(dx)*model.length()/plot.getWidth());
  if(drag.edge==Edge::move){
   const int transpose=juce::roundToInt(-dy/rowHeight());
   for(int index:selected){
    auto& n=drag.notes[std::size_t(index)];
    n.start+=delta;n.end+=delta;n.pitch+=transpose;
   }
  }else{
   auto& n=drag.notes[std::size_t(drag.index)];
   if(drag.edge==Edge::start)n.start+=delta;else n.end+=delta;
  }
  drag.valid=model.provenance(drag.notes);
  status.setText(!drag.valid?u("Modification refusée (chevauchement ou limite)"):
     pitchName(drag.notes[std::size_t(drag.index)].pitch)+u("   ·   ")+
     juce::String(delta*1000.0/(256.0*model.rate()),1)+u(" ms   |   Relâchez pour valider, Échap pour annuler"),
     juce::dontSendNotification);
  repaint();return drag.valid;
 }
 bool finishEdit(Point p){
  if(drag.index<0)return false;
  const bool valid=previewEdit(p);
  if(!drag.active&&drag.selectOnClick)selected={drag.index};
  const bool rejected=drag.active&&!valid;
  const bool changed=valid&&model.apply(std::move(drag.notes));
  if(changed)updateRange();
  refresh();
  if(rejected)status.setText(u("Modification refusée (chevauchement ou limite)"),juce::dontSendNotification);
  return changed;
 }
 void cancelEdit(){if(drag.index>=0)refresh();}
 void mouseDown(const juce::MouseEvent& e)override{
  if(e.mods.isLeftButtonDown())beginEdit(e.position,e.mods.isShiftDown());
 }
 void mouseDrag(const juce::MouseEvent& e)override{previewEdit(e.position);}
 void mouseUp(const juce::MouseEvent& e)override{finishEdit(e.position);}
 void mouseMove(const juce::MouseEvent& e)override{
  const int hit=hitTestNote(e.position);
  setMouseCursor(hit<0?juce::MouseCursor::NormalCursor:
    edgeAt(hit,e.position)==Edge::move?juce::MouseCursor::DraggingHandCursor:juce::MouseCursor::LeftRightResizeCursor);
 }
 void focusLost(FocusChangeType)override{cancelEdit();}
 bool keyPressed(const juce::KeyPress& key)override{
  if(originalView)return false;
  if(key==juce::KeyPress::escapeKey){cancelEdit();return true;}
  if(drag.index>=0)return false;
  if(key.getModifiers().isCommandDown()){
   if(key.isKeyCode('Z'))return history(key.getModifiers().isShiftDown());
   if(key.isKeyCode('Y'))return history(true);
   if(key.isKeyCode('A')){selectAll();return true;}
   return false;
  }
  if(key==juce::KeyPress::deleteKey||key==juce::KeyPress::backspaceKey)return deleteSelected();
  if(key==juce::KeyPress::upKey)return changeSelected(1,0);
  if(key==juce::KeyPress::downKey)return changeSelected(-1,0);
  return false;
 }
 void resized()override{
  cancelEdit();
  auto area=getLocalBounds().reduced(12,8);
  auto header=area.removeFromTop(34);
  restore.setBounds(header.removeFromRight(110).reduced(2,2));
  redo.setBounds(header.removeFromRight(92).reduced(2,2));
  undo.setBounds(header.removeFromRight(92).reduced(2,2));
  original.setBounds(header.removeFromRight(104).reduced(2,2));
  auto tools=area.removeFromTop(34);
  auto pair=[&](juce::Label& label,juce::TextButton& minus,juce::TextButton& plus){
   plus.setBounds(tools.removeFromRight(32).reduced(2,2));
   minus.setBounds(tools.removeFromRight(32).reduced(2,2));
   label.setBounds(tools.removeFromRight(70));
  };
  pair(velocityLabel,velocityDown,velocityUp);
  pair(pitchLabel,pitchDown,pitchUp);
  const int extra=std::max(0,(tools.getWidth()-484)/5);
  all.setBounds(tools.removeFromLeft(60+extra).reduced(2,2));
  none.setBounds(tools.removeFromLeft(126+extra).reduced(2,2));
  split.setBounds(tools.removeFromLeft(106+extra).reduced(2,2));
  join.setBounds(tools.removeFromLeft(82+extra).reduced(2,2));
  removeNotes.setBounds(tools.reduced(2,2));
  auto settings=area.removeFromTop(34);
  articulation.setBounds(settings.removeFromLeft(190).reduced(2,3));
  division.setBounds(settings.removeFromLeft(80).reduced(2,3));
  apply.setBounds(settings.removeFromRight(108).reduced(2,2));
  tempo.setBounds(settings.removeFromLeft(settings.getWidth()/2+8).reduced(4,3));
  strength.setBounds(settings.reduced(4,3));
  status.setBounds(area.removeFromBottom(28));
  area.removeFromTop(22);area.removeFromLeft(48);plot=area;
 }
 void paint(juce::Graphics& g)override{
  g.fillAll(juce::Colour(0xff101821));
  g.setColour(juce::Colour(0xffeffcfd));g.setFont(juce::FontOptions(18.0f));
  g.drawText("AUDIO TRACKER  /  PIANO ROLL HD",14,8,getWidth()-430,34,juce::Justification::centredLeft);
  if(plot.isEmpty()||model.length()<=0)return;
  g.setFont(juce::FontOptions(12.0f));
  int lastLabel=-100;
  for(int pitch=high;pitch>=low;--pitch){
   const float y=plot.getY()+(high-pitch)*rowHeight();
   const int pc=pitch%12;const bool black=pc==1||pc==3||pc==6||pc==8||pc==10;
   g.setColour(juce::Colour(black?0xff152431:0xff1d2c3a));
   g.fillRect(float(plot.getX()),y,float(plot.getWidth()),rowHeight());
   g.setColour(juce::Colour(pc==11?0xff577186:0xff314458));
   g.drawHorizontalLine(int(y),float(plot.getX()),float(plot.getRight()));
   const int centre=juce::roundToInt(y+rowHeight()/2);
   if((pc==0||pitch==low||pitch==high)&&centre-lastLabel>=14){
    lastLabel=centre;
    g.setColour(juce::Colour(0xffcad9e4));
    g.drawText(pitchName(pitch),10,centre-7,44,14,juce::Justification::centredRight);
   }
  }
  const int grid=division.getSelectedId();
  if(grid>0){
   const int perBeat=grid/4;
   const double step=double(model.rate())*256*240/(tempo.getValue()*grid);
   const double pixels=step*plot.getWidth()/model.length();
   int nextLabelX=plot.getX();
   for(int i=0;i*step<=model.length();++i){
    const int xx=juce::roundToInt(x(Tick(std::llround(i*step))));
    const bool bar=i%grid==0,beat=i%perBeat==0;
    if(!beat&&pixels<4.0)continue;
    g.setColour(juce::Colour(bar?0xff92aabf:beat?0xff617c94:0xff374c5f));
    g.drawVerticalLine(xx,float(plot.getY()),float(plot.getBottom()));
    if(beat&&(bar||pixels*perBeat>46)&&xx>=nextLabelX&&xx+36<=plot.getRight()){
     nextLabelX=xx+38;
     g.setColour(juce::Colour(bar?0xffe6eef7:0xffa4bbcd));
     const auto label=juce::String(1+i/grid)+"."+juce::String(1+(i/perBeat)%4);
     g.drawText(label,xx,plot.getY()-20,36,17,juce::Justification::centredLeft);
    }
   }
  }
  juce::Graphics::ScopedSaveState clipping(g);g.reduceClipRegion(plot);
  const auto& notes=originalView?model.source():model.current();
  for(std::size_t i=0;i<notes.size();++i){
   const bool chosen=!originalView&&isSelected(int(i));
   const auto r=noteRect(notes[i]);
   g.setColour(juce::Colour(chosen?0xfff0b968:0xff7196b6));g.fillRoundedRectangle(r,2.0f);
   if(chosen&&r.getWidth()>18&&r.getHeight()>5){
    g.setColour(juce::Colour(0xff8d5927));
    for(float side:{r.getX()+3.0f,r.getRight()-4.0f})
     g.fillRect(side,r.getY()+2,1.0f,r.getHeight()-4);
   }
  }
  // Draw all outlines above the notes, including overlaps while dragging.
  if(!originalView&&(drag.active||previewValid)){
   const auto& candidate=drag.active?drag.notes:preview;
   g.setColour(juce::Colour(drag.active&&!drag.valid?0xffff6474:0xff32dec2));
   for(int index:selected){
    const auto i=std::size_t(index);
    if(candidate[i]!=notes[i])g.drawRoundedRectangle(noteRect(candidate[i]),2.0f,1.5f);
   }
  }
 }
};
}
