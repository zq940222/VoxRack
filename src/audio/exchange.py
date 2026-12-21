"""Offline DAWproject / embedded PCM AAF adapter. All paths except the
selected project refer to a private, per-job staging directory."""
import bisect
import json
import math
import shutil
import sys
import xml.etree.ElementTree as ET
import zipfile
from pathlib import Path

PPQ = 480
MAX_MEDIA = 8 * 1024**3


class Invalid(ValueError):
    pass


def require(condition, message):
    if not condition:
        raise Invalid(message)


def child(parent, tag, **attrs):
    return ET.SubElement(parent, tag, {k: str(v) for k, v in attrs.items()})


def boolean(b):
    return "true" if b else "false"


def write_daw(file, work, data):
    rate, music = data["rate"], data["music"]
    root = ET.Element("Project", version="1.0")
    child(root, "Application", name="VoxRack", version=data["version"])
    transport = child(root, "Transport")
    _, bpm, num, den = music["points"][0]
    child(transport, "Tempo", id="tempo", unit="bpm", value=bpm)
    child(transport, "TimeSignature", id="meter", numerator=num, denominator=den)
    structure = child(root, "Structure")
    arr = child(root, "Arrangement", id="arrangement")
    lanes = child(arr, "Lanes", timeUnit="seconds")
    for i, track in enumerate(data["tracks"]):
        tid = "track%d" % i
        notes = track.get("notes")
        lane = child(structure, "Track", id=tid, name=track["name"],
                     contentType="notes" if notes else "audio", loaded="true")
        channel = child(lane, "Channel", id="channel%d" % i, role="regular",
                        audioChannels=2, destination="master", solo=boolean(track["solo"]))
        child(channel, "Mute", value=boolean(track["mute"]))
        child(channel, "Pan", unit="normalized", value=(track["pan"]+100)/200, min=0, max=1)
        db = track["gain"]
        child(channel, "Volume", unit="linear", value=10**(db/20) if db > -60 else 0)
        clips = child(child(lanes, "Lanes", track=tid), "Clips")
        if notes:
            clip = child(clips, "Clip", time=music["first"], duration=track["duration"],
                         playStart=0, contentTimeUnit="beats")
            group = child(clip, "Notes", timeUnit="beats")
            for tick, length, key, vel, channel in notes:
                child(group, "Note", time=tick/PPQ, duration=length/PPQ, key=key,
                      vel=vel/127, channel=channel-1)
        for c in track["clips"]:
            clip = child(clips, "Clip", time=c["at"]/rate, duration=c["length"]/rate,
                         name=c["label"], playStart=c["offset"]/rate, contentTimeUnit="seconds",
                         fadeTimeUnit="seconds", fadeInTime=c["fadeIn"]/rate, fadeOutTime=c["fadeOut"]/rate)
            item = data["media"][c["media"]]
            audio = child(clip, "Audio", channels=item["channels"], duration=item["length"]/rate,
                          sampleRate=rate, timeUnit="seconds")
            child(audio, "File", path="audio/%d.wav" % c["media"], external="false")
    master = child(structure, "Track", id="output", name="Master", contentType="audio")
    child(master, "Channel", id="master", role="master", audioChannels=2)
    if music["sections"]:
        markers = child(arr, "Markers", timeUnit="seconds")
        for time, name in music["sections"]:
            child(markers, "Marker", time=time, name=name)
    if len(music["points"]) > 1 or music["first"]:
        tempos = child(arr, "TempoAutomation", timeUnit="seconds", unit="bpm")
        child(tempos, "Target", parameter="tempo")
        meters = child(arr, "TimeSignatureAutomation", timeUnit="seconds")
        child(meters, "Target", parameter="meter")
        for time, (_, bpm, num, den) in zip(data["times"], music["points"]):
            child(tempos, "RealPoint", time=time, value=bpm, interpolation="hold")
            child(meters, "TimeSignaturePoint", time=time, numerator=num, denominator=den)
    meta = ET.Element("MetaData")
    child(meta, "Title").text = data["title"]
    with zipfile.ZipFile(file, "w") as z:
        for name, xml in (("project.xml", root), ("metadata.xml", meta)):
            raw = ET.tostring(xml, encoding="utf-8", xml_declaration=True)
            ET.fromstring(raw)
            z.writestr(name, raw, zipfile.ZIP_DEFLATED)
        for i in range(len(data["media"])):
            z.write(work / ("%d.wav" % i), "audio/%d.wav" % i)


def attr(node, name, fallback):
    return fallback if node is None else node.get(name, fallback)


