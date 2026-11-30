#include "DrumMap.h"
#include <algorithm>
#include <functional>

namespace gv
{
    int normaliseDrumNoteToGM (int note) noexcept
    {
        switch (note)
        {
            case 22: return gm::closedHat;   // hi-hat closed (edge)
            case 26: return gm::openHat;     // hi-hat open (edge)
            case 58: return gm::floorTom;    // tom 3 rim -> floor tom
            case 40: return gm::snare;       // snare rim shot -> snare
            case 55: return gm::crash;       // crash bow -> crash
            case 57: return gm::crash;       // crash 2 edge
            case 52: return gm::crash;       // crash 2 bow / china
            case 59: return gm::ride;        // ride edge
            case 43: return gm::floorTom;    // TD-11 tom 3 head
            case 47: return gm::midTom;      // tom 2 rim
            case 50: return gm::highTom2;    // tom 1 rim
            default: return note;
        }
    }

    // ------------------------------------------------------------------ lanes
    namespace
    {
        struct LaneInfo { const char* name; int internalNote; };

        constexpr LaneInfo laneInfo[] = {
            { "Kick", 36 }, { "Snare", 38 }, { "Snare Rimshot", 40 }, { "Side Stick", 37 }, { "Clap", 39 },
            { "Hi-Hat Closed", 42 }, { "Hi-Hat Half Open", 34 }, { "Hi-Hat Open", 46 }, { "Hi-Hat Pedal", 44 },
            { "Tom 1 (high)", 48 }, { "Tom 2 (mid)", 45 }, { "Tom 3 (low/floor)", 43 }, { "Tom 4 (floor)", 41 },
            { "Crash 1", 49 }, { "Crash 2", 57 }, { "China", 52 }, { "Splash", 55 }, { "Ride", 51 }, { "Ride Bell", 53 },
            { "Cowbell", 56 }, { "Tambourine", 54 },
        };
        static_assert (std::size (laneInfo) == (size_t) numLanes);

        // Output fallbacks when a map has no note for a lane (tried in order).
        const std::vector<Lane>& fallbacks (Lane l)
        {
            static const std::array<std::vector<Lane>, (size_t) numLanes> table = [] {
                std::array<std::vector<Lane>, (size_t) numLanes> t;
                auto set = [&t] (Lane lane, std::vector<Lane> f) { t[(size_t) lane] = std::move (f); };
                set (Lane::SnareRim,   { Lane::Snare });
                set (Lane::SideStick,  { Lane::SnareRim, Lane::Snare });
                set (Lane::Clap,       { Lane::Snare });
                set (Lane::HatClosed,  { Lane::HatHalf, Lane::HatPedal });
                set (Lane::HatHalf,    { Lane::HatOpen, Lane::HatClosed });
                set (Lane::HatOpen,    { Lane::HatHalf, Lane::HatClosed });
                set (Lane::HatPedal,   { Lane::HatClosed });
                set (Lane::Tom1,       { Lane::Tom2, Lane::Tom3, Lane::Tom4 });
                set (Lane::Tom2,       { Lane::Tom1, Lane::Tom3, Lane::Tom4 });
                set (Lane::Tom3,       { Lane::Tom4, Lane::Tom2, Lane::Tom1 });
                set (Lane::Tom4,       { Lane::Tom3, Lane::Tom2, Lane::Tom1 });
                set (Lane::Crash1,     { Lane::Crash2, Lane::China, Lane::Splash });
                set (Lane::Crash2,     { Lane::Crash1, Lane::China });
                set (Lane::China,      { Lane::Crash2, Lane::Crash1 });
                set (Lane::Splash,     { Lane::Crash1, Lane::Crash2 });
                set (Lane::Ride,       { Lane::RideBell, Lane::Crash1 });
                set (Lane::RideBell,   { Lane::Ride });
                set (Lane::Cowbell,    { Lane::RideBell, Lane::Ride });
                set (Lane::Tambourine, {});
                return t;
            }();
            return table[(size_t) l];
        }

