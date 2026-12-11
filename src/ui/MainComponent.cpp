#include "ui/MainComponent.h"

namespace voxrack {

MainComponent::MainComponent()
{
    setSize (1200, 760);
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff121418));

    g.setColour (juce::Colours::white);
    g.setFont (juce::FontOptions (24.0f, juce::Font::bold));
    g.drawText ("VoxRack", getLocalBounds(), juce::Justification::centred, true);
}

void MainComponent::resized()
{
}

} // namespace voxrack
