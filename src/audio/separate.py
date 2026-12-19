"""VoxRack's local HT Demucs worker. Only the explicit install operation downloads data."""
import contextlib
import hashlib
import io
import math
import os
from pathlib import Path
import sys

MODEL = "955717e8-8726e21a.th"
DIGEST = "8726e21a993978c7ba086d3872e7608d7d5bfca646ca4aca459ffda844faa8b4"
MODEL_BYTES = 84141911
URL = "https://dl.fbaipublicfiles.com/demucs/hybrid_transformer/" + MODEL
TRACKS = {
    "vocals": ("dry",),
    "instrumental": ("backing",),
    "pair": ("dry", "backing"),
    "four": ("dry", "channel_01", "channel_02", "channel_03"),
}


def offline(event, args):
    if event in {"socket.connect", "socket.getaddrinfo", "socket.sendto", "socket.bind"}:
        raise PermissionError("Offline inference")


def verified(data):
    if hashlib.sha256(data).hexdigest() != DIGEST:
        raise ValueError("Wrong HT Demucs checkpoint")
    return data


def cached(path):
    if path.is_file() and path.stat().st_size == MODEL_BYTES:
        data = path.read_bytes()
        if hashlib.sha256(data).hexdigest() == DIGEST:
            return data
    return None


def install(model, folder):
    import urllib.request
    if cached(model) is not None:
        return
    data = cached(Path.home() / ".cache/torch/hub/checkpoints" / MODEL)
    if data is None:
        data = bytearray()
        with urllib.request.urlopen(URL, timeout=90) as response:
            while chunk := response.read(256 * 1024):
                data.extend(chunk)
                if len(data) > MODEL_BYTES:
                    raise ValueError("Invalid model size")
                (folder / "progress").write_text(str(100 * len(data) // MODEL_BYTES), encoding="ascii")
        verified(data)
    model.parent.mkdir(parents=True, exist_ok=True)
    temp = folder / "model.partial"
    temp.write_bytes(data)
    temp.replace(model)


def load(path):
    import torch
    from demucs.states import load_model
    # The original checkpoint contains Python classes. Deserialize only
    # the exact bytes whose complete digest was checked, never a user pickle.
    if path.stat().st_size != MODEL_BYTES:
        raise ValueError("Invalid model size")
    data = verified(path.read_bytes())
    package = torch.load(io.BytesIO(data), map_location="cpu", weights_only=False)
    model = load_model(package).eval()
    if model.sources != ["drums", "bass", "other", "vocals"] or model.samplerate != 44100:
        raise ValueError("Unexpected model layout")
    return model


def predict(model, samples, rate):
    import torch
    from torchaudio.functional import resample
    n = samples.shape[1]
    audio = resample(samples, rate, model.samplerate)
    centre = audio.mean()
    scale = audio.std(unbiased=False).clamp_min(1e-6)
    result = model(((audio - centre) / scale)[None])[0] * scale
    result = resample(result, model.samplerate, rate)[..., :n]
    if result.shape != (4, 2, n) or not torch.isfinite(result).all():
        raise ValueError("Invalid model output")
    # Preserve the predicted vocal, drum and bass tracks. Assign the small
    # reconstruction residual (including DC) to the remaining instruments.
    result[2] += samples - result.sum(dim=0)
    return result


def separate(model, folder, mode):
    import torch
    import soundfile as sf
    with torch.inference_mode(), sf.SoundFile(folder / "source.wav") as source, contextlib.ExitStack() as stack:
        rate = source.samplerate
        # Bound the rational resampling filter for malformed/odd file rates.
        if not 8000 <= rate <= 192000 or math.gcd(rate, model.samplerate) < 100 or source.channels != 2:
            raise ValueError("Unsupported sample rate or channel layout")
        window = int(model.segment * rate)
        overlap = window // 4
        files = {name: stack.enter_context(sf.SoundFile(folder / ("voxrack_" + name + ".wav"),
                 "w", rate, 2, subtype="FLOAT")) for name in TRACKS[mode]}
        # Each pass keeps just one model window and the preceding overlap.
        start, previous = 0, None
        ramp = torch.linspace(0, 1, overlap)
        while start < len(source):
            source.seek(start)
            x = torch.from_numpy(source.read(window, dtype="float32")).T.contiguous()
            n = x.shape[1]
            if n != min(window, len(source) - start) or not torch.isfinite(x).all():
                raise ValueError("Unreadable input")
            stems = predict(model, x, rate)
            if previous is not None:
                stems[..., :overlap] = torch.lerp(previous, stems[..., :overlap], ramp)
            write = n if start + n == len(source) else n - overlap
            previous = stems[..., write:].clone()
            parts = dict(dry=stems[3], backing=x - stems[3], channel_01=stems[0],
                         channel_02=stems[1], channel_03=stems[2])
            for name, out in files.items():
                out.write(parts[name][:, :write].T.contiguous().numpy())
            start += write
            (folder / "progress").write_text(str(start), encoding="ascii")


def main():
    mode, folder, model = sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3])
    if mode == "install":
        install(model, folder)
    sys.addaudithook(offline)
    os.environ["CUDA_VISIBLE_DEVICES"] = "-1"
    import torch
    import soundfile
    import torchaudio
    torch.set_num_threads(min(6, max(1, (os.cpu_count() or 2) // 2)))
    net = load(model)
    if mode != "install":
        separate(net, folder, mode)
    (folder / "complete").write_text(mode, encoding="ascii")


if __name__ == "__main__":
    main()
