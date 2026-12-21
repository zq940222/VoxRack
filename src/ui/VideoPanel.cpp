#include "ui/VideoPanel.h"

namespace voxrack {
namespace {
using namespace theme;
using Str = juce::String;
using Rect = juce::Rectangle<int>;
constexpr auto quiet = juce::dontSendNotification;
Str timecode (Frame pos, double rate)
{
    const auto ms = std::llround (double (pos) * 1000. / rate);
    auto digits = [] (Frame n, int count) { return Str (n).paddedLeft ('0', count); };
    return digits (ms / 3600000, 2) + ":" + digits (ms / 60000 % 60, 2) + ":" +
           digits (ms / 1000 % 60, 2) + "." + digits (ms % 1000, 3);
}
void label (juce::Graphics& g, Rect box, const Str& str, juce::Colour colour, float size = 14,
            int alignment = juce::Justification::centredLeft)
{
    g.setColour (colour);
    g.setFont (VoxRackLookAndFeel::makeFont (size, size >= 16));
    g.drawFittedText (str, box, alignment, 1);
}
}

VideoPanel::VideoPanel (VoxRackEngine& engine, StudioTake take, File root, Frame cursor)
    : engine_ (engine), transport_ (engine.studio()), draft_ (std::move (take)),
      root_ (root), cursor_ (cursor), fresh_ (! draft_.mask)
{
    setComponentID ("videoPanel");
    setOpaque (true);
    setWantsKeyboardFocus (true);
    setFocusContainerType (FocusContainerType::keyboardFocusContainer);
    if (fresh_) { draft_.rate = 48000; cursor_ = 0; }
    auto button = [this] (Button& b, const char* id, const char* title, auto action, bool toggle = false)
    {
        addAndMakeVisible (b);
        b.setComponentID (id);
        b.setButtonText (u8 (title));
        b.setMouseClickGrabsKeyboardFocus (false);
        b.setClickingTogglesState (toggle);
        b.setColour (Button::buttonOnColourId, kAccentCyan);
        b.onClick = action;
    };
    button (open_, "loadVideo", "导入视频", [this] { choose (Task::import); });
    button (export_, "exportVideo", "导出 MP4", [this] { choose (Task::exportMix); });
    button (apply_, "saveVideo", "应用并返回", [this] { close (true); });
    button (cancel_, "cancelVideo", "取消", [this] { close (false); });
    button (prev_, "prevFrame", "上一帧", [this] { stop(); seek (frame_-1); });
    button (next_, "nextFrame", "下一帧", [this] { stop(); seek (frame_+1); });
    button (play_, "playVideo", "播放", [this] { play(); });
    button (loop_, "loopVideo", "循环", [this] { stop(); }, true);
    button (in_, "videoIn", "设入点", [this] { mark (true); });
    button (out_, "videoOut", "设出点", [this] { mark (false); });
    button (reset_, "videoAll", "全片", [this]
    {
        stop();
        auto& v = *draft_.edit.video;
        v.first = 0;
        v.last = v.frames;
        seek (0);
    });
    button (record_, "recordDub", "录制配音", [this] { record(); });
    button (stop_, "stopDub", "停止", [this] { stop(); });
    button (import_, "loadDub", "导入配音", [this] { choose (Task::voice); });
    button (pre_, "dubPreRoll", "预卷 1 秒", [] {}, true);
    pre_.setToggleState (true, quiet);
    button (mute_, "muteMovie", "原声静音", [this]
    {
        stop();
        int id = draft_.edit.video->guideLane (draft_.edit);
        if (id >= 0)
        {
            draft_.edit.solo &= ~(1 << id);
            draft_.edit.mute ^= 1 << id;
        }
        sync();
    }, true);
    button (muteDub_, "muteDub", "配音静音", [this]
    {
        stop();
        if (lane() >= 0)
        {
            draft_.edit.solo &= ~(1 << lane());
            draft_.edit.mute ^= 1 << lane();
        }
        sync();
    }, true);
    button (earlier_, "dubEarlier", "−1 帧", [this] { nudge (-1, 0); });
    button (later_, "dubLater", "+1 帧", [this] { nudge (1, 0); });
    button (left_, "dubLeft", "−1 ms", [this] { nudge (0, -1); });
    button (right_, "dubRight", "+1 ms", [this] { nudge (0, 1); });
    button (undo_, "resetDub", "对齐入点", [this] { nudge (0, 0); });
    record_.setColour (Button::buttonColourId, kRecordCrimson.darker (.48f));
    apply_.setColour (Button::buttonColourId, kAccentCyanDim);
    play_.setColour (Button::buttonColourId, kSelected);
    addAndMakeVisible (lanes_);
    lanes_.setComponentID ("dubTrack");
    lanes_.setTextWhenNothingSelected (u8 ("暂无配音轨"));
    lanes_.onChange = [this] { sync(); };
    addAndMakeVisible (offset_);
    offset_.setComponentID ("videoStart");
    offset_.setInputRestrictions (10, "0123456789.");
    offset_.setJustification (juce::Justification::centred);
    offset_.onReturnKey = [this] { grabKeyboardFocus(); };
    offset_.onFocusLost = [this]
    {
        if (! draft_.edit.video || busy() || recording_ || closed_) return;
        const auto value = offset_.getText();
        const bool valid = value.containsAnyOf ("0123456789") && value.indexOfChar ('.') == value.lastIndexOfChar ('.');
        const auto pos = valid ? std::llround (draft_.rate * value.getDoubleValue()) : Frame (-1);
        if (pos != draft_.edit.video->at)
        {
            stop();
            if (! VideoTrack::place (draft_, pos)) show (u8 ("视频起点超出范围"), true);
        }
        offset_.setText (Str (double (draft_.edit.video->at) / draft_.rate, 6), false);
        repaint();
    };
    if (auto& v = draft_.edit.video) frame_ = std::clamp (v->frame (cursor, draft_.rate), 0, v->frames-1);
    reload();
}

VideoPanel::~VideoPanel()
{
    transport_.stop();
    if (recording_) engine_.getRecorder().stopRecording();
    if (job_) job_->cancel = true;
    if (worker_.joinable())
    {
        worker_.join();
        if (result_.wasOk() && (task_ == Task::import || task_ == Task::voice || task_ == Task::recorded))
            finish();
    }
    pictures_.close();
    releaseFiles();
}

void VideoPanel::releaseFiles()
{
    for (const auto& file : created_)
    {
        if (accepted_)
        {
            const auto& v = *draft_.edit.video;
            if (file.getFileNameWithoutExtension() == v.asset ("")) continue;
            bool used = false;
            for (const auto& [id, clips] : draft_.edit.timeline.lanes)
                for (const auto& clip : clips) used |= clip.file == file.getFileName();
            if (used) continue;
        }
        file.deleteFile();
    }
    if (fresh_ && ! accepted_ && draft_.folder != File()) draft_.folder.deleteFile();
}

Frame VideoPanel::begin() const { return draft_.edit.video->sample (draft_.edit.video->first, draft_.rate); }
Frame VideoPanel::end() const { return draft_.edit.video->sample (draft_.edit.video->last, draft_.rate); }

void VideoPanel::show (Str value, bool error)
{
    error_ = error;
    message_ = std::move (value);
    sync();
}

void VideoPanel::close (bool save)
{
    if (recording_ || busy()) return;
    stop();
    if (save && (! draft_.edit.video || ! draft_.save())) return show (u8 ("无法保存，请检查工程目录"), true);
    accepted_ = save;
    closed_ = true;
}

void VideoPanel::choose (Task type)
{
    stop();
    const bool saving = type == Task::exportMix;
    const auto title = u8 (saving ? "导出选区" : type == Task::voice ? "导入配音到入点" : "导入视频");
    chooser_ = std::make_unique<juce::FileChooser> (title, saving ? File::getSpecialLocation (File::userMoviesDirectory)
        .getChildFile ("VoxRack.mp4") : File(), saving ? "*.mp4" : type == Task::voice ? "*.wav;*.aif;*.aiff;*.flac" : "*.mov;*.mp4");
    using Browser = juce::FileBrowserComponent;
    chooser_->launchAsync (saving ? Browser::saveMode | Browser::warnAboutOverwriting : Browser::openMode | Browser::canSelectFiles,
        [self = SafePointer<VideoPanel> (this), type, saving] (const auto& dialog)
        {
            auto file = dialog.getResult();
            if (! self || self->closed() || file == File()) return;
            if (saving && file.getFileExtension().isEmpty())
            {
                file = file.withFileExtension ("mp4");
                if (file.exists()) return self->show (u8 ("文件已存在，请输入完整文件名确认覆盖"), true);
            }
            self->start (type, file);
        });
}

void VideoPanel::loadMovie (const File& file) { start (Task::import, file); }
void VideoPanel::loadVoice (const File& file) { start (Task::voice, file); }
void VideoPanel::exportMovie (const File& file) { start (Task::exportMix, file); }

void VideoPanel::start (Task task, File file)
{
    if (busy() || recording_ || closed_ || (task != Task::import && ! draft_.edit.video)) return;
    stop();
    if (fresh_ && draft_.folder == File())
    {
        if (root_ == File()) return show (u8 ("请先选择录音库"), true);
        auto dir = root_.getChildFile (juce::Time::getCurrentTime().formatted ("%Y-%m-%d_%H-%M-%S") + "_Video_" + juce::Uuid().toString().substring (0, 8));
        if (dir.exists() || dir.createDirectory().failed()) return show (u8 ("无法创建视频工程目录"), true);
        draft_.folder = dir;
    }
    task_ = task;
    file_ = file;
    pending_ = draft_;
    done_ = false;
    job_ = std::make_unique<StudioJob>();
    show (u8 (task == Task::import ? "正在复制原片并生成逐帧预览" : task == Task::exportMix ? "正在混音并合成 MP4"
        : task == Task::prepare ? "正在准备耳机参考音" : "正在写入独立配音轨"));
    const Frame a = task == Task::import ? (draft_.edit.video ? draft_.edit.video->at : cursor_) : begin();
    const Frame b = task == Task::import ? 0 : end();
    worker_ = std::thread ([this, a, b]
    {
        if (task_ == Task::import) result_ = job_->importVideo (pending_, file_, a);
        else if (task_ == Task::exportMix) result_ = job_->exportVideo (pending_, file_);
        else if (task_ == Task::prepare)
            result_ = TakeLayer::prepareGuide (*plan_, pending_, a, b, true, &job_->cancel)
                ? juce::Result::ok() : juce::Result::fail (u8 ("无法读取耳机参考音"));
        else result_ = job_->addDub (pending_, file_, a, task_ == Task::recorded ? captured_ : b-a, added_);
        done_ = true;
    });
}

void VideoPanel::finish()
{
    if (worker_.joinable()) worker_.join();
    const bool cancelled = job_->cancel;
    job_.reset();
    if (result_.failed() || (task_ == Task::prepare && cancelled))
    {
        plan_.reset();
        return show (cancelled ? u8 ("任务已取消") : result_.getErrorMessage(), ! cancelled);
    }
    if (task_ == Task::exportMix) return show (u8 ("已导出并校验音画时长 · ") + file_.getFileName());
    if (task_ == Task::prepare)
    {
        if (! readyToRecord()) { plan_.reset(); return show (u8 ("请检查音频设备或录音状态"), true); }
        const auto rawFile = draft_.folder.getChildFile (plan_->file (0));
        if (rawFile.exists() || rawFile.isSymbolicLink()
            || ! engine_.getRecorder().startRecording (draft_.folder, RecordStemSelection::fromMask (1),
                                                      engine_.programLatency(), {}, std::move (plan_)))
            return show (u8 ("无法启动录音，请检查设备与目录权限"), true);
        file_ = rawFile;
        recording_ = true;
        return show (u8 ("正在配音 · 参考混音只送耳机 · 到出点自动停止"));
    }
    draft_ = std::move (pending_);
    if (task_ == Task::import)
    {
        const auto& v = *draft_.edit.video;
        if (fresh_) draft_.name = v.title;
        for (auto suffix : { ".mov", ".mjpg", ".idx" }) created_.push_back (draft_.folder.getChildFile (v.asset (suffix)));
        created_.push_back (draft_.folder.getChildFile (v.guide()));
        frame_ = 0;
        show (u8 (v.hasAudio ? "视频原声已放入独立音轨" : "无声视频 · 可以录制或导入配音"));
    }
    else
    {
        created_.push_back (draft_.folder.getChildFile (draft_.edit.timeline.lanes.at (added_).front().file));
        if (task_ == Task::recorded) file_.deleteFile();
        frame_ = draft_.edit.video->first;
        show (u8 ("配音已放入独立音轨 · 可逐帧或按毫秒调整起点"));
    }
    reload();
}

void VideoPanel::reload()
{
    lanes_.clear (quiet);
    pictures_.close();
    if (const auto& v = draft_.edit.video)
    {
        offset_.setText (Str (double (v->at)/draft_.rate, 6), false);
        for (const auto& [id, clips] : draft_.edit.timeline.lanes)
            if (id >= StudioLane::firstTrack && clips.size() == 1 && clips.front().label == u8 ("配音"))
                lanes_.addItem (draft_.edit.strips.at (id).name, id + 1);
        if (lanes_.getNumItems() > 0)
            lanes_.setSelectedId (added_ >= 0 ? added_+1 : lanes_.getItemId (lanes_.getNumItems()-1), quiet);
        if (! pictures_.open (draft_.folder, *v)) show (u8 ("预览文件缺失或损坏，请重新导入视频"), true);
        for (size_t i = 0; i < film_.size(); ++i) film_[i] = pictures_.read (int (i) * v->frames / int (film_.size()));
        seek (frame_);
    }
    else if (VideoTrack::tool ("ffmpeg") == File() || VideoTrack::tool ("ffprobe") == File())
        show (u8 ("请将 FFmpeg 和 FFprobe 放在程序目录或系统 PATH 中，再导入视频"), true);
    sync();
}

void VideoPanel::sync()
{
    const bool ready = ! busy() && ! recording_;
    const bool loaded = bool (draft_.edit.video);
    for (auto* child : getChildren()) child->setEnabled (loaded && ready);
    open_.setEnabled (ready);
    open_.setButtonText (u8 (loaded ? "替换视频" : "导入视频"));
    cancel_.setEnabled (ready);
    stop_.setEnabled (busy() || recording_ || playing_);
    stop_.setButtonText (u8 (busy() ? "取消任务" : "停止"));
    play_.setButtonText (u8 (playing_ ? "暂停" : "播放"));
    int guide = loaded ? draft_.edit.video->guideLane (draft_.edit) : -1;
    mute_.setEnabled (ready && guide >= 0 && draft_.edit.video->hasAudio);
    mute_.setToggleState (guide >= 0 && (draft_.edit.mute & (1 << guide)), quiet);
    muteDub_.setToggleState (lane() >= 0 && (draft_.edit.mute & (1 << lane())), quiet);
    for (auto* b : { &muteDub_, &earlier_, &later_, &left_, &right_, &undo_ }) b->setEnabled (ready && lane() >= 0);
    repaint();
}

void VideoPanel::seek (int index)
{
    if (! draft_.edit.video) return;
    frame_ = std::clamp (index, 0, draft_.edit.video->frames-1);
    picture_ = pictures_.read (frame_);
    repaint();
}

void VideoPanel::mark (bool in)
{
    stop();
    auto& v = *draft_.edit.video;
    if (in) { v.first = frame_; v.last = std::max (v.last, frame_+1); }
    else { v.last = frame_+1; v.first = std::min (v.first, frame_); }
    show (u8 ("入点至出点用于循环、录制、导入配音和视频导出，包含出点所在帧"));
}

void VideoPanel::nudge (int steps, int ms)
{
    if (lane() < 0) return;
    stop();
    auto edit = draft_.edit;
    const auto& v = *edit.video;
    auto& clip = edit.timeline.lanes.at (lane()).front();
    // Move between rounded absolute boundaries. Repeatedly adding a rounded
    // frame duration drifts at fractional rates and loses the fine offset.
    Frame pos = begin();
    if (steps)
    {
        const int nearest = juce::roundToInt (double (clip.at - v.at) * v.num / (draft_.rate * v.den));
        pos = clip.at + v.sample (nearest + steps, draft_.rate) - v.sample (nearest, draft_.rate);
    }
    else if (ms)
    {
        const double unit = draft_.rate / 1000.;
        const auto nearest = std::round (double (clip.at - begin()) / unit);
        pos = clip.at + std::llround ((nearest+ms) * unit) - std::llround (nearest * unit);
    }
    if (pos < 0 || pos >= v.sample (v.frames, draft_.rate)) return show (u8 ("配音起点超出时间线"), true);
    clip.at = pos;
    edit.strips.at (lane()).thaw();
    draft_.apply (std::move (edit));
    show (u8 ("已调整配音位置 · 导出时仅保留选区内的声音"));
}

bool VideoPanel::readyToRecord() const
{
    return (! deviceReady || deviceReady()) && ! engine_.calibrating() && ! engine_.showLocked()
        && ! engine_.silenced() && ! engine_.getRecorder().isRecording() && ! engine_.getBackingTrackPlayer().isPlaying();
}

void VideoPanel::record()
{
    if (! readyToRecord()) return show (u8 ("请确认输入设备已连接，停止伴奏或录音并解除静音和演出锁"), true);
    auto check = draft_.edit;
    if (check.addTrack ("Dub") < 0) return show (u8 ("请先在轨道混音台腾出一条空轨"), true);
    const double seconds = double (end()-begin()) / draft_.rate;
    if (seconds > 120.) return show (u8 ("单次配音最长 120 秒，请缩短入点至出点的区间"), true);
    captureRate_ = engine_.getCurrentSampleRate();
    if (! (captureRate_ >= 8000 && captureRate_ <= 192000)) return show (u8 ("设备采样率无效"), true);
    plan_ = std::make_unique<PunchPlan>();
    plan_->rate = captureRate_;
    plan_->length = juce::roundToInt (seconds * captureRate_);
    plan_->bars = 0;
    plan_->metronome = false;
    plan_->preRoll = pre_.getToggleState() ? juce::roundToInt (captureRate_) : 0;
    start (Task::prepare, {});
}

void VideoPanel::play()
{
    if (playing_) return stop();
    const auto& v = *draft_.edit.video;
    auto source = draft_;
    source.edit.start = begin();
    source.edit.end = end();
    auto from = frame_ < v.first || frame_ >= v.last-1 ? begin() : v.sample (frame_, draft_.rate);
    if (! transport_.play (source, begin(), end(), from, loop_.getToggleState()))
        return show (u8 ("无法播放，请检查音轨文件、静音和独听设置"), true);
    playing_ = true;
    show ({});
}

void VideoPanel::stop()
{
    if (busy()) { job_->cancel = true; return; }
    transport_.stop();
    playing_ = false;
    if (recording_)
    {
        recording_ = false;
        auto& rec = engine_.getRecorder();
        rec.stopRecording();
        if (rec.hasWriteError() || rec.getDroppedSamples() > 0)
            return show (u8 ("配音写入失败或丢帧，原始文件保留在录音目录"), true);
        captured_ = std::min (end()-begin(), std::llround (double (rec.capturedFrames()) * draft_.rate / captureRate_));
        if (captured_ <= 0)
        {
            file_.deleteFile();
            return show (u8 ("尚未进入配音区间"));
        }
        start (Task::recorded, file_);
    }
    sync();
}

void VideoPanel::suspend()
{
    if (playing_ || recording_ || (busy() && task_ == Task::prepare)) stop();
}

void VideoPanel::tick()
{
    if (busy())
    {
        if (done_) finish();
        else repaint (status_);
        return;
    }
    if (! playing_ && ! recording_) return;
    Frame pos = transport_.position();
    if (recording_)
    {
        auto& rec = engine_.getRecorder();
        if (rec.punchDone() || ! rec.isRecording() || rec.hasWriteError() || rec.getDroppedSamples() || engine_.silenced()) return stop();
        pos = begin() + std::llround (double (rec.punchPosition()) * draft_.rate / captureRate_);
        repaint (status_);
    }
    else if (! transport_.playing())
    {
        seek (draft_.edit.video->last - 1);
        stop();
        if (transport_.failed()) show (u8 ("音频播放中断"), true);
        return;
    }
    const auto& v = *draft_.edit.video;
    const int index = std::clamp (v.frame (pos, draft_.rate), 0, v.last-1);
    if (frame_ != index) seek (index);
}

bool VideoPanel::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey) { if (playing_ || busy() || recording_) stop(); else close (false); }
    else if (! busy() && draft_.edit.video)
    {
        if (key == juce::KeyPress::spaceKey) { if (recording_) stop(); else play(); }
        else if (! recording_)
        {
            if (key == juce::KeyPress::leftKey) { stop(); seek (frame_-1); }
            if (key == juce::KeyPress::rightKey) { stop(); seek (frame_+1); }
            if (key.getKeyCode() == 'I') mark (true);
            if (key.getKeyCode() == 'O') mark (false);
        }
    }
    return true;
}