class Clock:
    """Convert absolute endpoints, preserving sample accuracy across tempo steps."""
    def __init__(self, root, arr):
        bpm = float(attr(root.find("Transport/Tempo"), "value", 120))
        meter = root.find("Transport/TimeSignature")
        num, den = int(attr(meter, "numerator", 4)), int(attr(meter, "denominator", 4))
        changes = {}
        units = set()
        for tag in ("TempoAutomation", "TimeSignatureAutomation"):
            lane = arr.find(tag)
            if lane is None:
                continue
            unit = lane.get("timeUnit", "beats")
            units.add(unit)
            for p in lane:
                if p.tag == "Target":
                    continue
                require(p.tag in ("RealPoint", "TimeSignaturePoint") and
                        p.get("interpolation", "hold") == "hold", "仅支持阶梯式速度变化")
                changes.setdefault(float(p.attrib["time"]), []).append(p)
        require(len(units) <= 1 and len(changes) <= 1024, "速度与拍号时间单位不一致或事件过多")
        require(40 <= bpm <= 240 and 1 <= num <= 16 and den in (2, 4, 8, 16), "速度或拍号超出范围")
        first = 0
        if changes and units == {"seconds"} and attr(root.find("Application"), "name", "") == "VoxRack":
            first = min(changes)
        changes.setdefault(first, [])
        self.beats, self.times, self.bpms = [], [], []
        points = []
        beat, sec, bar = 0, first, 1
        for time, events in sorted(changes.items()):
            delta = (time-sec)*bpm/60 if "seconds" in units else time-beat
            bars = delta*den/(4*num)
            require(abs(bars-round(bars)) < 1e-5 and delta >= 0, "速度与拍号变化须位于小节起点")
            sec += delta * 60/bpm
            beat += delta
            bar += round(bars)
            for p in events:
                if p.tag == "RealPoint":
                    bpm = float(p.attrib["value"])
                else:
                    num, den = int(p.attrib["numerator"]), int(p.attrib["denominator"])
            require(40 <= bpm <= 240 and 1 <= num <= 16 and den in (2, 4, 8, 16), "速度或拍号超出范围")
            self.beats.append(beat)
            self.times.append(sec)
            self.bpms.append(bpm)
            points.append([bar, bpm, num, den])
        sections = []
        markers = arr.find("Markers")
        if markers is not None:
            for mark in markers.findall("Marker"):
                sections.append([self.seconds(markers.get("timeUnit", "beats"), float(mark.attrib["time"])),
                                 mark.get("name") or "Marker"])
        self.music = dict(points=points, sections=sections, first=first, enabled=True,
                          snap=True, bars=True, division=1)

    def seconds(self, unit, value):
        if unit == "seconds":
            return value
        require(unit == "beats", "未知的时间单位")
        i = max(0, bisect.bisect_right(self.beats, value)-1)
        return self.times[i] + (value-self.beats[i])*60/self.bpms[i]

    def beat(self, sec):
        i = max(0, bisect.bisect_right(self.times, sec)-1)
        return self.beats[i] + (sec-self.times[i])*self.bpms[i]/60

    def shift(self, sec, unit, amount):
        return sec+amount if unit == "seconds" else self.seconds(unit, self.beat(sec)+amount)


def read_xml(z):
    entries = z.infolist()
    require(len(entries) <= 20000 and sum(i.file_size for i in entries) <= MAX_MEDIA, "工程包过大")
    names = set()
    for i in entries:
        name = i.filename
        require(name not in names and not name.startswith("/") and "\\" not in name and
                ":" not in name and ".." not in name.split("/"), "工程包包含无效路径或重复文件")
        names.add(name)
    require(z.getinfo("project.xml").file_size <= 16*1024**2, "工程清单过大")
    raw = z.read("project.xml").decode("utf-8-sig")
    require("<!DOCTYPE" not in raw and "<!ENTITY" not in raw and "\0" not in raw, "不支持 DTD 或实体")
    root = ET.fromstring(raw)
    require(root.tag == "Project" and root.get("version") == "1.0", "仅支持 DAWproject 1.0")
    ids = set()
    stack = [(root, 0)]
    while stack:
        node, depth = stack.pop()
        require(depth < 48, "工程嵌套过深")
        if "id" in node.attrib:
            key = node.attrib["id"]
            require(key not in ids, "工程中存在重复 ID")
            ids.add(key)
        stack.extend((x, depth+1) for x in node)
    return root, names