        bool hasWord (const juce::String& hay, const char* word)
        {
            // whole-word match on a space-separated, lower-case string
            return (" " + hay + " ").contains (juce::String (" ") + word + " ");
        }

        juce::String normaliseText (const juce::String& s)
        {
            juce::String out;
            for (auto c : s.toLowerCase())
                out += juce::CharacterFunctions::isLetterOrDigit (c) ? juce::String::charToString (c) : juce::String (" ");
            // split letters from digits: "tom1" -> "tom 1", "crash2" -> "crash 2"
            juce::String spaced;
            for (int i = 0; i < out.length(); ++i)
            {
                if (i > 0 && juce::CharacterFunctions::isDigit (out[i]) != juce::CharacterFunctions::isDigit (out[i - 1])
                    && out[i] != ' ' && out[i - 1] != ' ')
                    spaced << ' ';
                spaced << juce::String::charToString (out[i]);
            }
            while (spaced.contains ("  ")) spaced = spaced.replace ("  ", " ");
            return spaced.trim();
        }
    }

    juce::String laneName (Lane l)
    {
        return juce::isPositiveAndBelow ((int) l, numLanes) ? juce::String (laneInfo[(size_t) l].name) : juce::String ("?");
    }

    bool laneFromName (const juce::String& exactName, Lane& out)
    {
        for (int i = 0; i < numLanes; ++i)
            if (exactName.equalsIgnoreCase (laneInfo[(size_t) i].name)) { out = (Lane) i; return true; }
        return false;
    }

    int internalNoteForLane (Lane l) noexcept
    {
        return juce::isPositiveAndBelow ((int) l, numLanes) ? laneInfo[(size_t) l].internalNote : -1;
    }

    bool laneForInternalNote (int note, Lane& out) noexcept
    {
        for (int i = 0; i < numLanes; ++i)
            if (laneInfo[(size_t) i].internalNote == note) { out = (Lane) i; return true; }

        switch (note)   // other GM notes that mean the same drum
        {
            case 35: out = Lane::Kick;   return true;
            case 50: out = Lane::Tom1;   return true;
            case 47: out = Lane::Tom2;   return true;
            case 59: out = Lane::Ride;   return true;
            default: return false;
        }
    }

    bool guessLaneFromText (const juce::String& text, Lane& out)
    {
        const auto t = normaliseText (text);
        if (t.isEmpty()) return false;

        auto any = [&t] (std::initializer_list<const char*> words)
        {
            for (auto* w : words) if (hasWord (t, w)) return true;
            return false;
        };
        auto has = [&t] (const char* s) { return t.contains (s); };
        auto number = [&t]
        {
            for (int n = 1; n <= 4; ++n) if (hasWord (t, juce::String (n).toRawUTF8())) return n;
            return 0;
        };

        if (has ("kick") || any ({ "bd", "bass" }))                                         { out = Lane::Kick; return true; }
        if (has ("sidestick") || has ("side stick") || has ("cross stick") || has ("xstick")
            || has ("rim click") || has ("rimclick") || any ({ "xs" }))                       { out = Lane::SideStick; return true; }
        if (has ("clap"))                                                                    { out = Lane::Clap; return true; }
        if (has ("cowbell"))                                                                 { out = Lane::Cowbell; return true; }
        if (has ("tamb"))                                                                    { out = Lane::Tambourine; return true; }

        if (has ("snare") || any ({ "sd", "sn" }))
        {
            out = (has ("rim") || has ("shot")) ? Lane::SnareRim : Lane::Snare;
            return true;
        }

        if (has ("hat") || any ({ "hh", "hihat" }))
        {
            if (has ("pedal") || has ("foot") || has ("chick"))                 out = Lane::HatPedal;
            else if (has ("half") || has ("semi") || has ("loose") || has ("1 2")) out = Lane::HatHalf;
            else if (has ("open"))                                              out = Lane::HatOpen;
            else                                                                out = Lane::HatClosed;
            return true;
        }

        if (has ("ride"))   { out = has ("bell") ? Lane::RideBell : Lane::Ride; return true; }
        if (has ("china"))  { out = Lane::China;  return true; }
        if (has ("splash")) { out = Lane::Splash; return true; }
        if (has ("crash") || has ("cymbal"))
        {
            out = (number() == 2 || any ({ "right", "r" })) ? Lane::Crash2 : Lane::Crash1;
            return true;
        }

        if (has ("tom"))
        {
            const int n = number();
            if (has ("floor") || any ({ "ft" }))   out = n == 2 ? Lane::Tom4 : Lane::Tom3;
            else if (has ("rack"))                  out = n == 2 ? Lane::Tom2 : Lane::Tom1;
            else if (n >= 1)                        out = (Lane) ((int) Lane::Tom1 + n - 1);
            else if (has ("high") || any ({ "hi" })) out = Lane::Tom1;
            else if (has ("mid"))                   out = Lane::Tom2;
            else if (has ("low"))                   out = Lane::Tom3;
            else                                    out = Lane::Tom2;
            return true;
        }
        return false;
    }

