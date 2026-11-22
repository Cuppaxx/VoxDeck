#ifndef NOMINMAX
 #define NOMINMAX
#endif
#include "Storage.h"
#include "Playlist.h"

namespace Storage
{
    static juce::File sessionDir;

    juce::String name (Category c)
    {
        switch (c)
        {
            case Recordings:      return "Recordings";
            case Clips:           return "Clips (CLIP THAT)";
            case PlayAreaRenders: return "Play Area renders";
            case PadRecordings:   return "Pad recordings";
            case Blobs:           return "Plugin-state blobs";
            case CrashDumps:      return "Crash dumps";
            case LogsBackups:     return "Logs and backups";
            case Temp:            return "Temp";
            default:              return {};
        }
    }

    bool isUserAudio (Category c) { return c == Recordings || c == Clips || c == PlayAreaRenders || c == PadRecordings; }

    juce::int64 freeBytes (const juce::File& f)
    {
        auto d = f; while (! d.exists() && d.getParentDirectory() != d) d = d.getParentDirectory();
        return d.getBytesFreeOnVolume();
    }

    Settings& settings() { static Settings s; return s; }

    std::unique_ptr<juce::XmlElement> toXml()
    {
        auto& s = settings();
        auto x = std::make_unique<juce::XmlElement> ("Storage");
        x->setAttribute ("maxTakeMinutes", s.maxTakeMinutes.load());
        x->setAttribute ("silenceStopMinutes", s.silenceStopMinutes.load());
        x->setAttribute ("keepUnderOn", s.keepUnderOn);
        x->setAttribute ("keepUnderGB", s.keepUnderGB);
        x->setAttribute ("starred", s.starred.joinIntoString ("|"));
        return x;
    }

    void fromXml (const juce::XmlElement* x)
    {
        auto& s = settings();
        s.maxTakeMinutes = x == nullptr ? 120 : juce::jlimit (0, 24 * 60, x->getIntAttribute ("maxTakeMinutes", 120));
        s.silenceStopMinutes = x == nullptr ? 10 : juce::jlimit (0, 24 * 60, x->getIntAttribute ("silenceStopMinutes", 10));
        s.keepUnderOn = x != nullptr && x->getBoolAttribute ("keepUnderOn", false);
        s.keepUnderGB = x == nullptr ? 20 : juce::jlimit (1, 10000, x->getIntAttribute ("keepUnderGB", 20));
        s.starred = x == nullptr ? juce::StringArray() : juce::StringArray::fromTokens (x->getStringAttribute ("starred"), "|", "");
        s.starred.removeEmptyStrings();
    }

    void setSessionDir (const juce::File& d) { sessionDir = d; }

    static juce::File appData() { return sessionDir != juce::File() ? sessionDir : juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("VoxDeck"); }
    static juce::File tempDir() { return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("VoxDeck"); }

    // which category a file in Recordings belongs to, by the names VoxDeck gives them
    static Category kindOf (const juce::File& f)
    {
        const auto n = f.getFileName();
        if (n.startsWith ("Clip ")) return Clips;
        if (n.contains ("(pad)")) return PadRecordings;
        if (n.contains ("(edit)") || n.contains ("(lab)")) return PlayAreaRenders;
        return Recordings;
    }

    juce::File folderFor (Category c)
    {
        switch (c)
        {
            case Recordings: case Clips: case PlayAreaRenders: case PadRecordings: return Playlist::recordingsFolder();
            case Blobs:       return appData().getChildFile ("blobs");
            case CrashDumps:  return appData().getChildFile ("crashes");
            case LogsBackups: return appData();
            case Temp:        return tempDir();
            default:          return {};
        }
    }

    static juce::int64 sizeOf (const juce::File& f)
    {
        if (! f.isDirectory()) return f.getSize();
        juce::int64 t = 0;
        for (auto& c : f.findChildFiles (juce::File::findFiles, true)) t += c.getSize();
        return t;
    }

    juce::Array<juce::File> filesIn (Category c)
    {
        juce::Array<juce::File> out;
        const auto dir = folderFor (c);
        if (! dir.isDirectory()) return out;
        if (isUserAudio (c))
        {
            for (auto& f : dir.findChildFiles (juce::File::findFilesAndDirectories, false))
                if (kindOf (f) == c) out.add (f);
            // older pad saves live in Documents\VoxDeck\Lab
            if (c == PadRecordings)
                for (auto& f : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("VoxDeck").getChildFile ("Lab")
                                   .findChildFiles (juce::File::findFiles, false)) out.add (f);
        }
        else if (c == LogsBackups)
        {
            for (auto& f : dir.findChildFiles (juce::File::findFiles, false))
            {
                const auto n = f.getFileName();
                if (n.equalsIgnoreCase ("session.xml")) continue;   // the session itself isn't clutter
                if (n.startsWith ("session.") || n.endsWith (".log") || n.endsWith (".json") || n.endsWith (".txt")) out.add (f);
            }
        }
        else
            for (auto& f : dir.findChildFiles (juce::File::findFiles, true)) out.add (f);
        std::sort (out.begin(), out.end(), [] (const juce::File& a, const juce::File& b) { return a.getLastModificationTime() < b.getLastModificationTime(); });
        return out;
    }

