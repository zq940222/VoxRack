#include "ui/LayerPanel.h"

namespace voxrack {
namespace {
using namespace theme;
constexpr auto quiet = juce::dontSendNotification;
double seconds (Frame pos, double rate) { return static_cast<double> (pos) / rate; }
juce::Colour colour (int index)
{
    const juce::Colour colours[] { kAccentCyan, kAccentViolet, kAccentEmerald, kWarningAmber };
    return colours[index % 4];
}
}

LayerPanel::LayerPanel (VoxRackEngine& engine, juce::File root, StudioTake take, Frame a, Frame b)
    : engine_ (engine), root_ (root), draft_ (std::move (take))
{
    setComponentID ("layerPanel");
    setOpaque (true);
    formats_.registerBasicFormats();
    for (auto* button : { &fresh_, &back_, &apply_, &punch_, &loop_, &stop_, &test_, &click_, &undoButton_, &preview_, &seam_, &prev_, &next_ })
        addAndMakeVisible (button);
    for (auto* field : { &a_, &b_, &tempo_ })
    {
        addAndMakeVisible (field);
        field->setJustification (juce::Justification::centred);
        field->setInputRestrictions (12, "0123456789.");
        field->onReturnKey = field->onFocusLost = [this] { readRange(); };
    }
    tempo_.setInputRestrictions (3, "0123456789");
    tempo_.setText ("120", false);
    a_.setComponentID ("punchIn");
    b_.setComponentID ("punchOut");
    tempo_.setComponentID ("tempo");
    for (auto* box : { &meter_, &count_, &loops_ }) addAndMakeVisible (box);
    for (int n : { 3, 4, 5, 6, 7 }) meter_.addItem (Str (n) + "/4", n);
    meter_.setSelectedId (4, quiet);
    count_.addItem (u8 ("无预备拍"), 1);
    count_.addItem (u8 ("预备 1 小节"), 2);
    count_.addItem (u8 ("预备 2 小节"), 3);
    count_.setSelectedId (2, quiet);
    count_.setComponentID ("countIn");
    for (int n = 2; n <= 32; ++n) loops_.addItem (Str (n) + u8 (" 轮"), n);
    loops_.addItem (u8 ("持续循环"), 100);
    loops_.setSelectedId (3, quiet);
    setupControls();
    loops_.setComponentID ("passes");
    addAndMakeVisible (level_);
    level_.setSliderStyle (juce::Slider::LinearHorizontal);
    level_.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    level_.setRange (-36, -6, 1);
    level_.setValue (-16, quiet);
    level_.setTooltip (u8 ("耳机节拍音量 · 不进入录音或直播"));
    test_.setComponentID ("previewClick");
    test_.onClick = [this]
    {
        if (engine_.clickPlaying()) return stop();
        if (draft_.edit.music.enabled)
        {
            const auto& p = draft_.edit.music.at (seconds (first_, draft_.rate));
            engine_.studio().stop();
            engine_.previewClick (60. / p.beat(), p.beats, juce::Decibels::decibelsToGain (static_cast<float> (level_.getValue())));
            return sync();
        }
        const auto bpm = tempo_.getText().getIntValue();
        if (bpm < 40 || bpm > 240) return status (u8 ("速度范围为 40 至 240 BPM"), true);
        engine_.studio().stop();
        engine_.previewClick (bpm, meter_.getSelectedId(), juce::Decibels::decibelsToGain (static_cast<float> (level_.getValue())));
        sync();
    };
    level_.onValueChange = meter_.onChange = [this]
    {
        if (engine_.clickPlaying() && draft_.edit.music.enabled)
        {
            const auto& p = draft_.edit.music.at (seconds (first_, draft_.rate));
            engine_.previewClick (60. / p.beat(), p.beats, juce::Decibels::decibelsToGain (static_cast<float> (level_.getValue())));
        }
        else if (engine_.clickPlaying())
            engine_.previewClick (tempo_.getText().getIntValue(), meter_.getSelectedId(), juce::Decibels::decibelsToGain (static_cast<float> (level_.getValue())));
    };
    tempo_.onReturnKey = tempo_.onFocusLost = level_.onValueChange;
    click_.setClickingTogglesState (true);
    click_.setToggleState (true, quiet);
    click_.setComponentID ("metronome");
    click_.setColour (juce::TextButton::buttonOnColourId, kAccentCyan);
    click_.setTooltip (u8 ("控制录音中的节拍。预备拍可单独关闭。"));
    loop_.setColour (juce::TextButton::buttonColourId, kRecordCrimson.darker (.55f));
    apply_.setColour (juce::TextButton::buttonColourId, kAccentCyanDim);
    fresh_.setComponentID ("newLayers");
    loop_.setComponentID ("loopRecord");
    punch_.setComponentID ("punchRecord");
    stop_.setComponentID ("stopLayers");
    apply_.setComponentID ("applyLayers");
    back_.setComponentID ("leaveLayers");
    undoButton_.setComponentID ("undoLayer");
    preview_.setComponentID ("previewLayers");
    seam_.setComponentID ("previewSeams");
    loop_.onClick = [this] { start (loops_.getSelectedId() == 100 ? 0 : loops_.getSelectedId()); };
    punch_.onClick = [this] { start (1); };
    stop_.onClick = [this] { stop(); };
    apply_.onClick = [this] { close (true); };
    back_.onClick = [this] { close (false); };
    back_.setTooltip (u8 ("放弃未应用的拼接，保留录音层"));
    prev_.onClick = [this] { page_ -= visibleRows(); sync(); selectRow (page_); };
    next_.onClick = [this] { page_ += visibleRows(); sync(); selectRow (page_); };
    preview_.onClick = [this] { listen (-1); };
    seam_.onClick = [this] { listen (-2); };
    undoButton_.onClick = [this]
    {
        stop();
        draft_.apply (std::move (undo_.back().edit));
        current_ = std::move (undo_.back().seam);
        undo_.pop_back();
        if (current_)
        {
            in_.setSelectedId (current_->options.inMs + 1, quiet);
            out_.setSelectedId (current_->options.outMs + 1, quiet);
            curve_.setSelectedId (current_->options.equalPower ? 2 : 1, quiet);
        }
        status (u8 ("已撤销上一次拼接"));
        sync();
    };
    fresh_.onClick = [this]
    {
        stop();
        const auto music = draft_.edit.music;
        draft_ = {};
        current_.reset();
        filter_.setSelectedId (1, quiet);
        draft_.edit.music = music;
        draft_.rate = engine_.getCurrentSampleRate();
        resetRange (0, std::llround (draft_.rate * 8));
        reload();
        status (u8 ("设定结束秒数后开始录音，第一轮会成为原始录音。"));
    };
    if (! draft_.frames) fresh_.onClick();
    else
    {
        resetRange (a, b);
        reload();
        status (u8 ("选好 A / B 后开始录音。按左侧试听每轮，横向划选波形拼接，双击选整层。"));
    }
}

void LayerPanel::setupControls()
{
    for (auto* box : { &pre_, &post_, &filter_, &in_, &out_, &curve_, &tracks_ }) addAndMakeVisible (box);
    for (auto* button : { &finishPass_, &arm_, &rename_, &star_, &archive_, &update_ }) addAndMakeVisible (button);
    addAndMakeVisible (takeName_);
    takeName_.setInputRestrictions (40);
    takeName_.setComponentID ("takeName");
    pre_.setComponentID ("preRoll");
    post_.setComponentID ("postRoll");
    finishPass_.setComponentID ("finishPass");
    arm_.setComponentID ("armExtras");
    tracks_.setComponentID ("linkedTracks");
    filter_.setComponentID ("takeFilter");
    rename_.setComponentID ("renameTake");
    star_.setComponentID ("starTake");
    archive_.setComponentID ("archiveTake");
    in_.setComponentID ("blendIn");
    out_.setComponentID ("blendOut");
    curve_.setComponentID ("blendCurve");
    update_.setComponentID ("updateBlend");
    for (auto* box : { &pre_, &post_ })
    {
        const auto prefix = box == &pre_ ? u8 ("预卷 ") : u8 ("后卷 ");
        box->addItem (prefix + u8 ("关"), 100);
        for (int half : { 1, 2, 4, 8, 16 }) box->addItem (prefix + Str (half * .5, half == 1 ? 1 : 0) + " s", half);
        box->setSelectedId (100, quiet);
        box->setTooltip (box == &pre_ ? u8 ("Pre-Roll · 回听 A 点前的原录音，与预备拍同时进行")
                                     : u8 ("Post-Roll · 最后一轮结束后回听 B 点后的原录音"));
    }
    finishPass_.onClick = [this]
    {
        finishing_ = true;
        engine_.getRecorder().finishPass();
        status (u8 ("唱完本轮将在 B 点结束录制，保留后卷回听。"));
        sync();
    };
    arm_.setClickingTogglesState (true);
    arm_.setColour (juce::TextButton::buttonOnColourId, kAccentCyan);
    arm_.setTooltip (u8 ("同时录制调音台中已武装的扩展通道。补录时须有对应原轨。"));
    tracks_.addItem (u8 ("全部联动"), 1);
    tracks_.addItem (u8 ("仅干湿声"), 2);
    tracks_.addItem (u8 ("仅干声"), 3);
    tracks_.addItem (u8 ("仅湿声"), 4);
    tracks_.addItem (u8 ("仅扩展轨"), 5);
    tracks_.setSelectedId (1, quiet);
    tracks_.setTooltip (u8 ("选择下一次拼接要替换的轨道，录音源保持不变"));
    filter_.addItem (u8 ("在用层"), 1);
    filter_.addItem (u8 ("已收藏"), 2);
    filter_.addItem (u8 ("已归档"), 3);
    filter_.setSelectedId (1, quiet);
    filter_.onChange = [this] { stop(); reload(); };
    for (auto* b : { &rename_, &star_, &archive_ })
        b->onClick = [this, b] { editDetails (*b); };
    takeName_.onReturnKey = rename_.onClick;
    for (auto* box : { &in_, &out_ })
    {
        for (int ms : { 0, 1, 2, 5, 10, 20, 50, 100, 200 })
            box->addItem ((box == &in_ ? u8 ("淡入 ") : u8 ("淡出 ")) + Str (ms) + " ms", ms + 1);
        box->setSelectedId (6, quiet);
        box->setTooltip (u8 ("左右交叉淡化分别不超过片段的一半，0 毫秒直接切换"));
    }
    curve_.addItem (u8 ("线性"), 1);
    curve_.addItem (u8 ("等功率"), 2);
    curve_.setSelectedId (1, quiet);
    update_.setTooltip (u8 ("按新参数重新渲染草稿中最近一次拼接，保持源轨道和范围"));
    update_.onClick = [this]
    {
        if (! current_ || recording_ || job_) return;
        request_ = current_;
        request_->options = blend();
        request_->options.tracks = current_->options.tracks;
        renderSeam();
    };
}

void LayerPanel::selectRow (int index)
{
    selected_ = index;
    const auto* layer = index < 0 ? nullptr : &rows_[static_cast<size_t> (index)];
    takeName_.setText (layer ? layer->raw.name : Str(), false);
    star_.setButtonText (layer && layer->raw.star ? u8 ("取消收藏") : u8 ("收藏"));
    archive_.setButtonText (layer && layer->archived ? u8 ("恢复") : u8 ("归档"));
    repaint();
}

void LayerPanel::editDetails (Button& action)
{
    if (recording_ || job_ || selected_ < 0) return;
    auto& layer = rows_[static_cast<size_t> (selected_)];
    const bool star = layer.raw.star != (&action == &star_);
    const bool archived = layer.archived != (&action == &archive_);
    if (! layer.setDetails (&action == &rename_ ? takeName_.getText() : layer.raw.name, star, archived))
        return status (u8 ("保存失败，请检查名称和录音目录权限。"), true);
    if (&action == &archive_ || (filter_.getSelectedId() == 2 && ! star))
    {
        stop();
        reload();
    }
    else selectRow (selected_);
    status (u8 ("录音层信息已保存，归档可恢复，已拼接音频保持不变。"));
}

LayerBlend LayerPanel::blend() const
{
    const int masks[] { 0xfff3, 3, 1, 2, 0xfff0 };
    return { in_.getSelectedId() - 1, out_.getSelectedId() - 1, curve_.getSelectedId() == 2,
             masks[std::clamp (tracks_.getSelectedId(), 1, 5) - 1] };
}

LayerPanel::~LayerPanel()
{
    engine_.stopClick();
    engine_.studio().stop();
    if (recording_) finish();
    if (job_) job_->cancel = true;
    if (worker_.joinable()) worker_.join();
    // Only remove scratch clips created in this session. Raw captures and
    // files referenced by an older studio undo state are never candidates.
    for (const auto& file : rendered_)
    {
        bool used = false;
        if (accepted_ && file.getParentDirectory() == draft_.folder)
            for (const auto& lane : draft_.edit.timeline.lanes)
                for (const auto& clip : lane.second)
                    if (clip.file == file.getFileName()) used = true;
        if (! used) file.deleteFile();
    }
}

void LayerPanel::status (const Str& text, bool error)
{
    message_ = text;
    error_ = error;
    repaint();
}

void LayerPanel::resetRange (Frame first, Frame last)
{
    first_ = first;
    last_ = last;
    a_.setText (Str (seconds (first_, draft_.rate), 6), false);
    b_.setText (Str (seconds (last_, draft_.rate), 6), false);
}

void LayerPanel::readRange()
{
    if (recording_ || job_) return;
    auto frame = [this] (const juce::TextEditor& field)
    {
        const auto s = field.getText();
        if (s.isEmpty() || s.indexOfChar ('.') != s.lastIndexOfChar ('.')) return Frame (-1);
        return static_cast<Frame> (std::llround (s.getDoubleValue() * draft_.rate));
    };
    first_ = frame (a_);
    last_ = frame (b_);
    if (draft_.edit.music.enabled) sync();
    repaint();
}

void LayerPanel::sync()
{
    const bool ready = ! recording_ && ! job_;
    for (auto* b : { &back_, &punch_, &loop_, &test_, &click_ }) b->setEnabled (ready);
    for (auto* field : { &a_, &b_, &tempo_ }) field->setEnabled (ready);
    for (auto* box : { &meter_, &count_, &loops_ }) box->setEnabled (ready);
    if (draft_.edit.music.enabled)
    {
        const auto& p = draft_.edit.music.at (seconds (first_, draft_.rate));
        tempo_.setText (Str (p.bpm, 2), false);
        tempo_.setEnabled (false);
        meter_.clear (quiet);
        meter_.addItem (Str (p.beats) + "/" + Str (p.unit), p.beats);
        meter_.setSelectedId (p.beats, quiet);
        meter_.setEnabled (false);
        tempo_.setTooltip (u8 ("A 点速度 · 跟随工作室的速度轨和拍号变化"));
    }
    level_.setEnabled (ready);
    a_.setEnabled (ready && draft_.frames > 0);
    stop_.setEnabled (recording_ || engine_.studio().playing() || engine_.clickPlaying());
    test_.setButtonText (engine_.clickPlaying() ? u8 ("停拍") : u8 ("试拍"));
    fresh_.setEnabled (ready && undo_.empty() && draft_.frames > 0);
    apply_.setEnabled (ready && ! undo_.empty());
    undoButton_.setEnabled (apply_.isEnabled());
    preview_.setEnabled (ready && draft_.frames > 0);
    for (auto* box : { &in_, &out_, &curve_, &tracks_, &filter_ }) box->setEnabled (ready);
    for (auto* box : { &pre_, &post_ }) box->setEnabled (ready && draft_.frames > 0);
    arm_.setEnabled (ready);
    finishPass_.setEnabled (recording_ && ! finishing_ && plan_.passes != 1);
    seam_.setEnabled (ready && current_.has_value());
    update_.setEnabled (seam_.isEnabled());
    for (auto* button : { &rename_, &star_, &archive_ }) button->setEnabled (ready && selected_ >= 0);
    takeName_.setEnabled (ready && selected_ >= 0);
    const auto total = static_cast<int> (rows_.size());
    page_ = std::clamp (page_, 0, std::max (0, total - visibleRows()));
    prev_.setEnabled (ready && page_ > 0);
    next_.setEnabled (ready && page_ + visibleRows() < total);
    repaint();
}

void LayerPanel::reload()
{
    rows_ = TakeLayer::load (draft_);
    std::erase_if (rows_, [filter = filter_.getSelectedId()] (const TakeLayer& row)
    {
        return filter == 3 ? ! row.archived : row.archived || (filter == 2 && ! row.raw.star);
    });
    page_ = static_cast<int> (rows_.size());
    selectRow (page_ - 1);
    thumbs_.clear();
    for (const auto& layer : rows_)
    {
        const auto& file = layer.raw.files[(layer.raw.mask & 1) ? 0 : 1];
        auto& thumb = thumbs_[file.getFileName()];
        if (thumb) continue;
        thumb = std::make_unique<juce::AudioThumbnail> (128, formats_, cache_);
        thumb->addChangeListener (this);
        thumb->setSource (new juce::FileInputSource (file));
    }
    sync();
}

void LayerPanel::start (int passes)
{
    if (recording_ || job_) return;
    stop();
    const bool fresh = draft_.frames == 0;
    if (fresh) draft_.rate = engine_.getCurrentSampleRate();
    readRange();
    if ((deviceReady && ! deviceReady()) || engine_.calibrating() || engine_.showLocked() || engine_.silenced()
        || engine_.getRecorder().isRecording() || engine_.getBackingTrackPlayer().isPlaying())
        return status (u8 ("请检查音频设备、演出锁和静音状态，并先停止伴奏、校准或其他录音。"), true);
    if (! fresh && (draft_.invalidTimeline || ! (draft_.mask & 3) || draft_.folder.isSymbolicLink()))
        return status (u8 ("请选择含干声或湿声的有效录音，也可新建录音。"), true);
    if (first_ < 0 || last_ <= first_ || (! fresh && (first_ < draft_.edit.start || last_ > draft_.edit.end))
        || seconds (last_ - first_, draft_.rate) > 120 || seconds (last_ - first_, draft_.rate) < .02)
        return status (u8 ("请将 A / B 设在可播放区间内，单轮长度为 0.02 至 120 秒。"), true);
    plan_ = {};
    plan_.bpm = tempo_.getText().getIntValue();
    if (plan_.bpm < 40 || plan_.bpm > 240) return status (u8 ("速度范围为 40 至 240 BPM"), true);
    plan_.rate = engine_.getCurrentSampleRate();
    plan_.length = juce::roundToInt (seconds (last_ - first_, draft_.rate) * plan_.rate);
    plan_.beats = meter_.getSelectedId();
    plan_.bars = count_.getSelectedId() - 1;
    plan_.metronome = click_.getToggleState();
    plan_.click = juce::Decibels::decibelsToGain (static_cast<float> (level_.getValue()));
    plan_.passes = passes;
    if (! fresh)
    {
        const auto roll = [&] (const juce::ComboBox& box, Frame available)
        {
            const int id = box.getSelectedId();
            return id == 100 ? 0 : juce::roundToInt (plan_.rate * std::min (id * .5, seconds (available, draft_.rate)));
        };
        plan_.preRoll = roll (pre_, first_ - draft_.edit.start);
        plan_.postRoll = roll (post_, draft_.edit.end - last_);
    }
    names_ = {};
    recordMask_ = fresh ? 3 : draft_.mask & 3;
    if (arm_.getToggleState())
    {
        const auto mixer = engine_.console().plan();
        for (int i = MixPlan::firstExtra; i < MixPlan::count; ++i)
        {
            const auto& ch = mixer.channels[i];
            if (! ch.armed || ch.source == MixPlan::empty) continue;
            if (! fresh && !(draft_.mask & (1 << i)))
                return status (u8 ("当前录音缺少对应的扩展轨，请取消该通道的武装或新建录音。"), true);
            recordMask_ |= 1 << i;
            names_[static_cast<size_t> (i)] = ch.name;
        }
        if (!(recordMask_ & 0xfff0)) return status (u8 ("请先在调音台武装需要联录的扩展通道。"), true);
    }
    TakeLayer::prepareClicks (plan_, draft_.edit.music, seconds (first_, draft_.rate));
    auto prepared = std::make_unique<PunchPlan> (plan_);
    if (! TakeLayer::prepareGuide (*prepared, draft_, first_, last_))
        return status (u8 ("无法预读伴奏，请检查工程文件。"), true);
    folder_ = fresh ? root_.getNonexistentChildFile (juce::Time::getCurrentTime().formatted ("%Y-%m-%d_%H-%M-%S") + "_Layers", "", false)
                    : draft_.folder;
    const auto selection = RecordStemSelection::fromMask (recordMask_);
    if (root_ == juce::File() || ! engine_.getRecorder().startRecording (folder_, selection, engine_.programLatency(), {}, std::move (prepared)))
        return status (u8 ("无法启动录音，请检查目录写入权限或减少轮数。"), true);
    finishing_ = false;
    recording_ = true;
    status (u8 ("节拍与伴奏只送耳机。提前停止会保留已录部分。"));
    sync();
}

void LayerPanel::stop()
{
    engine_.stopClick();
    engine_.studio().stop();
    if (recording_) finish();
    sync();
}

void LayerPanel::finish()
{
    auto& rec = engine_.getRecorder();
    const bool interrupted = ! rec.isRecording() || engine_.silenced();
    rec.stopRecording();
    recording_ = false;
    const auto frames = rec.capturedFrames();
    const bool fresh = ! draft_.frames;
    const int mask = recordMask_;
    if (rec.hasWriteError() || rec.getDroppedSamples() > 0)
        return status (u8 ("写入失败或丢帧，未拼接。请检查录音目录中的原始文件。"), true);
    if (! frames)
    {
        for (int i = 0; i < Stem::count; ++i) if (mask & (1 << i)) folder_.getChildFile (plan_.file (i)).deleteFile();
        if (fresh) folder_.deleteFile();
        return status (u8 ("尚未进入补录区间，原录音保持不变。"));
    }
    if (! TakeLayer::store (plan_, folder_, mask, first_, last_ - first_, frames, fresh, names_))
        return status (u8 ("录音层保存失败，原始音频保留在录音目录中。"), true);
    if (fresh)
    {
        const auto music = draft_.edit.music;
        for (auto& take : StudioTake::scan (root_))
            if (take.folder == folder_) { draft_ = std::move (take); break; }
        if (! draft_.frames) return status (u8 ("新录音无法读取"), true);
        draft_.edit.music = music;
        if (music.enabled && ! draft_.save()) return status (u8 ("录音已保存，节拍地图写入失败。"), true);
        resetRange (0, draft_.frames);
    }
    filter_.setSelectedId (1, quiet);
    reload();
    if (rows_.empty()) return status (u8 ("找不到已保存的录音层"), true);
    if (interrupted) return status (u8 ("录音中断，已保留可用录音层。"), true);
    if (frames >= plan_.length && (! fresh || frames >= 2 * plan_.length))
    {
        const int index = static_cast<int> (rows_.size()) - 1 - (frames % plan_.length ? 1 : 0);
        if (index >= 0 && rows_[static_cast<size_t> (index)].raw.files[mask & 1 ? 0 : 1].getFileName() == plan_.file (mask & 1 ? 0 : 1))
            return promote (index, first_, last_);
    }
    status (fresh ? u8 ("第一轮已保存为原始录音。可返回工作室或继续录制。")
                  : u8 ("已保留录音层。横向划选波形即可拼接。"));
}

void LayerPanel::promote (int index, Frame first, Frame last)
{
    if (recording_ || job_ || first >= last) return;
    selectRow (index);
    const auto& layer = rows_[static_cast<size_t> (index)];
    if (!(layer.raw.mask & blend().tracks)) return status (u8 ("这层没有所选轨道，请更改联动范围。"), true);
    request_ = Seam { layer, draft_.edit, first, last, blend() };
    renderSeam();
}

void LayerPanel::renderSeam()
{
    engine_.studio().stop();
    engine_.stopClick();
    pending_ = draft_;
    pending_.apply (request_->base);
    job_ = std::make_unique<StudioJob>();
    done_ = false;
    worker_ = std::thread ([this]
    {
        const auto& seam = *request_;
        outcome_ = seam.layer.splice (*job_, pending_, seam.first, seam.last, &rendered_, seam.options);
        done_ = true;
    });
    status (u8 ("正在拼接所选轨道…"));
    sync();
}

void LayerPanel::tick()
{
    auto& rec = engine_.getRecorder();
    if (recording_)
    {
        if (rec.punchDone() || ! rec.isRecording() || rec.hasWriteError() || rec.getDroppedSamples() || engine_.silenced())
            stop();
        else repaint();
    }
    else if (job_ && done_)
    {
        worker_.join();
        job_.reset();
        if (outcome_.wasOk())
        {
            if (undo_.size() >= 40) undo_.erase (undo_.begin());
            undo_.push_back ({ draft_.edit, std::move (current_) });
            current_ = std::move (request_);
            draft_ = std::move (pending_);
            status (u8 ("已拼入草稿 · 横向划选替换片段，双击选整层。试听后点击「应用拼接」保存。"));
        }
        else status (outcome_.getErrorMessage(), true);
        request_.reset();
        sync();
    }
    else if (engine_.clickPlaying())
    {
        if (engine_.silenced() || engine_.showLocked()) stop();
    }
    else if (engine_.studio().playing()) repaint();
    else if (stop_.isEnabled() && ! job_) sync();
}

void LayerPanel::listen (int index)
{
    if (recording_ || job_) return;
    readRange();
    if (last_ <= first_ || first_ < 0 || last_ > draft_.frames)
        return status (u8 ("请检查 A / B 范围"), true);
    engine_.stopClick();
    auto& transport = engine_.studio();
    transport.stop();
    playing_ = index;
    bool ok = false;
    if (index >= 0)
    {
        const auto& layer = rows_[static_cast<size_t> (index)];
        const auto begin = std::max (first_, layer.at), end = std::min (last_, layer.end());
        if (end > begin) ok = transport.play (layer.raw, layer.sourceAt (begin), layer.sourceAt (end), layer.sourceAt (begin), false);
    }
    else
    {
        const auto margin = std::llround (draft_.rate * .5);
        const auto begin = index == -2 ? std::max<Frame> (draft_.edit.start, current_->first - margin) : first_;
        const auto end = index == -2 ? std::min<Frame> (draft_.edit.end, current_->last + margin) : last_;
        ok = transport.play (draft_, begin, end, begin, index == -2);
    }
    if (! ok) status (u8 ("此层在所选范围内没有可试听的音频。"), true);
    sync();
}

void LayerPanel::close (bool accept)
{
    if (recording_ || job_) return;
    stop();
    accepted_ = accept;
    closed_ = true;
}

int LayerPanel::visibleRows() const
{
    return std::clamp (std::min (static_cast<int> (rows_.size()), lanes_.getHeight() / 56), 1, 10);
}

LayerPanel::Rect LayerPanel::row (int index) const
{
    const auto h = lanes_.getHeight() / visibleRows();
    return { lanes_.getX(), lanes_.getY() + (index - page_) * h, lanes_.getWidth(), h };
}

LayerPanel::Rect LayerPanel::wave (int index) const { return row (index).withTrimmedLeft (116).withTrimmedRight (10).reduced (0, 6); }

int LayerPanel::xFor (Frame f) const
{
    const auto area = wave (page_);
    return area.getX() + juce::roundToInt (area.getWidth() * static_cast<double> (std::clamp (f, first_, std::max (first_, last_)) - first_)
                                          / static_cast<double> (std::max<Frame> (1, last_ - first_)));
}

Frame LayerPanel::frameAt (int x) const
{
    const auto area = wave (page_);
    return first_ + std::llround (static_cast<double> (last_ - first_) * (x - area.getX()) / std::max (1, area.getWidth()));
}

void LayerPanel::mouseDown (const juce::MouseEvent& e)
{
    if (recording_ || job_ || ! lanes_.contains (e.getPosition()) || last_ <= first_ || first_ < 0 || last_ > draft_.frames) return;
    for (int i = page_; i < std::min (page_ + visibleRows(), static_cast<int> (rows_.size())); ++i)
    {
        if (! row (i).contains (e.getPosition())) continue;
        selectRow (i);
        if (e.x < wave (i).getX()) return listen (i);
        const auto& layer = rows_[static_cast<size_t> (i)];
        const auto begin = std::max (layer.at, first_), end = std::min (layer.end(), last_);
        if (e.x < xFor (begin) || e.x > xFor (end) || begin >= end) return;
        if (e.getNumberOfClicks() > 1) return promote (i, begin, end);
        drag_ = i;
        const auto f = frameAt (e.x);
        anchor_ = cursor_ = std::clamp (e.mods.isAltDown() ? f : draft_.edit.music.snapped (f, draft_.rate), begin, end);
        repaint();
        return;
    }
}

void LayerPanel::mouseDrag (const juce::MouseEvent& e)
{
    if (drag_ < 0) return;
    const auto& layer = rows_[static_cast<size_t> (drag_)];
    const auto f = frameAt (e.x);
    cursor_ = std::clamp (e.mods.isAltDown() ? f : draft_.edit.music.snapped (f, draft_.rate),
                          std::max (first_, layer.at), std::min (last_, layer.end()));
    repaint();
}

void LayerPanel::mouseUp (const juce::MouseEvent& e)
{
    if (drag_ < 0) return;
    mouseDrag (e);
    int index = std::exchange (drag_, -1);
    if (std::abs (xFor (anchor_) - xFor (cursor_)) >= 2)
        promote (index, std::min (anchor_, cursor_), std::max (anchor_, cursor_));
    repaint();
}

void LayerPanel::resized()
{
    auto area = getLocalBounds().reduced (14, 10);
    auto top = area.removeFromTop (34);
    apply_.setBounds (top.removeFromRight (102).reduced (3, 0));
    back_.setBounds (top.removeFromRight (72).reduced (3, 0));
    fresh_.setBounds (top.removeFromRight (96).reduced (3, 0));
    arm_.setBounds (top.removeFromRight (108).reduced (3, 0));
    post_.setBounds (top.removeFromRight (112).reduced (3, 0));
    pre_.setBounds (top.removeFromRight (112).reduced (3, 0));
    title_ = top;
    area.removeFromTop (10);
    auto line = area.removeFromTop (34);
    line.removeFromLeft (38);
    a_.setBounds (line.removeFromLeft (100));
    line.removeFromLeft (42);
    b_.setBounds (line.removeFromLeft (100));
    line.removeFromLeft (52);
    tempo_.setBounds (line.removeFromLeft (58));
    meter_.setBounds (line.removeFromLeft (82).reduced (4, 0));
    count_.setBounds (line.removeFromLeft (128).reduced (3, 0));
    click_.setBounds (line.removeFromLeft (82).reduced (3, 0));
    level_.setBounds (line.removeFromLeft (105));
    test_.setBounds (line.removeFromLeft (64).reduced (3, 0));
    position_ = line.withTrimmedLeft (6);
    area.removeFromTop (9);
    auto actions = area.removeFromTop (34);
    for (auto* b : { &punch_, &loop_ }) b->setBounds (actions.removeFromLeft (104).reduced (3, 0));
    loops_.setBounds (actions.removeFromLeft (108).reduced (3, 0));
    stop_.setBounds (actions.removeFromLeft (78).reduced (3, 0));
    finishPass_.setBounds (actions.removeFromLeft (102).reduced (3, 0));
    tracks_.setBounds (actions.removeFromLeft (116).reduced (3, 0));
    undoButton_.setBounds (actions.removeFromRight (76).reduced (3, 0));
    for (auto* b : { &seam_, &preview_ }) b->setBounds (actions.removeFromRight (100).reduced (3, 0));
    info_ = area.removeFromBottom (36);
    next_.setBounds (info_.removeFromRight (36).reduced (2, 2));
    pages_ = info_.removeFromRight (88);
    prev_.setBounds (info_.removeFromRight (36).reduced (2, 2));
    auto tools = area.removeFromBottom (40).reduced (0, 4);
    filter_.setBounds (tools.removeFromLeft (98).reduced (3, 0));
    update_.setBounds (tools.removeFromRight (94).reduced (3, 0));
    curve_.setBounds (tools.removeFromRight (96).reduced (3, 0));
    out_.setBounds (tools.removeFromRight (126).reduced (3, 0));
    in_.setBounds (tools.removeFromRight (126).reduced (3, 0));
    tools.removeFromRight (12);
    archive_.setBounds (tools.removeFromRight (60).reduced (3, 0));
    star_.setBounds (tools.removeFromRight (88).reduced (3, 0));
    rename_.setBounds (tools.removeFromRight (62).reduced (3, 0));
    takeName_.setBounds (tools.reduced (3, 0));
    ruler_ = area.removeFromTop (34);
    summary_ = area.removeFromTop (32);
    area.removeFromTop (4);
    lanes_ = area;
    sync();
}

void LayerPanel::paint (juce::Graphics& g)
{
    g.fillAll (kBackground);
    auto label = [&] (Rect area, Str value, juce::Colour color = kTextSecondary, float size = 14.f, bool bold = false)
    {
        g.setColour (color);
        g.setFont (VoxRackLookAndFeel::makeFont (size, bold));
        g.drawFittedText (value, area, juce::Justification::centredLeft, 1, .85f);
    };
    label (title_.withWidth (114), u8 ("分层录音"), kTextPrimary, 22, true);
    label (title_.withTrimmedLeft (114), draft_.frames ? draft_.name : u8 ("新录音  /  干声 + 湿声"));
    for (auto* field : { &a_, &b_, &tempo_ })
        label (field->getBounds().translated (field == &tempo_ ? -44 : -35, 0).withWidth (42),
               field == &tempo_ ? "BPM" : field == &a_ ? u8 ("A 秒") : u8 ("B 秒"));
    label (info_, message_, error_ ? kRecordCrimson : kTextSecondary);
    const auto total = static_cast<int> (rows_.size());
    label (pages_.reduced (6, 0), total ? Str (page_ + 1) + "–" + Str (std::min (total, page_ + visibleRows())) + " / " + Str (total) : u8 ("暂无分层"));
    drawPanel (g, summary_, kPanelElevated);
    label (summary_.reduced (12, 0), u8 ("拼接草稿"), kTextPrimary, 14, true);
    if (first_ < 0 || last_ <= first_) return;
    const int x = xFor (first_), right = xFor (last_);
    const auto& map = draft_.edit.music;
    const bool bars = map.enabled && map.bars && seconds (last_, draft_.rate) <= 86400.;
    label (ruler_.withWidth (110), bars ? u8 ("小节 / 拍") : u8 ("时间  /  秒"), kTextMuted, 13);
    if (bars)
    {
        int previous = -100;
        for (auto tick : map.grid (seconds (first_, draft_.rate), seconds (last_, draft_.rate), map.division,
                                   seconds (last_ - first_, draft_.rate) * 6. / std::max (1, right - x)))
        {
            const int px = xFor (std::llround (tick.time * draft_.rate));
            g.setColour (tick.downbeat ? kAccentCyan : kBorderLight);
            g.fillRect (px, ruler_.getBottom() - (tick.downbeat ? 18 : 8), 1, tick.downbeat ? 18 : 8);
            if (px - previous > 55 && px + 40 < right)
            {
                label (ruler_.withX (px + 3).withWidth (50), Str (tick.bar) + "." + Str (tick.beat), kTextSecondary, 13);
                previous = px;
            }
        }
    }
    else for (int i = 0; i <= 4; ++i)
    {
        auto f = first_ + (last_ - first_) * i / 4;
        label (ruler_.withX (xFor (f) - (i == 4 ? 72 : 0)).withWidth (80), Str (seconds (f, draft_.rate), 3), kTextMuted, 13);
    }
    int summaryTrack = draft_.mask & 1 ? 0 : 1;
    if (current_)
    {
        const int mask = current_->layer.raw.mask & current_->options.tracks;
        for (int i = 0; i < Stem::count; ++i)
            if (mask & (1 << i)) { summaryTrack = i; break; }
    }
    if (draft_.frames)
        for (auto& c : draft_.edit.timeline.clips (summaryTrack, draft_.original()))
        {
            const auto area = summary_.withX (xFor (c.at)).withWidth (xFor (c.end()) - xFor (c.at)).reduced (1, 2);
            if (area.isEmpty()) continue;
            const auto color = c.label.startsWith ("Take ") ? colour (std::max (0, c.label.getTrailingIntValue() - 1)) : kTextMuted;
            drawPanel (g, area, color.withAlpha (.2f));
            label (area.reduced (5, 0), c.label.isEmpty() ? u8 ("原始录音") : c.label, color, 13, true);
        }
    if (! total)
    {
        drawPanel (g, lanes_);
        label (lanes_.reduced (26, 0).translated (0, -18), filter_.getSelectedId() == 1 ? u8 ("每轮录音会在这里显示为独立的波形") : u8 ("当前筛选下没有录音层"), kTextPrimary, 19, true);
        label (lanes_.reduced (26, 0).translated (0, 16), u8 ("单次补录会在 B 点结束。循环录音会回到 A 点继续下一轮，最后一轮完整录音自动进入草稿。"));
    }
    for (int i = page_; i < std::min (page_ + visibleRows(), total); ++i)
    {
        const auto& layer = rows_[static_cast<size_t> (i)];
        auto area = wave (i);
        const auto tint = colour (i);
        drawPanel (g, row (i).reduced (0, 2), i == drag_ || i == selected_ ? kSelected : kPanelSurface);
        label (row (i).reduced (12, 0).withWidth (105), (layer.raw.star ? u8 ("★  ") : u8 ("▶  ")) + layer.raw.name, tint, 15, true);
        const Frame a = std::max (first_, layer.at), b = std::min (last_, layer.end());
        if (a >= b)
        {
            label (area, u8 ("此层位于选区外  ·  ") + Str (seconds (layer.at, draft_.rate), 3) + " – " + Str (seconds (layer.end(), draft_.rate), 3));
            continue;
        }
        area = area.withX (xFor (a)).withWidth (xFor (b) - xFor (a));
        g.setColour (tint.withAlpha (.06f));
        g.fillRect (area);
        g.setColour (tint.withAlpha (.45f));
        g.drawHorizontalLine (area.getCentreY(), static_cast<float> (area.getX()), static_cast<float> (area.getRight()));
        const auto& thumb = thumbs_.at (layer.raw.files[layer.raw.mask & 1 ? 0 : 1].getFileName());
        g.setColour (tint);
        thumb->drawChannel (g, area, seconds (layer.sourceAt (a), layer.raw.rate), seconds (layer.sourceAt (b), layer.raw.rate), 0, 1.f);
        if (drag_ == i)
        {
            g.setColour (tint.withAlpha (.35f));
            g.fillRect (area.withX (xFor (std::min (anchor_, cursor_))).withWidth (std::abs (xFor (anchor_) - xFor (cursor_))));
        }
    }

    Str state = (draft_.mask & 8) ? u8 ("伴奏跟录") : u8 ("人声录制");
    int playhead = -1;
    if (recording_)
    {
        const auto pos = engine_.getRecorder().punchPosition();
        if (pos >= engine_.getRecorder().punchEnd())
        {
            state = plan_.postRoll ? u8 ("后卷回听") : u8 ("收尾");
            playhead = right;
        }
        else if (pos < -plan_.countIn()) state = u8 ("预卷  ") + Str (seconds (-pos, plan_.rate), 1) + " s";
        else if (pos < 0 && plan_.mappedLead >= 0)
        {
            const auto remaining = std::count_if (plan_.clicks.begin(), plan_.clicks.end(), [pos] (auto c) { return c.frame > pos && c.frame < 0; });
            state = u8 ("预备  ") + Str (1 + static_cast<int> (remaining));
        }
        else if (pos < 0) state = u8 ("预备  ") + Str (static_cast<int> (std::ceil (seconds (-pos, plan_.rate) * plan_.bpm / 60)));
        else
        {
            state = u8 ("录音  ") + Str (static_cast<int> (pos / plan_.length) + 1)
                    + (plan_.passes ? " / " + Str (plan_.passes) : u8 (" 轮"));
            playhead = x + static_cast<int> ((right - x) * (pos % plan_.length) / plan_.length);
        }
    }
    else if (engine_.studio().playing())
    {
        auto f = engine_.studio().position();
        if (playing_ >= 0)
        {
            const auto& layer = rows_[static_cast<size_t> (playing_)];
            f = layer.at + std::llround (seconds (f - layer.offset, layer.raw.rate) * draft_.rate);
        }
        playhead = xFor (f);
        state = u8 ("试听  ") + Str (seconds (f, draft_.rate), 2);
    }
    label (position_, state, recording_ ? kRecordCrimson : kAccentCyan, 16, true);
    if (playhead >= 0)
    {
        g.setColour (recording_ ? kRecordCrimson : kTextPrimary);
        g.fillRect (playhead, summary_.getY(), 2, lanes_.getBottom() - summary_.getY());
    }
}
}