    // ------------------------------------------------------------------ DrumMap
    int DrumMap::outputNote (Lane l) const
    {
        if (! notes[(size_t) l].empty())
            return notes[(size_t) l].front();
        for (auto f : fallbacks (l))
            if (! notes[(size_t) f].empty())
                return notes[(size_t) f].front();
        return -1;
    }

    bool DrumMap::laneForNote (int note, Lane& out) const
    {
        // Output notes first so a note listed for two lanes resolves to the lane that "owns" it.
        for (int i = 0; i < numLanes; ++i)
            if (! notes[(size_t) i].empty() && notes[(size_t) i].front() == note) { out = (Lane) i; return true; }
        for (int i = 0; i < numLanes; ++i)
            for (int n : notes[(size_t) i])
                if (n == note) { out = (Lane) i; return true; }
        return false;
    }

    int DrumMap::numMappedLanes() const
    {
        int n = 0;
        for (auto& v : notes) if (! v.empty()) ++n;
        return n;
    }

    std::array<int, 128> DrumMap::buildOutputTable() const
    {
        std::array<int, 128> t;
        for (int n = 0; n < 128; ++n)
        {
            Lane l;
            t[(size_t) n] = laneForInternalNote (n, l) ? outputNote (l) : n;   // unknown notes pass through
        }
        return t;
    }

    juce::var DrumMap::toJson() const
    {
        auto* root = new juce::DynamicObject();
        root->setProperty ("format", "GrooveVaultDrumMap");
        root->setProperty ("version", 1);
        root->setProperty ("name", name);
        auto* lanes = new juce::DynamicObject();
        for (int i = 0; i < numLanes; ++i)
        {
            if (notes[(size_t) i].empty()) continue;
            juce::Array<juce::var> arr;
            for (int n : notes[(size_t) i]) arr.add (n);
            lanes->setProperty (laneName ((Lane) i), arr);
        }
        root->setProperty ("lanes", juce::var (lanes));
        return juce::var (root);
    }

    bool DrumMap::fromJson (const juce::var& json, DrumMap& out)
    {
        if (! json.isObject() || json["format"].toString() != "GrooveVaultDrumMap")
            return false;
        out = {};
        out.name = json["name"].toString();
        if (auto* lanes = json["lanes"].getDynamicObject())
        {
            for (auto& prop : lanes->getProperties())
            {
                Lane l;
                if (! laneFromName (prop.name.toString(), l)) continue;
                if (auto* arr = prop.value.getArray())
                    for (auto& v : *arr)
                        if (juce::isPositiveAndBelow ((int) v, 128))
                            out[l].push_back ((int) v);
            }
        }
        return out.numMappedLanes() > 0;
    }

