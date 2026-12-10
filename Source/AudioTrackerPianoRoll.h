#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "AudioTrackerTimeline.h"

// Experimental, reusable JUCE component. Owns an offline timeline copy.
// Not wired to the commercial plugin or host automation.
namespace at_piano {
class PianoRoll final : public juce::Component {
 at_timeline::Timeline model;
 std::vector<int> selected;
 at_timeline::Notes preview;
 bool previewValid=false, originalView=false;
 juce::TextButton all{"Tout"}, none{"Effacer sélection"}, original{"Original / Modifié"},
  apply{"Appliquer"}, undo{"Annuler"}, redo{"Rétablir"}, restore{"Restaurer original"};
 juce::ComboBox division;
 juce::Slider strength,tempo;
 juce::Label status;
 juce::Rectangle<int> plot;
 int low=28,high=64;
 using Tick=at_timeline::Tick;
 static juce::String u(const char* x){return juce::String::fromUTF8(x);}
 void refresh(){
  preview.clear();
  previewValid=!originalView&&model.previewQuantize(selected,int(tempo.getValue()),division.getSelectedId(),
                                                    int(strength.getValue()),preview);
  apply.setEnabled(previewValid&&preview!=model.current());
  all.setEnabled(!originalView);none.setEnabled(!originalView);
  restore.setEnabled(!originalView&&model.current()!=model.source());
  undo.setEnabled(!originalView);redo.setEnabled(!originalView);
  division.setEnabled(!originalView);strength.setEnabled(!originalView);tempo.setEnabled(!originalView);
  original.setToggleState(originalView,juce::dontSendNotification);
  status.setText(originalView?u("ORIGINAL · lecture seule"):selected.empty()?u("Sélectionnez les notes"):
     previewValid?u("Prévisualisation · ")+juce::String(int(selected.size()))+u(" note(s)"):
     u("Correction impossible · chevauchement ou limite"),juce::dontSendNotification);
  repaint();
 }
 void clearAfterEdit(){selected.clear();refresh();}
 void updateRange(){
  low=28;high=64;
  for(const auto& n:model.source()){low=std::min(low,n.pitch);high=std::max(high,n.pitch);}
  for(const auto& n:model.current()){low=std::min(low,n.pitch);high=std::max(high,n.pitch);}
 }
 float x(Tick t)const{
  return float(plot.getX()+double(t)*plot.getWidth()/std::max<Tick>(1,model.length()));
 }
 float rowHeight()const{return float(plot.getHeight())/float(high-low+1);}
 juce::Rectangle<float> noteRect(const at_timeline::Note& n)const{
  const float h=rowHeight(),left=x(n.start),right=x(n.end);
  return {left,float(plot.getY())+(high-n.pitch)*h+0.5f,std::max(1.0f,right-left),std::max(1.0f,h-1.0f)};
 }
public:
 PianoRoll(){
  for(auto* button:{&all,&none,&original,&apply,&undo,&redo,&restore})addAndMakeVisible(*button);
  none.setButtonText(u("Désélectionner"));original.setButtonText(u("Original / Modifié"));
  redo.setButtonText(u("Rétablir"));
  addAndMakeVisible(division);addAndMakeVisible(strength);addAndMakeVisible(tempo);addAndMakeVisible(status);
  for(int n:{4,8,16,32})division.addItem("1/"+juce::String(n),n);
  division.setSelectedId(16,juce::dontSendNotification);
  strength.setRange(0,100,1);strength.setValue(50,juce::dontSendNotification);
  strength.setSliderStyle(juce::Slider::LinearHorizontal);
  strength.setTextBoxStyle(juce::Slider::TextBoxRight,false,60,24);strength.setTextValueSuffix(" %");
  tempo.setRange(20,400,1);tempo.setValue(120,juce::dontSendNotification);
  tempo.setSliderStyle(juce::Slider::LinearHorizontal);
  tempo.setTextBoxStyle(juce::Slider::TextBoxRight,false,80,24);tempo.setTextValueSuffix(" BPM");
  status.setColour(juce::Label::textColourId,juce::Colour(0xffc7dae7));
  all.onClick=[this]{selectAll();};none.onClick=[this]{selectNone();};
  original.onClick=[this]{showOriginal(!originalView);};
  apply.onClick=[this]{applyPreview();};undo.onClick=[this]{history(false);};redo.onClick=[this]{history(true);};
  restore.onClick=[this]{restoreOriginal();};
  division.onChange=[this]{refresh();};strength.onValueChange=[this]{refresh();};tempo.onValueChange=[this]{refresh();};
  refresh();
 }
 bool load(Tick duration,int rate,const at_timeline::Notes& notes){
  at_timeline::Timeline next;
  if(!next.reset(duration,notes,rate))return false;
  model=std::move(next);originalView=false;updateRange();clearAfterEdit();return true;
 }
 const at_timeline::Timeline& timeline()const{return model;}
 const at_timeline::Notes& previewNotes()const{return preview;}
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
 bool selectAt(juce::Point<float> p,bool additive){
  if(originalView||!plot.toFloat().contains(p))return false;
  int hit=-1;
  for(size_t i=0;i<model.current().size();++i)
   if(noteRect(model.current()[i]).contains(p)){hit=int(i);break;}
  if(!additive)selected.clear();
  if(hit>=0){
   auto it=std::find(selected.begin(),selected.end(),hit);
   if(it==selected.end())selected.push_back(hit);else selected.erase(it);
   std::sort(selected.begin(),selected.end());
  }
  refresh();return hit>=0;
 }
 juce::Point<float> noteCentre(int index)const{
  return noteRect(model.current().at(std::size_t(index))).getCentre();
 }
 void mouseDown(const juce::MouseEvent& e)override{selectAt(e.position,e.mods.isShiftDown());}
 void resized()override{
  auto area=getLocalBounds().reduced(12);
  area.removeFromTop(30);
  auto buttons=area.removeFromTop(34);
  int remaining=7;
  for(auto* button:{&all,&none,&original,&apply,&undo,&redo,&restore}){
   auto r=buttons.removeFromLeft(buttons.getWidth()/remaining--);
   button->setBounds(r.reduced(2,2));
  }
  auto settings=area.removeFromTop(34);
  division.setBounds(settings.removeFromLeft(100).reduced(2,3));
  tempo.setBounds(settings.removeFromLeft(settings.getWidth()/2).reduced(3,3));
  strength.setBounds(settings.reduced(3,3));
  status.setBounds(area.removeFromBottom(28));
  area.removeFromTop(8);area.removeFromLeft(48);plot=area;
 }
 void paint(juce::Graphics& g)override{
  g.fillAll(juce::Colour(0xff101821));
  g.setColour(juce::Colour(0xffeffcfd));g.setFont(19.0f);
  g.drawText("AUDIO TRACKER  /  PIANO ROLL HD",12,8,getWidth()-24,27,juce::Justification::centredLeft);
  if(plot.isEmpty()||model.length()<=0)return;
  g.setFont(10.0f);
  for(int pitch=high;pitch>=low;--pitch){
   const float y=plot.getY()+(high-pitch)*rowHeight();
   const int pc=pitch%12;const bool black=pc==1||pc==3||pc==6||pc==8||pc==10;
   g.setColour(juce::Colour(black?0xff152431:0xff1d2c3a));
   g.fillRect(float(plot.getX()),y,float(plot.getWidth()),rowHeight());
   g.setColour(juce::Colour(black?0xff324353:0xff607285));
   g.drawHorizontalLine(int(y),float(plot.getX()),float(plot.getRight()));
   if(pc==0||pitch==low){
    g.setColour(juce::Colour(0xffb8cbd7));
    g.drawText("C"+juce::String(pitch/12-1),12,int(y),42,std::max(10,int(rowHeight())),juce::Justification::centredLeft);
   }
  }
  const int grid=division.getSelectedId();
  if(grid>0){
   const double step=double(model.rate())*256*240/(tempo.getValue()*grid);
   for(int i=0;i<4096&&i*step<=model.length();++i){
    const float xx=x(Tick(std::llround(i*step)));
    g.setColour(juce::Colour(i%4==0?0xff6a8297:0xff36485a));
    g.drawVerticalLine(int(xx),float(plot.getY()),float(plot.getBottom()));
   }
  }
  juce::Graphics::ScopedSaveState clipping(g);g.reduceClipRegion(plot);
  const auto& notes=originalView?model.source():model.current();
  for(size_t i=0;i<notes.size();++i){
   const bool chosen=!originalView&&std::find(selected.begin(),selected.end(),int(i))!=selected.end();
   const auto r=noteRect(notes[i]);
   g.setColour(juce::Colour(chosen?0xfff0b968:0xff7196b6));g.fillRoundedRectangle(r,2.0f);
   if(!originalView&&previewValid&&chosen&&preview[i]!=notes[i]){
    g.setColour(juce::Colour(0xff32dec2));g.drawRoundedRectangle(noteRect(preview[i]),2.0f,1.5f);
   }
  }
 }
};
}
