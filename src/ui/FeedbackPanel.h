#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <thread>

namespace voxrack {

// Owned by the main window so closing Settings keeps drafts and in-flight requests.
class FeedbackPanel final : public juce::Component
{
public:
    FeedbackPanel();
    ~FeedbackPanel() override;
    void resized() override;
    void paint (juce::Graphics&) override;

private:
    void submit();
    void finish (int status, const juce::String& response);
    void setSending (bool sending);
    void selectCategory (int index);

    juce::TextButton categories_[3], send_;
    juce::TextEditor title_, details_, environment_, contact_;
    juce::Label status_;
    int category_ = 0;
    juce::String requestId_ = juce::Uuid().toString();
    std::unique_ptr<juce::WebInputStream> stream_;
    std::thread worker_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FeedbackPanel)
};
}