    DrumMap DrumMap::generalMidi()
    {
        DrumMap m;
        m.name = "General MIDI";
        m.origin = "Built-in";
        m[Lane::Kick]      = { 36, 35 };
        m[Lane::Snare]     = { 38 };
        m[Lane::SnareRim]  = { 40 };
        m[Lane::SideStick] = { 37 };
        m[Lane::Clap]      = { 39 };
        m[Lane::HatClosed] = { 42 };
        m[Lane::HatOpen]   = { 46 };
        m[Lane::HatPedal]  = { 44 };
        m[Lane::Tom1]      = { 48, 50 };
        m[Lane::Tom2]      = { 45, 47 };
        m[Lane::Tom3]      = { 43 };
        m[Lane::Tom4]      = { 41 };
        m[Lane::Crash1]    = { 49 };
        m[Lane::Crash2]    = { 57 };
        m[Lane::China]     = { 52 };
        m[Lane::Splash]    = { 55 };
        m[Lane::Ride]      = { 51, 59 };
        m[Lane::RideBell]  = { 53 };
        m[Lane::Cowbell]   = { 56 };
        m[Lane::Tambourine]= { 54 };
        return m;
    }

    DrumMap DrumMap::abletonDrumRack()
    {
        // Ableton's Drum Rack pads start at C1 (36). Live's own kits follow the GM layout for the
        // core drums, so this is GM under the name you'll look for.
        auto m = generalMidi();
        m.name = "Ableton Drum Rack (GM pads)";
        return m;
    }

    // ----------------------------------------------------------------- notes
    juce::String noteName (int note)
    {
        static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        if (! juce::isPositiveAndBelow (note, 128)) return "-";
        return juce::String (names[note % 12]) + juce::String (note / 12 - 2) + " (" + juce::String (note) + ")";
    }

    int parseNoteToken (const juce::String& raw)
    {
        const auto s = raw.trim();
        if (s.isEmpty()) return -1;

        if (s.containsOnly ("0123456789"))
        {
            const int n = s.getIntValue();
            return juce::isPositiveAndBelow (n, 128) ? n : -1;
        }

        // Note name, Ableton/Cubase convention: C3 = 60.
        static const int pcs[] = { 9, 11, 0, 2, 4, 5, 7 };   // A B C D E F G
        const auto c = juce::CharacterFunctions::toUpperCase (s[0]);
        if (c < 'A' || c > 'G') return -1;
        int pc = pcs[c - 'A'];
        int i = 1;
        if (i < s.length() && (s[i] == '#' || s[i] == 's')) { ++pc; ++i; }
        else if (i < s.length() && s[i] == 'b')               { --pc; ++i; }
        const auto octaveText = s.substring (i);
        if (octaveText.isEmpty() || ! octaveText.trimCharactersAtStart ("-").containsOnly ("0123456789"))
            return -1;
        const int n = (octaveText.getIntValue() + 2) * 12 + pc;
        return juce::isPositiveAndBelow (n, 128) ? n : -1;
    }

    // ------------------------------------------------------------- file I/O
    bool parseDrumMapText (const juce::String& text, const juce::String& name, DrumMap& out, juce::String& error)
    {
        out = {};
        out.name = name;
        int unmatched = 0;

        juce::StringArray lines;
        lines.addLines (text);
        for (auto line : lines)
        {
            line = line.trim();
            if (line.isEmpty() || line.startsWith ("#") || line.startsWith ("//") || line.startsWith (";"))
                continue;

            juce::StringArray tokens;
            tokens.addTokens (line, " \t,;=:|", "\"");
            tokens.trim();
            tokens.removeEmptyStrings();
            if (tokens.size() < 2) continue;

            int note = -1;
            juce::String drumName;
            if ((note = parseNoteToken (tokens[0])) >= 0)
            {
                tokens.remove (0);
                drumName = tokens.joinIntoString (" ");
            }
            else if ((note = parseNoteToken (tokens[tokens.size() - 1])) >= 0)
            {
                tokens.remove (tokens.size() - 1);
                drumName = tokens.joinIntoString (" ");
            }
            else continue;   // header or comment line

            Lane l;
            if (laneFromName (drumName, l) || guessLaneFromText (drumName, l))
            {
                auto& v = out[l];
                if (std::find (v.begin(), v.end(), note) == v.end())
                    v.push_back (note);
            }
            else
                ++unmatched;
        }

        if (out.numMappedLanes() == 0)
        {
            error = "No drum names in this file matched a drum GrooveVault knows.";
            return false;
        }
        if (unmatched > 0)
            error = juce::String (unmatched) + " entries didn't match a drum; set them in the map editor if you need them.";
        return true;
    }

