#include "state/VoxProject.h"

namespace voxrack {
namespace {
using File = juce::File;
using Str = juce::String;
using Result = juce::Result;
Str tr (const char* text) { return Str::fromUTF8 (text); }

// Only relative references created by collect() can be resolved. Never follow
// a project-supplied absolute path, traversal or symlink to an external source.
File resolve (const File& root, const Str& path)
{
    auto components = juce::StringArray::fromTokens (path, "/", "");
    if (components.size() != 3 || components[0] != "Media" || path.containsAnyOf ("\\:")) return {};
    auto file = root;
    for (const auto& part : components)
    {
        if (part.isEmpty() || part == "." || part == ".." || part.startsWithChar ('~')) return {};
        file = file.getChildFile (part);
        if (file.isSymbolicLink()) return {};
    }
    return file;
}

Result collect (const File& root, Str& path)
{
    if (path.isEmpty()) return Result::ok();
    if (! File::isAbsolutePath (path)) return Result::fail (tr ("素材路径无效"));
    const File source (path);
    if (! source.existsAsFile()) return Result::fail (tr ("缺少素材 · ") + source.getFileName());
    auto relative = source.getRelativePathFrom (root).replaceCharacter ('\\', '/');
    if (resolve (root, relative) != source)
    {
        const auto identity = path + "|" + Str (source.getSize()) + "|" + Str (source.getLastModificationTime().toMilliseconds());
        relative = "Media/" + Str::toHexString (identity.hashCode64()) + "/" + source.getFileName();
        const auto dest = resolve (root, relative);
        if (dest == File()) return Result::fail (tr ("无法打包素材 · ") + source.getFileName());
        if (! dest.existsAsFile() || source.getSize() != dest.getSize())
        {
            if (auto res = dest.getParentDirectory().createDirectory(); res.failed()) return res;
            juce::TemporaryFile temp (dest);
            if (! source.copyFileTo (temp.getFile()) || ! temp.overwriteTargetFileWithTemporary())
                return Result::fail (tr ("素材复制失败 · ") + source.getFileName());
        }
    }
    path = relative;
    return Result::ok();
}

template<class Transform>
Result mapMedia (juce::var& data, Transform transform)
{
    auto property = [&] (juce::var& item, const char* key)
    {
        auto* obj = item.getDynamicObject();
        if (! obj) return Result::fail (tr ("工程数据损坏"));
        auto path = item[key].toString();
        auto result = transform (path);
        if (result.wasOk()) obj->setProperty (key, path);
        return result;
    };
    auto session = data["session"];
    if (auto r = property (session, "trackPath"); r.failed()) return r;
    if (auto* pads = session["pads"].getArray())
        for (auto& pad : *pads)
            if (auto r = property (pad, "path"); r.failed()) return r;
    if (auto* rows = data["console"]["channels"].getArray())
        for (auto& row : *rows)
            if (auto r = property (row, "file"); r.failed()) return r;
    if (auto* songs = data["setlist"]["songs"].getArray())
        for (auto& song : *songs)
        {
            for (const char* key : { "path", "lyrics" })
                if (auto r = property (song, key); r.failed()) return r;
            if (auto* parts = song["parts"].getArray())
                for (auto& part : *parts)
                    if (auto r = property (part, "path"); r.failed()) return r;
        }
    return Result::ok();
}
}

juce::Result VoxProject::save (const File& root, bool automatic) const
{
    if (! root.hasFileExtension ("voxproject") || root.isSymbolicLink() || recordings (root).isSymbolicLink())
        return Result::fail (tr ("请选择 .voxproject 工程目录"));
    if (auto r = recordings (root).createDirectory(); r.failed()) return r;
    auto state = session;
    // Hardware connections and shortcuts belong to the host, never to a song.
    state.deviceXml.clear();
    state.secondaryName.clear();
    state.secondaryType.clear();
    state.hotkeys.clear();
    state.keysEnabled = false;
    state.snapshot.mixer.softwareMonitorEnabled = false;
    auto songs = setlist;
    for (auto& song : songs.songs)
        if (song.lyricPath.isEmpty() && File::isAbsolutePath (song.path))
        {
            const auto lrc = File (song.path).withFileExtension ("lrc");
            if (lrc.existsAsFile()) song.lyricPath = lrc.getFullPathName();
        }
    juce::var data (new juce::DynamicObject());
    auto& doc = *data.getDynamicObject();
    doc.setProperty ("voxproject", 1);
    doc.setProperty ("session", state.encode());
    doc.setProperty ("setlist", songs.encode());
    doc.setProperty ("console", console.clone());
    juce::Array<juce::var> library;
    for (const auto& scene : scenes) library.add (SceneManager::encode (scene));
    doc.setProperty ("scenes", library);
    if (auto r = mapMedia (data, [&] (Str& path) { return collect (root, path); }); r.failed()) return r;

    const auto file = root.getChildFile (automatic ? "autosave.json" : "project.json");
    juce::TemporaryFile temp (file);
    if (! temp.getFile().replaceWithText (juce::JSON::toString (data)))
        return Result::fail (tr ("无法写入工程"));
    if (! automatic && file.existsAsFile() && ! file.hasIdenticalContentTo (temp.getFile()))
    {
        juce::TemporaryFile previous (root.getChildFile ("previous.json"));
        if (! file.copyFileTo (previous.getFile()) || ! previous.overwriteTargetFileWithTemporary())
            return Result::fail (tr ("无法保留上一版工程"));
    }
    return temp.overwriteTargetFileWithTemporary() ? Result::ok() : Result::fail (tr ("无法提交工程文件"));
}

juce::Result VoxProject::load (const File& document, File* missing)
{
    if (missing) *missing = File();
    const auto root = document.getParentDirectory();
    const auto invalid = Result::fail (tr ("无法读取工程，请检查工程版本与文件完整性"));
    if (! root.hasFileExtension ("voxproject") || root.isSymbolicLink() || recordings (root).isSymbolicLink()
        || document.isSymbolicLink() || ! document.existsAsFile() || document.getSize() > 128 * 1024 * 1024) return invalid;
    auto data = juce::JSON::parse (document);
    MixPlan plan;
    if (static_cast<int> (data["voxproject"]) != 1 || ! plan.read (data["console"])) return invalid;
    auto result = mapMedia (data, [&] (Str& path)
    {
        if (path.isEmpty()) return Result::ok();
        auto f = resolve (root, path);
        if (f == File()) return invalid;
        if (! f.existsAsFile())
        {
            if (missing && ! f.exists()) *missing = f;
            return Result::fail (tr ("工程缺少素材 · ") + path);
        }
        path = f.getFullPathName();
        return Result::ok();
    });
    if (result.failed()) return result;
    VoxProject next;
    if (! next.session.decode (data["session"]) || ! next.setlist.decode (data["setlist"])) return invalid;
    next.console = data["console"];
    next.console.getDynamicObject()->setProperty ("returnEnabled", false);
    next.session.snapshot.mixer.softwareMonitorEnabled = false;
    if (auto* items = data["scenes"].getArray())
        for (const auto& item : *items)
        {
            ScenePreset scene;
            if (! SceneManager::decode (item, scene)) return invalid;
            next.scenes.push_back (std::move (scene));
        }
    *this = std::move (next);
    return Result::ok();
}

juce::Result VoxProject::copyTake (const File& take, const File& destination)
{
    if (! take.isDirectory() || take.isSymbolicLink() || destination.isSymbolicLink())
        return Result::fail (tr ("录音目录无效"));
    if (auto r = destination.createDirectory(); r.failed()) return r;
    const auto folder = destination.getNonexistentChildFile (take.getFileName(), "", false);
    bool found = false;
    for (int i = 0; i < Stem::count; ++i)
    {
        const auto stem = take.getChildFile (Stem::fileName (i));
        found |= stem.existsAsFile() && ! stem.isSymbolicLink();
    }
    if (! found) return Result::fail (tr ("请选择包含 VoxRack 分轨的单次录音目录"));
    if (auto r = folder.createDirectory(); r.failed()) return r;
    for (const auto& file : take.findChildFiles (File::findFiles, false))
    {
        if (file.isSymbolicLink() || (! file.hasFileExtension ("wav") &&
            file.getFileName() != "tracks.json" && file.getFileName() != "studio.json")) continue;
        if (! file.copyFileTo (folder.getChildFile (file.getFileName())))
        {
            folder.deleteRecursively();
            return Result::fail (tr ("录音复制失败 · ") + file.getFileName());
        }
    }
    return Result::ok();
}
}
