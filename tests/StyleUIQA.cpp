#include <juce_audio_utils/juce_audio_utils.h>
#include <memory>
#include <iostream>
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();
void setStyleQAState(juce::AudioProcessorEditor&,int);
bool runStyleFretQA(juce::AudioProcessorEditor&,juce::String&);
bool styleHasArtwork(juce::AudioProcessorEditor&);
bool styleHasReferenceArtwork(juce::AudioProcessorEditor&);
bool runStyleFretClickQA(juce::AudioProcessorEditor&,juce::String&);
bool runStyleInteractionQA(juce::AudioProcessorEditor&,juce::String&);
int main(){
 juce::ScopedJuceInitialiser_GUI gui;
 std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
 std::unique_ptr<juce::AudioProcessorEditor> editor(processor->createEditor());
 if(!editor)return 1;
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
 if(!fretOk||!clickOk||!interactionsOk)return 9;
 const int widths[]={1157,1542,1928};
 for(auto w:widths){
  editor->setSize(w,juce::roundToInt(w*960.0/1542.0));
  auto snapshot=editor->createComponentSnapshot(editor->getLocalBounds(),true,1.0f);
  if(!snapshot.isValid())return 3;
  auto file=out.getChildFile("bass-"+juce::String(w)+".png");file.deleteFile();
  auto stream=file.createOutputStream();juce::PNGImageFormat png;
  if(!stream||!png.writeImageToStream(snapshot,*stream))return 4;
  stream->flush();
  std::cout<<"Captured "<<w<<" x "<<editor->getHeight()<<"\n";
 }
 const char* names[]={"bass","performance","articulations","presets","collapsed"};
 for(auto w:widths)for(int state=1;state<=4;++state){
  editor->setSize(w,juce::roundToInt(w*960.0/1542.0));
  setStyleQAState(*editor,state);
  auto snapshot=editor->createComponentSnapshot(editor->getLocalBounds(),true,1.0f);
  if(!snapshot.isValid())return 5;
  auto file=out.getChildFile(juce::String(names[state])+"-"+juce::String(w)+".png");file.deleteFile();
  auto stream=file.createOutputStream();juce::PNGImageFormat png;
  if(!stream||!png.writeImageToStream(snapshot,*stream))return 6;
  stream->flush();
 }
 return 0;
}