    bool loadDrumMapFile (const juce::File& file, DrumMap& out, juce::String& error)
    {
        error.clear();
        const auto text = file.loadFileAsString();
        if (text.isEmpty()) { error = "The file is empty or couldn't be read."; return false; }

        const auto baseName = file.getFileNameWithoutExtension();

        if (file.hasFileExtension ("gvmap") || text.trimStart().startsWith ("{"))
        {
            if (DrumMap::fromJson (juce::JSON::parse (text), out))
            {
                if (out.name.isEmpty()) out.name = baseName;
                out.origin = file.getFileName();
                return true;
            }
            error = "Not a GrooveVault drum map.";
            return false;
        }

        if (file.hasFileExtension ("drm") || text.trimStart().startsWith ("<"))
        {
            // Cubase drum map: <item> elements with INote/ONote ints and a Name string.
            auto xml = juce::parseXML (text);
            if (xml == nullptr) { error = "Couldn't read the XML in this drum map."; return false; }

            out = {};
            out.name = baseName;
            int unmatched = 0;
            for (auto* c : xml->getChildIterator())
                if (c->hasTagName ("string") && c->getStringAttribute ("name") == "Name")
                    out.name = c->getStringAttribute ("value", out.name);

            std::function<void (const juce::XmlElement&)> walk = [&] (const juce::XmlElement& e)
            {
                if (e.hasTagName ("item"))
                {
                    int inNote = -1, outNote = -1;
                    juce::String nm;
                    for (auto* c : e.getChildIterator())
                    {
                        const auto attrName = c->getStringAttribute ("name");
                        if (c->hasTagName ("int") && attrName == "INote") inNote  = c->getIntAttribute ("value", -1);
                        if (c->hasTagName ("int") && attrName == "ONote") outNote = c->getIntAttribute ("value", -1);
                        if (c->hasTagName ("string") && attrName == "Name") nm = c->getStringAttribute ("value");
                    }
                    const int note = outNote >= 0 ? outNote : inNote;
                    if (nm.isNotEmpty() && juce::isPositiveAndBelow (note, 128))
                    {
                        Lane l;
                        if (laneFromName (nm, l) || guessLaneFromText (nm, l))
                        {
                            auto& v = out[l];
                            if (std::find (v.begin(), v.end(), note) == v.end()) v.push_back (note);
                        }
                        else ++unmatched;
                    }
                }
                for (auto* c : e.getChildIterator()) walk (*c);
            };
            walk (*xml);

            if (out.numMappedLanes() == 0) { error = "No drums in this Cubase map matched a drum GrooveVault knows."; return false; }
            if (unmatched > 0) error = juce::String (unmatched) + " entries didn't match a drum; set them in the map editor if you need them.";
            out.origin = file.getFileName();
            return true;
        }

        const bool ok = parseDrumMapText (text, baseName, out, error);
        out.origin = file.getFileName();
        return ok;
    }

    bool saveDrumMapFile (const DrumMap& map, const juce::File& file)
    {
        file.getParentDirectory().createDirectory();
        return file.replaceWithText (juce::JSON::toString (map.toJson(), false));
    }
}