void VideoPanel::mouseDown (const juce::MouseEvent& e)
{
    if (busy() || recording_ || ! draft_.edit.video || ! strip_.contains (e.getPosition())) return;
    stop();
    if (isShowing()) grabKeyboardFocus();
    mouseDrag (e);
}

void VideoPanel::mouseDrag (const juce::MouseEvent& e)
{
    if (busy() || recording_ || ! draft_.edit.video || ! strip_.contains (e.getMouseDownPosition())) return;
    seek (int (double (e.x - strip_.getX()) * draft_.edit.video->frames / std::max (1, strip_.getWidth())));
}

void VideoPanel::resized()
{
    auto r = getLocalBounds().reduced (14, 10);
    auto header = r.removeFromTop (34);
    header.removeFromLeft (164);
    open_.setBounds (header.removeFromLeft (100));
    apply_.setBounds (header.removeFromRight (118));
    cancel_.setBounds (header.removeFromRight (84).reduced (6, 0));
    export_.setBounds (header.removeFromRight (122).reduced (6, 0));
    info_ = header.reduced (12, 0);
    r.removeFromTop (10);
    status_ = r.removeFromBottom (26);
    auto controls = r.removeFromBottom (40).reduced (0, 3);
    auto row = [] (Rect area, std::initializer_list<juce::Component*> items)
    {
        int count = int (items.size());
        for (auto* item : items) item->setBounds (area.removeFromLeft (area.getWidth()/count--).reduced (2, 1));
    };
    row (controls.removeFromLeft (controls.getWidth()*4/10), { &prev_, &play_, &next_, &loop_ });
    row (controls.removeFromRight (240), { &record_, &stop_ });
    row (controls.reduced (12, 0), { &in_, &out_, &reset_ });
    voice_ = r.removeFromBottom (22);
    strip_ = r.removeFromBottom (std::clamp (getHeight()/8, 52, 102)).reduced (0, 4);
    timing_ = r.removeFromBottom (30);
    auto side = r.removeFromRight (std::clamp (getWidth()/3, 328, 410)).withTrimmedLeft (12);
    screen_ = r;
    const int h = std::clamp (side.getHeight()/7, 30, 44);
    auto first = side.removeFromTop (h);
    offset_.setBounds (first.removeFromRight (144).reduced (2, 4));
    row (side.removeFromTop (h), { &mute_, &pre_ });
    side.removeFromTop (5);
    row (side.removeFromTop (h), { &import_, &muteDub_ });
    lanes_.setBounds (side.removeFromTop (h).reduced (2, 3));
    syncLabel_ = side.removeFromTop (h);
    row (side.removeFromTop (h), { &earlier_, &left_, &right_, &later_ });
    undo_.setBounds (side.removeFromTop (h-5).reduced (2, 1));
}

