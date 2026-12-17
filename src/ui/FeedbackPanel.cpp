#include "ui/FeedbackPanel.h"
#include "ui/VoxRackLookAndFeel.h"
#include "VoxRackVersion.h"

namespace voxrack {
namespace {
constexpr auto quiet = juce::dontSendNotification;
constexpr const char* types[] { "bug", "feature", "other" };
constexpr const char* prompts[] {
    "做了哪些操作？预期和实际结果分别是什么？能否重复出现？",
    "想在哪个场景下使用这个功能？现在遇到了什么困难？",
    "有哪些体验可以改进？欢迎分享具体例子。"
};
}

FeedbackPanel::FeedbackPanel()
{
    const char* labels[] { "报告 Bug", "功能需求", "意见建议" };
    for (int i = 0; i < 3; ++i)
    {
        auto& button = categories_[i];
        button.setButtonText (u8 (labels[i]));
        button.setColour (juce::TextButton::buttonOnColourId, theme::kAccentCyanDim);
        button.onClick = [this, i] { selectCategory (i); };
        addAndMakeVisible (button);
    }
    auto field = [this] (juce::TextEditor& editor, const char* name, const char* hint, int limit)
    {
        editor.setName (u8 (name));
        editor.setInputRestrictions (limit);
        editor.setColour (juce::TextEditor::backgroundColourId, theme::kControlBg);
        editor.setColour (juce::TextEditor::outlineColourId, theme::kBorderLight);
        editor.setColour (juce::TextEditor::focusedOutlineColourId, theme::kAccentCyan);
        editor.setFont (VoxRackLookAndFeel::makeFont (15));
        editor.setIndents (9, 7);
        editor.setTextToShowWhenEmpty (u8 (hint), theme::kTextMuted);
        addAndMakeVisible (editor);
    };
    field (title_, "标题", "一句话概括", 120);
    field (details_, "详细描述", "", 4000);
    details_.setMultiLine (true, true);
    details_.setReturnKeyStartsNewLine (true);
    field (environment_, "使用环境（选填）", "系统、版本或声卡", 160);
    environment_.setText ("VoxRack " + juce::String (getAppVersion()) + " / "
                          + juce::SystemStats::getOperatingSystemName(), false);
    field (contact_, "联系方式（选填）", "如需回复，可留邮箱", 160);
    selectCategory (0);
    send_.setButtonText (u8 ("提交反馈"));
    send_.setColour (juce::TextButton::buttonColourId, theme::kAccentCyan);
    send_.setColour (juce::TextButton::textColourOffId, theme::kControlBg);
    send_.onClick = [this] { submit(); };
    addAndMakeVisible (send_);
    status_.setFont (VoxRackLookAndFeel::makeFont (14));
    addAndMakeVisible (status_);
}

FeedbackPanel::~FeedbackPanel()
{
    if (stream_) stream_->cancel();
    if (worker_.joinable()) worker_.join();
}

void FeedbackPanel::selectCategory (int index)
{
    category_ = index;
    for (int i = 0; i < 3; ++i)
        categories_[i].setToggleState (index == i, quiet);
    details_.setTextToShowWhenEmpty (u8 (prompts[index]), theme::kTextMuted);
    details_.repaint();
}

void FeedbackPanel::setSending (bool sending)
{
    for (auto& button : categories_) button.setEnabled (! sending);
    for (auto* editor : { &title_, &details_, &environment_, &contact_ })
        editor->setReadOnly (sending);
    send_.setEnabled (! sending);
    send_.setButtonText (u8 (sending ? "提交中…" : "提交反馈"));
}

void FeedbackPanel::submit()
{
    if (stream_) return;
    status_.setColour (juce::Label::textColourId, theme::kWarningAmber);
    if (title_.getText().trim().isEmpty() || details_.getText().trim().isEmpty())
    {
        status_.setText (u8 ("请填写标题和详细描述。"), quiet);
        return;
    }

    juce::DynamicObject::Ptr body = new juce::DynamicObject();
    body->setProperty ("requestId", requestId_);
    body->setProperty ("source", "desktop");
    body->setProperty ("category", types[category_]);
    body->setProperty ("title", title_.getText().trim());
    body->setProperty ("details", details_.getText().trim());
    body->setProperty ("environment", environment_.getText().trim());
    body->setProperty ("contact", contact_.getText().trim());
    const auto url = juce::URL ("https://voxrack.qzai.org/api/feedback")
                         .withPOSTData (juce::JSON::toString (juce::var (body.get()), true));
    stream_ = std::make_unique<juce::WebInputStream> (url, false);
    stream_->withConnectionTimeout (12000).withNumRedirectsToFollow (0)
           .withExtraHeaders ("Content-Type: application/json; charset=utf-8\r\n");
    setSending (true);
    status_.setText ({}, quiet);
    worker_ = std::thread ([self = SafePointer<FeedbackPanel> (this), stream = stream_.get()]
    {
        const auto status = stream->getStatusCode();
        juce::MemoryOutputStream buffer;
        if (status == 200) buffer.writeFromInputStream (*stream, 1024);
        juce::MessageManager::callAsync ([self, status, response = buffer.toUTF8()]
        {
            if (self) self->finish (status, response);
        });
    });
}

void FeedbackPanel::finish (int status, const juce::String& response)
{
    worker_.join();
    stream_.reset();
    setSending (false);
    const auto id = juce::JSON::parse (response).getProperty ("id", {}).toString();
    if (status == 200 && id.length() == 16 && id.containsOnly ("0123456789ABCDEF"))
    {
        requestId_ = juce::Uuid().toString();
        for (auto* editor : { &title_, &details_, &contact_ }) editor->clear();
        status_.setColour (juce::Label::textColourId, theme::kSuccessGreen);
        status_.setText (u8 ("已收到，谢谢！反馈编号  ") + id, quiet);
    }
    else
        status_.setText (u8 (status == 400 ? "请检查内容，减少链接并用文字描述问题。"
                                         : status == 429 ? "请勿重复提交，请在 10 分钟后重试。"
                                         : "未收到提交确认，内容已保留，请稍后重试。"), quiet);
}

void FeedbackPanel::resized()
{
    auto area = getLocalBounds().reduced (26, 22);
    area.removeFromTop (32);
    auto buttons = area.removeFromTop (35);
    for (int i = 0; i < 3; ++i)
        categories_[i].setBounds (buttons.removeFromLeft (buttons.getWidth() / (3 - i)).reduced (3, 0));
    area.removeFromTop (32);
    title_.setBounds (area.removeFromTop (36));
    auto footer = area.removeFromBottom (36);
    send_.setBounds (footer.removeFromRight (128));
    status_.setBounds (footer);
    area.removeFromBottom (16);
    auto fields = area.removeFromBottom (36);
    environment_.setBounds (fields.removeFromLeft (fields.getWidth() / 2).withTrimmedRight (6));
    contact_.setBounds (fields.withTrimmedLeft (6));
    details_.setBounds (area.reduced (0, 32));
}

void FeedbackPanel::paint (juce::Graphics& g)
{
    g.fillAll (theme::kBackground);
    theme::drawPanel (g, getLocalBounds().reduced (10));
    g.setColour (theme::kTextSecondary);
    g.setFont (VoxRackLookAndFeel::makeFont (14));
    g.drawFittedText (u8 ("仅维护团队可见。只提交下方内容，请勿填写密码、密钥或配对码。"),
                      getLocalBounds().reduced (26, 22).removeFromTop (22), juce::Justification::centredLeft, 1);
    g.setColour (theme::kTextPrimary);
    for (auto* editor : { &title_, &details_, &environment_, &contact_ })
        g.drawText (editor->getName(), editor->getBounds().withHeight (24).translated (0, -26),
                    juce::Justification::centredLeft);
}
}
