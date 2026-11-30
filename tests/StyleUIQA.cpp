#include <juce_audio_utils/juce_audio_utils.h>
#include <memory>
#include <iostream>
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();
void setStyleQAState(juce::AudioProcessorEditor&,int);
int main(){
 juce::ScopedJuceInitialiser_GUI gui;
 std::unique_ptr<juce::AudioProcessor> processor(createPluginFilter());
 std::unique_ptr<juce::AudioProcessorEditor> editor(processor->createEditor());
 if(!editor)return 1;
 auto out=juce::File::getCurrentWorkingDirectory().getChildFile("style-ui-qa");
 if(out.createDirectory().failed())return 2;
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
 editor->setSize(1542,960);
 for(int state=1;state<=4;++state){
  setStyleQAState(*editor,state);
  auto snapshot=editor->createComponentSnapshot(editor->getLocalBounds(),true,1.0f);
  if(!snapshot.isValid())return 5;
  auto file=out.getChildFile(juce::String(names[state])+"-1542.png");file.deleteFile();
  auto stream=file.createOutputStream();juce::PNGImageFormat png;
  if(!stream||!png.writeImageToStream(snapshot,*stream))return 6;
  stream->flush();
 }
 return 0;
}