def read_daw(file, work):
    with zipfile.ZipFile(file) as z:
        root, names = read_xml(z)
        arr = root.find("Arrangement")
        require(arr is not None, "工程缺少编曲时间线")
        clock = Clock(root, arr)
        rates = {int(a.attrib["sampleRate"]) for a in arr.iter("Audio") if "sampleRate" in a.attrib}
        require(len(rates) <= 1, "请先在源工程中统一音频采样率")
        rate = next(iter(rates), 48000)
        media, tracks = {}, {}
        for t in root.findall("Structure//Track"):
            if "id" not in t.attrib:
                continue
            chan = t.find("Channel")
            vol = float(attr(t.find("Channel/Volume"), "value", 1))
            pan = float(attr(t.find("Channel/Pan"), "value", .5))
            tracks[t.attrib["id"]] = dict(name=t.get("name", ""), clips=[], notes=[],
                gain=20*math.log10(vol) if vol > 0 else -60, pan=round(pan*200-100),
                mute=attr(t.find("Channel/Mute"), "value", "") in ("true", "1"),
                solo=attr(chan, "solo", "") in ("true", "1"))

        def audio_index(audio):
            ref = audio.find("File")
            require(ref is not None and ref.get("external", "false") in ("false", "0"),
                    "不支持外链，请在源工程中嵌入 WAV")
            path = ref.attrib["path"]
            require(path.lower().endswith(".wav") and path in names, "缺少内嵌 WAV 音频")
            if path not in media:
                index = media[path] = len(media)
                with z.open(path) as src, (work / ("%d.wav" % index)).open("wb") as dst:
                    shutil.copyfileobj(src, dst, 1024**2)
            return media[path]

        def visit(group, tid=None, unit="beats", origin=None, window=None):
            unit, tid = group.get("timeUnit", unit), group.get("track", tid)
            for c in group:
                if c.tag in ("Lanes", "Clips"):
                    visit(c, tid, unit, origin, window)
                    continue
                if c.tag == "Points":
                    continue
                require(c.tag == "Clip" and tid in tracks, "不支持该时间线结构，请先合并片段")
                if c.get("enable") in ("false", "0"):
                    continue
                require("reference" not in c.attrib, "请先在源工程展开引用片段")
                tr = tracks[tid]
                pos = float(c.attrib["time"])
                start = clock.seconds(unit, pos) if origin is None else clock.shift(origin, unit, pos)
                content = c.get("contentTimeUnit", unit)
                skip = float(c.get("playStart", 0))
                inside = clock.shift(start, content, -skip)
                ends = []
                if "duration" in c.attrib:
                    ends.append(clock.shift(start, unit, float(c.attrib["duration"])))
                if "playStop" in c.attrib:
                    ends.append(clock.shift(inside, content, float(c.attrib["playStop"])))
                require(ends and min(ends) > start, "片段缺少有效时长或结束位置")
                end = min(ends)
                if "loopStart" in c.attrib or "loopEnd" in c.attrib:
                    require("loopEnd" in c.attrib and
                            clock.shift(inside, content, float(c.attrib["loopEnd"])) >= end-1e-8,
                            "请先在源工程展开循环片段")
                fade = c.get("fadeTimeUnit", unit)
                a = clock.shift(start, fade, float(c.get("fadeInTime", 0)))
                b = clock.shift(end, fade, -float(c.get("fadeOutTime", 0)))
                require(a >= start-1e-8 and b <= end+1e-8, "请先合并交叉淡化片段")
                if window:
                    start, end = max(start, window[0]), min(end, window[1])
                    if end <= start:
                        continue
                require(0 <= start < end <= 86400, "片段超出 24 小时时间线")
                audio, notes, nested = c.find("Audio"), c.find("Notes"), c.find("Clips")
                require(len(tr["clips"]) < 4096 and len(tr["notes"]) <= 16384, "轨道超出片段或音符上限")
                if nested is not None:
                    require(a <= start+1e-8 and b >= end-1e-8, "请先合并带有外层淡化的嵌套片段")
                    visit(nested, tid, content, inside, (start, end))
                elif audio is not None:
                    tr["clips"].append(dict(at=round(start*rate), offset=round((start-inside)*rate),
                        length=round(end*rate)-round(start*rate), label=c.get("name", ""),
                        fadeIn=max(0, round((a-start)*rate)), fadeOut=max(0, round((end-b)*rate)),
                        media=audio_index(audio)))
                elif notes is not None:
                    for n in notes.findall("Note"):
                        require(len(tr["notes"]) < 16384, "单轨音符超过 16384 个")
                        u = notes.get("timeUnit", content)
                        left = clock.shift(inside, u, float(n.attrib["time"]))
                        right = clock.shift(left, u, float(n.attrib["duration"]))
                        if right <= start or left >= end:
                            continue
                        tick = round(clock.beat(max(start, left))*PPQ)
                        duration = round(clock.beat(min(end, right))*PPQ)-tick
                        tr["notes"].append([tick, max(1, duration), int(n.attrib["key"]),
                                            max(1, round(float(n.get("vel", 1))*127)), int(n.get("channel", 0))+1])
                else:
                    raise Invalid("请先将变速或视频片段合并为普通音频")
        for lane in arr.findall("Lanes"):
            visit(lane)
        active = [t for t in tracks.values() if t["clips"] or t["notes"]]
        for t in active:
            t["clips"].sort(key=lambda x: x["at"])
        return dict(rate=rate, music=clock.music, tracks=active)


