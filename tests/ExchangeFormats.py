"""Run with python3 tests/ExchangeFormats.py. No DAW or pip install needed."""
import json
import subprocess
import sys
import tempfile
import unittest
import wave
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
WHEEL = next((ROOT / "third_party/pyaaf2").glob("*.whl"))


class Formats(unittest.TestCase):
    def setUp(self):
        d = tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        self.work = Path(d.name)
        with wave.open(str(self.work / "0.wav"), "wb") as wav:
            wav.setparams((1, 2, 44100, 0, "NONE", ""))
            wav.writeframes(b"\x12\x34" * 44100)

    def run_bridge(self, mode, file):
        subprocess.run([sys.executable, "-I", "-B", str(ROOT / "src/audio/exchange.py"),
                        mode, str(file), str(self.work), str(WHEEL)], check=True)
        return json.loads((self.work / "result.json").read_text(encoding="utf8"))

    def fixture(self, xml):
        file = self.work / "test.dawproject"
        with zipfile.ZipFile(file, "w", zipfile.ZIP_DEFLATED) as z:
            z.writestr("project.xml", xml)
            z.write(self.work / "0.wav", "Audio/A.wav")
        return self.run_bridge("read", file)

    def test_beats(self):
        data = self.fixture('''<Project version="1.0"><Transport><Tempo value="100"/></Transport>
          <Structure><Track id="a" name="Bass"/></Structure>
          <Arrangement><Lanes timeUnit="beats"><Lanes track="a"><Clips>
          <Clip time="4" duration="1" contentTimeUnit="seconds" playStart="0.2">
          <Audio sampleRate="44100" channels="1" duration="1"><File path="Audio/A.wav"/></Audio>
          </Clip></Clips></Lanes></Lanes></Arrangement></Project>''')
        c = data["tracks"][0]["clips"][0]
        self.assertEqual((c["at"], c["offset"], c["length"]), (105840, 8820, 26460))

    def test_nested_clips_and_play_stop(self):
        data = self.fixture('''<Project version="1.0">
          <Structure><Track id="a"/></Structure><Arrangement>
          <Lanes timeUnit="beats"><Clips track="a">
          <Clip time="2" duration="1" playStart="0.25" contentTimeUnit="seconds">
            <Clips><Clip time="0.1" playStart="0.05" playStop="0.65">
              <Audio sampleRate="44100"><File path="Audio/A.wav"/></Audio>
            </Clip></Clips>
          </Clip></Clips></Lanes></Arrangement></Project>''')
        c = data["tracks"][0]["clips"][0]
        self.assertEqual((c["at"], c["offset"], c["length"]), (44100, 8820, 19845))

    def test_prohibit_external_references(self):
        xml = '''<Project version="1.0"><Structure><Track id="a"/></Structure>
          <Arrangement><Lanes><Clips track="a"><Clip time="0" duration="1">
          <Audio sampleRate="44100"><File path="Audio/A.wav" external="true"/></Audio>
          </Clip></Clips></Lanes></Arrangement></Project>'''
        self.assertIn("外链", self.fixture(xml)["error"])
        self.assertIn("循环", self.fixture(xml.replace('time="0"', 'time="0" loopEnd="0.5"'))["error"])

    def test_bad_inputs(self):
        self.assertIn("DTD", self.fixture('<!DOCTYPE bad><Project version="1.0"/>')["error"])
        self.assertIn("重复 ID", self.fixture('<Project version="1.0"><Track id="t"/><Track id="t"/></Project>')["error"])
        file = self.work / "bad.dawproject"
        with zipfile.ZipFile(file, "w") as z:
            z.writestr("project.xml", '<Project version="1.0"/>')
            z.writestr("../unexpected.wav", b"invalid")
        self.assertIn("路径", self.run_bridge("read", file)["error"])

    def test_aaf_edit_rate(self):
        sys.path.insert(0, str(WHEEL))
        import aaf2
        file = self.work / "outside.aaf"
        with aaf2.open(str(file), "w") as f:
            comp = f.create.CompositionMob("Film")
            master = f.create.MasterMob("Dialogue")
            f.content.mobs.append(comp)
            f.content.mobs.append(master)
            slot = master.import_audio_essence(str(self.work / "0.wav"))
            seq = comp.create_sound_slot(25).segment
            seq.components.append(f.create.Filler("sound", length=50))
            seq.components.append(master.create_source_clip(slot.slot_id, start=4410, length=15))
            seq.length = 65
        data = self.run_bridge("read", file)
        c = data["tracks"][0]["clips"][0]
        self.assertEqual((c["at"], c["offset"], c["length"]), (88200, 4410, 26460))


if __name__ == "__main__":
    unittest.main()
