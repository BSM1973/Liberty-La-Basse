#pragma once
#include "../Source/AudioTrackerPianoRoll.h"
#include <iostream>

// Called with JUCE initialised, once per native sample rate.
inline bool checkPianoRollGestures(int rate){
 using at_piano::PianoRoll;
 using at_timeline::Notes;
 using at_timeline::Tick;
 const auto ms=[rate](Tick t){return Tick(rate)*256*t/1000;};
 const Notes source{{ms(100),ms(220),28,80,1,false,15},
                    {ms(400),ms(520),35,96,2,true,7,2,70},
                    {ms(710),ms(830),47,89,3}};
 for(int width:{776,1034,1292}){
  const auto fail=[=](const char* test){
   std::cerr<<"Piano roll gesture failed at "<<rate<<" Hz, "<<width<<" px: "<<test<<"\n";
   return false;
  };
  PianoRoll roll;
  roll.setSize(width,480);
  const auto& model=roll.timeline();
  if(PianoRoll::pitchName(28)!="Mi1"||PianoRoll::pitchName(23)!="Si0"||
     !roll.load(ms(1000),rate,source)||model.canUndo()||model.canRedo())return fail("initial state");
  const auto first=roll.noteCentre(0);
  const auto second=roll.noteCentre(1);
  const auto selectPair=[&]{
   return roll.selectAt(roll.noteCentre(0),false)&&roll.selectAt(roll.noteCentre(1),true)&&
          roll.selection()==std::vector<int>{0,1};
  };
  // Derive distances from the rendered notes so the layout and margins can change.
  const float dx=roll.noteBounds(0).getWidth()/4;
  const auto target=first.translated(dx,0.0f);
  const auto initial=model.save();
  if(!selectPair()||!roll.beginEdit(first,false)||
     !roll.previewEdit(first.translated(2*dx,0.0f))||!roll.previewEdit(target)||
     model.save()!=initial||!roll.finishEdit(target))return fail("group preview and release");
  const Tick delta=model.current()[0].start-source[0].start;
  auto moved=source;
  for(int i:{0,1}){moved[i].start+=delta;moved[i].end+=delta;}
  if(delta<ms(25)||delta>ms(35)||model.current()!=moved||model.source()!=source||
     !model.canUndo()||model.canRedo()||!roll.history(false)||model.current()!=source||
     model.canUndo()||!model.canRedo()||!roll.history(true)||model.current()!=moved||
     !roll.history(false))return fail("single group transaction");

  // Failed gestures must leave the existing redo branch intact.
  const auto stable=model.save();
  const auto collision=juce::Point<float>(second.x,first.y);
  if(!roll.beginEdit(first,false)||!roll.previewEdit(target)||roll.previewEdit(collision)||
     roll.finishEdit(collision)||model.save()!=stable)return fail("collision after valid preview");
  const auto early=first.translated(-4*dx,0.0f);
  if(!roll.beginEdit(first,false)||roll.previewEdit(early)||roll.finishEdit(early)||
     model.save()!=stable)return fail("note crossing file start");
  if(!roll.beginEdit(first,false)||roll.finishEdit(first)||model.save()!=stable)return fail("plain click");
  if(!roll.beginEdit(first,false)||!roll.previewEdit(target))return fail("start cancellation");
  roll.cancelEdit();
  if(roll.finishEdit(target)||model.save()!=stable)return fail("explicit cancellation");
  if(!roll.beginEdit(first,false)||!roll.previewEdit(target))return fail("start resize");
  roll.setSize(width+20,480);
  if(roll.finishEdit(target)||model.save()!=stable)return fail("resize cancellation");
  roll.setSize(width,480);
  if(!roll.beginEdit(first,false)||!roll.previewEdit(target))return fail("start comparison");
  roll.showOriginal(true);
  if(roll.finishEdit(target)||roll.beginEdit(first,false)||roll.history(true)||
     roll.changeSelected(1,1)||roll.deleteSelected()||roll.splitSelected()||
     roll.joinSelected()||model.save()!=stable)return fail("read-only comparison");
  roll.showOriginal(false);
  if(!roll.beginEdit(first,false)||!roll.previewEdit(target)||!roll.load(ms(1000),rate,source)||
     roll.finishEdit(target)||model.save()!=initial)return fail("reload cancellation");

  const auto up=first.translated(0.0f,(second.y-first.y)/7.0f);
  if(!selectPair()||!roll.beginEdit(first,false)||!roll.previewEdit(up)||
     !roll.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey))||
     roll.finishEdit(up)||model.save()!=initial)return fail("keyboard cancellation");
  auto raised=source;
  for(int i:{0,1})++raised[i].pitch;
  if(!roll.beginEdit(first,false)||!roll.finishEdit(up)||model.current()!=raised||
     !roll.history(false)||model.current()!=source||model.canUndo())return fail("vertical group move");

  for(bool left:{true,false}){
   const auto r=roll.noteBounds(1);
   const juce::Point<float> handle(left?r.getX()+1.0f:r.getRight()-1.0f,r.getCentreY());
   const auto crossed=handle.translated(left?r.getWidth()+dx:-r.getWidth()-dx,0.0f);
   const auto before=model.save();
   if(!roll.beginEdit(handle,false)||roll.previewEdit(crossed)||roll.finishEdit(crossed)||
      model.save()!=before)return fail("inverted duration");
   const auto end=handle.translated(left?dx:-dx,0.0f);
   if(!roll.beginEdit(handle,false)||!roll.previewEdit(end)||model.save()!=before||
      !roll.finishEdit(end))return fail("trim preview and release");
   auto trimmed=source;
   if(left)trimmed[1].start=model.current()[1].start;
   else trimmed[1].end=model.current()[1].end;
   if(trimmed[1].end-trimmed[1].start>=source[1].end-source[1].start||
      model.current()!=trimmed||model.source()!=source||model.canRedo()||
      !roll.history(false)||model.current()!=source||model.canUndo())return fail("single-edge trim");
  }

  const auto beforeChange=model.save();
  if(!selectPair()||roll.joinSelected()||model.save()!=beforeChange)return fail("unrelated notes");
  if(!selectPair()||roll.changeSelected(0,40)||model.save()!=beforeChange||
     !selectPair()||!roll.changeSelected(1,3,12))return fail("atomic property validation");
  auto changed=source;
  for(int i:{0,1}){changed[i].pitch++;changed[i].velocity+=3;changed[i].manualArt=12;}
  if(model.current()!=changed||model.source()!=source||!roll.history(false)||model.current()!=source||
     model.canUndo())return fail("group properties");
  if(!selectPair()||!roll.deleteSelected()||model.current()!=Notes{source[2]}||
     !roll.history(false)||model.current()!=source||model.canUndo())return fail("group deletion");
  if(!roll.selectAt(second,false)||!roll.splitSelected())return fail("split");
  auto split=source;
  split[1].end=ms(460);
  split.insert(split.begin()+2,source[1]);
  split[2].start=ms(460);
  if(model.current()!=split||!roll.selectAt(roll.noteCentre(1),false)||
     !roll.selectAt(roll.noteCentre(2),true)||!roll.joinSelected()||
     model.current()!=source||!roll.history(false)||model.current()!=split||
     !roll.history(false)||model.current()!=source||model.canUndo()||
     model.source()!=source)return fail("split and rejoin with provenance");
 }
 return true;
}