def write_aaf(file, work, data):
    import aaf2
    rate = data["rate"]
    with aaf2.open(str(file), "w") as f:
        comp = f.create.CompositionMob(data["title"])
        comp.usage = "Usage_TopLevel"
        f.content.mobs.append(comp)
        sources = {}
        for t in data["tracks"]:
            slot = comp.create_sound_slot(rate)
            slot.name = t["name"]
            sequence = slot.segment
            pos = 0
            for c in t["clips"]:
                index = c["media"]
                if index not in sources:
                    master = f.create.MasterMob(c["label"] or t["name"])
                    f.content.mobs.append(master)
                    source = master.import_audio_essence(str(work / ("%d.wav" % index)), edit_rate=rate)
                    sources[index] = master, source.slot_id
                master, sid = sources[index]
                if c["at"] > pos:
                    sequence.components.append(f.create.Filler("sound", length=c["at"]-pos))
                sequence.components.append(master.create_source_clip(sid, start=c["offset"], length=c["length"]))
                pos = c["at"] + c["length"]
            sequence.length = pos


def read_aaf(file, work):
    import aaf2
    from aaf2.components import SourceClip, Sequence, Filler
    tracks, media = [], {}
    rate = total = 0
    with aaf2.open(str(file), "r") as f:
        comps = list(f.content.toplevel()) or list(f.content.compositionmobs())
        require(len(comps) == 1, "请选择仅包含一条主序列的 AAF")
        for slot in comps[0].slots:
            if str(slot.media_kind).lower() != "sound":
                continue
            require(hasattr(slot, "origin") and not slot.origin, "请先将 AAF 音轨起点归零")
            speed = float(slot.edit_rate)
            segment = slot.segment
            parts = segment.components if isinstance(segment, Sequence) else [segment]
            pos, clips = 0, []
            for part in parts:
                require(len(clips) < 4096 and part.length >= 0, "AAF 片段长度无效")
                start = pos
                pos += part.length
                if isinstance(part, Filler):
                    continue
                src, offset = part, 0
                for _ in range(8):
                    require(isinstance(src, SourceClip), "请先在源工程渲染 AAF 效果、转场及复合片段")
                    mob, ref = src.mob, src.slot
                    require(mob and ref and not ref.origin, "AAF 缺少素材或引用了非零起点")
                    offset += src.start / float(ref.edit_rate)
                    if isinstance(mob, aaf2.mobs.SourceMob):
                        break
                    src = ref.segment
                else:
                    raise Invalid("AAF 素材引用层级过深")
                d = mob.descriptor
                require(isinstance(d, aaf2.essence.PCMDescriptor) and mob.essence is not None,
                        "仅支持嵌入 PCM 的 AAF，请先合并外链音频")
                hz = float(d["SampleRate"].value)
                require(8000 <= hz <= 384000 and hz.is_integer() and rate in (0, hz)
                        and d["Channels"].value in (1, 2) and d["QuantizationBits"].value in (16, 24, 32),
                        "AAF 需要统一采样率的单声道或立体声 PCM")
                rate = int(hz)
                if mob.mob_id not in media:
                    total += mob.essence.open("r").dir.byte_size
                    require(total <= MAX_MEDIA, "AAF 内嵌音频过大")
                    index = media[mob.mob_id] = len(media)
                    mob.export_audio(str(work / ("%d.wav" % index)))
                at = round(start * rate / speed)
                clips.append(dict(at=at, offset=round(offset*rate), label=part.mob.name,
                                  length=round(pos*rate/speed)-at, media=media[mob.mob_id]))
            if clips:
                tracks.append(dict(name=slot.name, clips=clips))
    return dict(rate=rate, tracks=tracks)


def run(mode, file, work, wheel):
    if file.suffix.lower() == ".aaf":
        sys.path.insert(0, str(wheel))
        reader, writer = read_aaf, write_aaf
    else:
        reader, writer = read_daw, write_daw
    if mode == "read":
        data = reader(file, work)
        require(data["tracks"], "工程没有可导入的音频片段或 MIDI 音符")
        return data
    writer(file, work, json.loads((work / "request.json").read_text(encoding="utf-8-sig")))
    return dict(ok=True)


if __name__ == "__main__":
    directory = Path(sys.argv[3])
    try:
        response = json.dumps(run(sys.argv[1], Path(sys.argv[2]), directory, sys.argv[4]), allow_nan=False)
    except Invalid as e:
        response = json.dumps(dict(error=str(e)))
    except Exception as e:
        response = json.dumps(dict(error="工程读写失败，请检查文件及可用空间 (%s)" % type(e).__name__))
    (directory / "result.json").write_text(response, encoding="utf8")