    Usage measure()
    {
        Usage u;
        for (int c = 0; c < NumCategories; ++c)
            for (auto& f : filesIn ((Category) c)) { u.bytes[c] += sizeOf (f); ++u.files[c]; }
        return u;
    }

    bool moveToRecycleBin (const juce::File& f)
    {
        return f.exists() && f.moveToTrash();
    }

    static void keepNewest (juce::Array<juce::File> files, int keep)
    {
        std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b) { return a.getLastModificationTime() > b.getLastModificationTime(); });
        for (int i = keep; i < files.size(); ++i) files[i].deleteFile();
    }

    void housekeeping()
    {
        const auto app = appData();
        // crash dumps: the newest 5 (.dmp + its .txt note)
        {
            auto crashes = app.getChildFile ("crashes");
            auto dumps = crashes.findChildFiles (juce::File::findFiles, false, "*.dmp");
            std::sort (dumps.begin(), dumps.end(), [] (const juce::File& a, const juce::File& b) { return a.getLastModificationTime() > b.getLastModificationTime(); });
            for (int i = 5; i < dumps.size(); ++i) { dumps[i].withFileExtension ("txt").deleteFile(); dumps[i].deleteFile(); }
        }
        // session backups: the newest 10 session.before-*.xml
        keepNewest (app.findChildFiles (juce::File::findFiles, false, "session.before-*.xml"), 10);
        // logs: rotate at 5 MB, keep 3 generations
        for (auto& log : app.findChildFiles (juce::File::findFiles, false, "*.log"))
            if (log.getSize() > 5 * 1024 * 1024)
            {
                log.getSiblingFile (log.getFileName() + ".3").deleteFile();
                for (int g = 2; g >= 1; --g) log.getSiblingFile (log.getFileName() + "." + juce::String (g)).moveFileTo (log.getSiblingFile (log.getFileName() + "." + juce::String (g + 1)));
                log.moveFileTo (log.getSiblingFile (log.getFileName() + ".1"));
            }
        // the reversed-clip cache: entries nobody used for 30 days
        const auto cutoff = juce::Time::getCurrentTime() - juce::RelativeTime::days (30);
        for (auto& f : tempDir().getChildFile ("reversed").findChildFiles (juce::File::findFiles, false))
            if (f.getLastAccessTime() < cutoff && f.getLastModificationTime() < cutoff) f.deleteFile();
    }

    void clearTempOnExit()
    {
        // scratch only: the reversed-clip cache stays (reversed playlist clips play from it)
        for (auto& f : tempDir().findChildFiles (juce::File::findFilesAndDirectories, false))
            if (f.getFileName() != "reversed") { if (f.isDirectory()) f.deleteRecursively(); else f.deleteFile(); }
    }

    int enforceKeepUnder (const juce::StringArray& inUse)
    {
        auto& s = settings();
        if (! s.keepUnderOn) return 0;
        const juce::int64 limit = (juce::int64) s.keepUnderGB << 30;
        juce::Array<juce::File> all;
        juce::int64 total = 0;
        for (auto c : { Recordings, Clips, PlayAreaRenders })   // pad recordings are pads' own files: never moved automatically
            for (auto& f : filesIn (c)) { all.add (f); total += sizeOf (f); }
        std::sort (all.begin(), all.end(), [] (const juce::File& a, const juce::File& b) { return a.getLastModificationTime() < b.getLastModificationTime(); });
        int moved = 0;
        for (auto& f : all)
        {
            if (total <= limit) break;
            if (s.starred.contains (f.getFileName()) || inUse.contains (f.getFullPathName())) continue;
            // a folder (Recordings\Stems) stays while anything in it is used by a pad or the playlist
            if (f.isDirectory() && std::any_of (inUse.begin(), inUse.end(), [&f] (const juce::String& p) { return juce::File (p).isAChildOf (f); })) continue;
            const auto sz = sizeOf (f);
            if (moveToRecycleBin (f)) { total -= sz; ++moved; }
        }
        return moved;
    }
}
