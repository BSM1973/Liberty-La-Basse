// Native QA bridge for refined SUB-10 notes. No production state changes.
#include "../Source/AudioTrackerTimeline.h"
#include "../Source/AudioTrackerPianoRoll.h"
#include "PianoRollGestures.h"
#include <iostream>
using namespace at_timeline;

// Inspect the saved PNG, including the actual notes, rather than accepting
// a successful encoder call on an empty native rendering surface.
static bool verifyRollImage(const juce::File& file,const at_piano::PianoRoll& roll){
 const auto image=juce::ImageFileFormat::loadFrom(file);
 if(!image.isValid()||image.getBounds()!=roll.getLocalBounds())return false;
 const auto background=image.getPixelAt(0,0);
 if(!background.isOpaque())return false;
 int textPixels=0,gridChanges=0;
 for(int y=0;y<35;++y)for(int x=12;x<270;++x)
  if(image.getPixelAt(x,y).getBrightness()>0.7f)++textPixels;
 const int column=image.getWidth()-28;
 for(int y=155;y<image.getHeight()-42;++y){
  const auto pixel=image.getPixelAt(column,y);
  if(!pixel.isOpaque())return false;
  if(pixel!=image.getPixelAt(column,y-1))++gridChanges;
 }
 if(textPixels<60||gridChanges<10)return false;
 for(int index:roll.selection()){
  const auto centre=roll.noteCentre(index).roundToInt();
  const auto fill=image.getPixelAt(centre.x,centre.y);
  if(!fill.isOpaque()||fill.getRed()<190||fill.getBlue()>160)return false;
 }
 return !roll.selection().empty();
}