void VideoPanel::paint (juce::Graphics& g)
{
    g.fillAll (kBackground);
    label (g, { 16, 10, 160, 34 }, u8 ("视频轨与配音"), kTextPrimary, 20);
    label (g, { syncLabel_.getX()+3, offset_.getY(), 152, offset_.getHeight() }, u8 ("视频起点  /  秒"), kTextSecondary);
    drawPanel (g, screen_, juce::Colours::black);
    drawPanel (g, strip_, kControlBg);
    drawPanel (g, voice_.reduced (0, 2), kPanelSurface);
    auto status = message_.isEmpty() ? u8 ("拖动胶片定位 · ← → 逐帧 · I / O 设置入点和出点 · 空格播放或暂停") : message_;
    if (busy()) status += "   " + Str (juce::roundToInt (job_->progress.load() * 100)) + "%";
    if (recording_)
    {
        const auto pos = engine_.getRecorder().punchPosition();
        status = pos < 0 ? u8 ("预卷倒计时  ") + Str (-double (pos)/captureRate_, 1) + " s" : status;
    }
    label (g, status_, status, error_ ? kWarningAmber : recording_ ? kRecordCrimson : kTextMuted, 13);
    if (! draft_.edit.video)
    {
        label (g, screen_, u8 ("导入 MP4 或 MOV 开始配音"), kAccentCyan, 19, juce::Justification::centred);
        label (g, screen_.translated (0, 34), u8 ("画面和原声会复制到工程 · 最长 30 分钟"), kTextMuted, 14, juce::Justification::centred);
        return;
    }
    const auto& v = *draft_.edit.video;
    const auto rate = draft_.rate;
    label (g, info_, v.title + "   ·   " + Str (double (v.num)/v.den, 3) + " fps", kTextSecondary);
    if (picture_.isValid()) g.drawImageWithin (picture_, screen_.getX(), screen_.getY(), screen_.getWidth(), screen_.getHeight(),
                                               juce::RectanglePlacement::centred);
    const auto pos = v.sample (frame_, rate);
    label (g, timing_, timecode (pos, rate) + u8 ("    ·    第 ") + Str (frame_+1) + " / " + Str (v.frames) + u8 (" 帧"), kAccentCyan, 16);
    label (g, timing_.withTrimmedLeft (340), u8 ("选区  ") + timecode (begin(), rate) + "   –   " + timecode (end(), rate)
        + "     " + Str (double (end()-begin()) / rate, 3) + " s", kTextSecondary, 14, juce::Justification::centredRight);
    for (int i = 0; i < int (film_.size()); ++i)
    {
        const int x = strip_.getX() + i*strip_.getWidth()/int (film_.size());
        const auto w = strip_.getX() + (i+1)*strip_.getWidth()/int (film_.size()) - x;
        auto box = Rect (x, strip_.getY(), w-1, strip_.getHeight());
        if (film_[size_t (i)].isValid())
        {
            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (box);
            g.drawImageWithin (film_[size_t (i)], x, box.getY(), box.getWidth(), box.getHeight(),
                               juce::RectanglePlacement::centred | juce::RectanglePlacement::fillDestination);
        }
    }
    auto x = [&] (int f) { return strip_.getX() + juce::roundToInt (double (strip_.getWidth()) * f / v.frames); };
    g.setColour (kBackground.withAlpha (.76f));
    g.fillRect (strip_.withRight (x (v.first)));
    g.fillRect (strip_.withLeft (x (v.last)));
    g.setColour (kAccentCyan);
    g.drawRect (strip_.withLeft (x (v.first)).withRight (x (v.last)), 2);
    if (lane() >= 0)
    {
        const auto& clip = draft_.edit.timeline.lanes.at (lane()).front();
        auto bar = voice_.reduced (0, 3).withLeft (x (std::max (0, v.frame (clip.at, rate))))
                                       .withRight (x (v.frame (clip.end(), rate)));
        drawPanel (g, bar, muteDub_.getToggleState() ? kBorder : kAccentViolet.withAlpha (.62f));
        label (g, syncLabel_.reduced (3, 0), u8 ("配音起点  ") + timecode (clip.at, rate) + "    " +
            (clip.at >= begin() ? "+" : "") + Str (double (clip.at-begin()) * 1000./rate, 1) + " ms", kAccentViolet);
    }
    else label (g, syncLabel_, u8 ("录制或导入后可微调配音起点"), kTextMuted);
    g.setColour (recording_ ? kRecordCrimson : kWarningAmber);
    g.fillRect (x (frame_), strip_.getY()-3, 3, voice_.getBottom()-strip_.getY()+3);
}
}