int main(){
 int rate=0, count=0; Tick duration=0;
 if(!(std::cin>>rate>>duration>>count)||count<1||count>int(Timeline::capacity))return 1;
 Notes source;
 for(int i=0;i<count;++i){
  Note n;
  if(!(std::cin>>n.start>>n.end>>n.pitch>>n.velocity))return 2;
  n.origin=i+1;source.push_back(n);
 }
 Timeline t;
 if(!t.reset(duration,source,rate)||t.current()!=source)return 3;
 auto edit=source;edit[0].manualArt=15;edit[0].velocity=edit[0].velocity==127?126:edit[0].velocity+1;
 if(!t.apply(edit)||t.source()!=source)return 4;
 const auto state=t.save();Timeline restored;
 if(!restored.restore(state)||restored.save()!=state||restored.current()!=edit||restored.source()!=source)return 5;
 if(!restored.step(false)||restored.current()!=source||!restored.step(true)||restored.current()!=edit)return 6;
 for(int z=0;z<=8;++z){
  auto view=restored.viewport(z,duration/2);
  for(double width:{775.5,1034.0,1292.5})
   for(Tick tick:{view.start,view.start+(view.end-view.start)/2,view.end})
    if(Timeline::fromPixel(Timeline::toPixel(tick,view,width),view,width)!=tick)return 7;
 }
 if(!restored.step(false)||restored.current()!=source)return 8;
 auto before=restored.save();std::vector<Timeline::MidiNote> midi;
 if(!restored.quantize(120,4,1,midi)||midi.size()!=source.size()||restored.save()!=before)return 9;
 for(size_t i=0;i<midi.size();++i)
  if(midi[i].pitch!=source[i].pitch||midi[i].velocity!=source[i].velocity||midi[i].length<=0||
     (i>0&&midi[i-1].start+midi[i-1].length>midi[i].start))return 10;
 // Exercise editor commands using the actual refined note output.
 auto originalState=restored.save();
 auto unchanged=restored.current();
 const auto first=unchanged.front();
 if(!restored.setNoteProperties(0,first.pitch+1,first.velocity,15))return 11;
 if(restored.current()[0].pitch!=first.pitch+1||restored.current()[0].manualArt!=15||restored.source()!=source)return 12;
 auto changed=restored.save();
 if(restored.setNoteProperties(0,128,first.velocity,15)||restored.setNoteProperties(0,first.pitch,0,15)||
    restored.setNoteProperties(0,first.pitch,first.velocity,22)||restored.setNoteProperties(-1,40,90,0)||
    restored.save()!=changed)return 13;
 if(!restored.step(false)||restored.current()!=unchanged||!restored.step(true))return 14;
 if(!restored.step(false)||restored.current()!=unchanged)return 15;
 const Tick middle=first.start+(first.end-first.start)/2;
 if(!restored.split(0,middle)||restored.current().size()!=source.size()+1||
    restored.current()[0].end!=middle||restored.current()[1].start!=middle||
    restored.current()[0].origin!=restored.current()[1].origin)return 16;
 auto fragments=restored.current();
 if(!restored.setNoteProperties(1,first.pitch,first.velocity,15))return 17;
 auto altered=restored.save();
 if(restored.joinSplit(0)||restored.save()!=altered||!restored.step(false)||restored.current()!=fragments)return 18;
 if(!restored.joinSplit(0)||restored.current()!=source||restored.source()!=source)return 19;
 if(!restored.step(false)||restored.current()!=fragments||!restored.step(true)||restored.current()!=source)return 20;
 auto beforeJoin=restored.save();
 if(restored.joinSplit(0)||restored.joinSplit(-1)||restored.save()!=beforeJoin)return 21;
 if(!restored.eraseNote(0)||restored.current().size()+1!=source.size()||restored.source()!=source)return 22;
 auto deleted=restored.save();Timeline restoredDeletion;
 if(!restoredDeletion.restore(deleted)||restoredDeletion.save()!=deleted||!restoredDeletion.step(false)||
    restoredDeletion.current()!=source||!restoredDeletion.step(true)||restoredDeletion.current()!=restored.current())return 23;
 if(!restoredDeletion.step(false)||!restoredDeletion.setNoteProperties(0,first.pitch,first.velocity,15))return 24;
 std::vector<Timeline::MidiNote> corrected;
 auto editedState=restoredDeletion.save();
 if(!restoredDeletion.quantize(120,4,1,corrected)||corrected.size()!=source.size()||
    corrected[0].art!=15||restoredDeletion.save()!=editedState||restoredDeletion.step(true))return 25;
 if(!restored.restore(originalState)||restored.current()!=source)return 26;
 // Group edits on actual refined output: preserve timing differences and provenance.
 Timeline group;
 if(!group.reset(duration,source,rate))return 27;
 const auto all=group.selectRange(0,duration);
 if(all.size()!=source.size()||group.selectRange(0,0).size()!=0||
    group.selectRange(first.start,first.end,first.pitch,first.pitch)!=std::vector<int>{0})return 28;
 auto clean=group.save();
 if(group.editGroup({},0,1,0)||group.editGroup({0,0},0,1,0)||
    group.editGroup({-1},0,1,0)||group.editGroup(all,0,127,0)||
    group.editGroup(all,0,0,-126)||group.editGroup(all,duration,0,0)||
    group.editGroup(all,0,0,0,22)||group.editGroup(all,0,0,0)||
    group.eraseGroup({count})||group.save()!=clean)return 29;
 const Tick shift=std::min<Tick>(Tick(rate)*256/100,duration-source.back().end);
 if(shift<=0||!group.editGroup(all,shift,1,0,15))return 30;
 const auto moved=group.current();
 for(std::size_t i=0;i<source.size();++i){
  if(moved[i].start!=source[i].start+shift||moved[i].end!=source[i].end+shift||
     moved[i].pitch!=source[i].pitch+1||moved[i].velocity!=source[i].velocity||
     moved[i].manualArt!=15||moved[i].origin!=source[i].origin)return 31;
 }
 if(group.source()!=source||!group.step(false)||group.current()!=source||group.step(false)||
    !group.step(true)||group.current()!=moved)return 32;
 const auto savedGroup=group.save();
 Timeline groupCopy;
 if(!groupCopy.restore(savedGroup)||groupCopy.save()!=savedGroup||!groupCopy.step(false)||
    groupCopy.current()!=source||!groupCopy.step(true)||groupCopy.current()!=moved)return 33;
 std::vector<Timeline::MidiNote> groupMidi;
 if(!groupCopy.quantize(120,4,1,groupMidi)||groupCopy.save()!=savedGroup||
    groupMidi.size()!=moved.size())return 34;
 for(std::size_t i=0;i<moved.size();++i)
  if(groupMidi[i].pitch!=moved[i].pitch||groupMidi[i].art!=15)return 35;
 if(!groupCopy.eraseGroup(all)||!groupCopy.current().empty()||groupCopy.source()!=source||
    !groupCopy.step(false)||groupCopy.current()!=moved||!groupCopy.step(true)||
    !groupCopy.current().empty())return 36;
 // A collision against an unselected note rejects the complete operation.
 if(source.size()>1){
  const auto collision=source[1].start-source[0].start;
  if(!groupCopy.reset(duration,source,rate))return 37;
  const auto prior=groupCopy.save();
  if(groupCopy.editGroup({0},collision,0,0)||groupCopy.save()!=prior)return 38;
 }
 // Strength and signed displacement tests at each actual input sample rate.
 // The independent timing fixture has deliberately off-grid notes, so the
 // expected positions do not depend on recognition or quantization heuristics.
 Timeline q;
 const auto ms=[&](Tick value){return Tick(rate)*256*value/1000;};
 const Notes offGrid{{ms(100),ms(160),45,80,1,false,15},{ms(410),ms(470),52,95,2,true,7}};
 if(!q.reset(ms(1000),offGrid,rate))return 39;
 const std::vector<int> selected{0,1};
 const auto qState=q.save();
 Notes preview;
 if(!q.previewQuantize(selected,120,16,0,preview)||preview!=offGrid||
    q.quantizeSelection(selected,120,16,0)||q.save()!=qState)return 40;
 if(!q.previewQuantize(selected,120,16,50,preview)||
    preview[0].start!=(ms(100)+ms(125))/2||preview[1].start!=(ms(410)+ms(375))/2||
    preview[0].end-preview[0].start!=offGrid[0].end-offGrid[0].start||
    preview[1].end-preview[1].start!=offGrid[1].end-offGrid[1].start||
    q.save()!=qState)return 41;
 const auto half=preview;
 if(!q.quantizeSelection(selected,120,16,50)||q.current()!=half||q.source()!=offGrid||
    !q.step(false)||q.current()!=offGrid||q.step(false)||!q.step(true)||q.current()!=half)return 42;
 if(!q.step(false)||!q.quantizeSelection(selected,120,16,100))return 43;
 const auto full=q.current();
 if(full[0].start!=ms(125)||full[1].start!=ms(375)||full[0].end!=ms(185)||full[1].end!=ms(435)||
    full[0].manualArt!=15||full[1].manualArt!=7||full[1].ambiguous!=true||
    full[0].velocity!=80||full[1].velocity!=95||q.source()!=offGrid||q.step(true))return 44;
 const auto qFull=q.save();
 if(!q.restoreOriginalNotes()||q.current()!=offGrid||!q.step(false)||q.current()!=full||
    !q.step(true)||q.current()!=offGrid)return 45;
 Timeline qCopy;
 if(!qCopy.restore(qFull)||qCopy.current()!=full||qCopy.source()!=offGrid)return 46;
 // Different straight grids at 120 BPM, single selection and invalid inputs.
 for(int division:{4,8,16,32}){
  if(!q.reset(ms(1000),offGrid,rate)||!q.previewQuantize({1},120,division,100,preview))return 47;
  const Tick expected=division==4||division==8?ms(500):division==16?ms(375):ms(875)/2;
  if(preview[0]!=offGrid[0]||preview[1].start!=expected)return 48;
 }
 const auto unchangedQ=q.save();
 if(q.previewQuantize({0,0},120,16,50,preview)||!preview.empty()||
    q.quantizeSelection(selected,19,16,50)||q.quantizeSelection(selected,120,3,50)||
    q.quantizeSelection(selected,120,16,101)||q.save()!=unchangedQ)return 49;
 Notes collisionNotes{{ms(100),ms(160),45,80,1},{ms(170),ms(220),52,95,2}};
 if(!q.reset(ms(1000),collisionNotes,rate))return 50;
 const auto collisionState=q.save();
 if(q.previewQuantize({0},120,16,100,preview)||!preview.empty()||
    q.quantizeSelection({0},120,16,100)||q.save()!=collisionState)return 51;
 Notes boundaryNotes{{ms(930),ms(990),45,80,1}};
 if(!q.reset(ms(1000),boundaryNotes,rate))return 52;
 const auto boundaryState=q.save();
 if(q.quantizeSelection({0},120,4,100)||q.save()!=boundaryState)return 53;
 // A zero-strength preview on real native candidate output is exact.
 if(!q.reset(duration,source,rate)||!q.previewQuantize(all,120,16,0,preview)||
    preview!=source||q.restoreOriginalNotes())return 54;
 // Actual graphical component: same selection and quantization callbacks as controls.
 juce::ScopedJuceInitialiser_GUI gui;
 if(!checkPianoRollGestures(rate))return 67;
 at_piano::PianoRoll roll;
 roll.setSize(1034,480);
 if(!roll.load(duration,rate,source))return 55;
 auto guiState=roll.timeline().save();
 if(!roll.selectAt(roll.noteCentre(0),false)||roll.selection()!=std::vector<int>{0})return 56;
 if(source.size()>1&&(!roll.selectAt(roll.noteCentre(1),true)||roll.selection()!=std::vector<int>{0,1}))return 57;
 roll.showOriginal(true);
 if(!roll.isOriginal()||roll.applyPreview()||roll.selectAt(roll.noteCentre(0),false)||roll.timeline().save()!=guiState)return 58;
 roll.showOriginal(false);
 if(!roll.load(ms(1000),rate,offGrid))return 59;
 roll.selectAll();roll.setQuantization(120,16,50);
 const auto graphBefore=roll.timeline().save();
 if(!roll.canPreview()||roll.previewNotes()!=half||roll.timeline().save()!=graphBefore)return 60;
 roll.setQuantization(120,16,100);
 if(!roll.canPreview()||roll.previewNotes()!=full||roll.timeline().save()!=graphBefore)return 61;
 roll.setQuantization(120,16,50);
 if(!roll.applyPreview()||roll.timeline().current()!=half||
    !roll.history(false)||roll.timeline().current()!=offGrid||
    !roll.history(true)||roll.timeline().current()!=half)return 62;
 if(!roll.restoreOriginal()||roll.timeline().current()!=offGrid)return 63;
 roll.selectAll();roll.setQuantization(120,16,50);
 // Render the actual component and child widgets, not a mockup.
 if(rate==48000){
  auto output=juce::File::getCurrentWorkingDirectory().getChildFile("style-ui-qa");
  if(output.createDirectory().failed())return 64;
  for(int width:{776,1034,1292}){
   roll.setSize(width,480);
   // Use a software surface and finish painting before reading the pixels.
   // Windows can defer native drawing until the Graphics context is released.
   juce::Image image(juce::Image::ARGB,width,480,true,juce::SoftwareImageType{});
   {juce::Graphics graphics(image);roll.paintEntireComponent(graphics,true);}
   auto file=output.getChildFile("sub10-piano-roll-"+juce::String(width)+".png");
   if(file.existsAsFile()&&!file.deleteFile())return 65;
   {
    juce::FileOutputStream stream(file);
    juce::PNGImageFormat png;
    if(!stream.openedOk()||!png.writeImageToStream(image,stream))return 66;
    stream.flush();
    if(stream.getStatus().failed())return 66;
   }
   if(!verifyRollImage(file,roll)){
    std::cerr<<"Piano roll PNG verification failed at "<<width<<" px\n";
    return 68;
   }
   std::cout<<"SUB10_PIANO_ROLL_PNG_PASS "<<width<<" 480\n";
  }
 }
 std::cout<<"SUB10_PIANO_ROLL_GESTURES_PASS "<<rate<<" "<<count<<"\n";
 std::cout<<"SUB10_PIANO_ROLL_GUI_PASS "<<rate<<" "<<count<<"\n";
 std::cout<<"SUB10_QUANTIZATION_NATIVE_PASS "<<rate<<" "<<count<<"\n";
 std::cout<<"SUB10_GROUP_EDITOR_NATIVE_PASS "<<rate<<" "<<count<<"\n";
 std::cout<<"SUB10_EDITOR_NATIVE_PASS "<<rate<<" "<<count<<"\n";
 std::cout<<"SUB10_TIMELINE_NATIVE_PASS "<<rate<<" "<<count<<"\n";
 return 0;
}
