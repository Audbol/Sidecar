#pragma once

#include "engine/MixerEngine.h"

#include <array>
#include <cstdint>
#include <map>
#include <vector>

namespace livedaw::ui::dl
{

/** Gangs (the guide's chapter 8): 16 gangs, each of input channels or of mixes, linking the
    attributes chosen. The engine has no gangs: the surface makes the members follow each other
    while it is up (a change on one goes to the others), as the SQ-5's do. They are part of the
    console's state (`console::State`), so shows keep them and scenes recall them. */
namespace gang
{
    constexpr int kGangs = 16;
    enum Attribute
    {
        Trim,
        Filter,
        Gate,
        Insert,
        Peq,
        Compressor,
        Delay,
        Fader,
        Mute,
        Pan,
        Routing,
        DirectOut,
        kNumAttributes
    };
    const char* attributeName (int attribute);
    struct Gang
    {
        /** Inputs (false) or mixes; members are their 0-based numbers among the channels, or
            the mixes' places (Groups, Aux, FX sends, Mains, Matrices). */
        bool mixes = false;
        std::vector<int> members;
        /** Bit n: Attribute n is linked. */
        int attributes = 0;
        bool operator== (const Gang& o) const noexcept { return mixes == o.mixes && members == o.members && attributes == o.attributes; }
        bool operator!= (const Gang& o) const noexcept { return ! operator== (o); }
    };
    using Set = std::array<Gang, kGangs>;
    /** Where Sidecar kept them before shows did (read once into a show that has none). */
    constexpr const char* settingsKey = "dlive.gangs";
    /** "kind:attributes:member member ..." a gang, between semicolons. */
    juce::String toText (const Set&);
    Set fromText (const juce::String&);
} // namespace gang

/** The dLive's own settings beyond its strips, held in the engine so that they go with the show
    (the guide's 13.1 and 13.2). Scene memories hold the gangs and the Talkback Groups: they are
    the engine's console text, which scenes store and recall. The show alone holds SigGen (its
    assignments and settings), which Talkback Groups are chosen, Additive Mode, and the Global
    Scene Safes of the gangs and the Talkback Groups: the engine's console data. Talkback's source,
    latching and dim are the engine's own talkback settings, which the show keeps too. */
namespace console
{
    constexpr int kTalkGroups = 12;

    /** A mix SigGen or Talkback reaches: a bus by its slot, a main or a matrix by its place. */
    struct Mix
    {
        StripKind kind = StripKind::Bus;
        int index = 0;
        bool operator== (const Mix& o) const noexcept { return kind == o.kind && index == o.index; }
        bool operator!= (const Mix& o) const noexcept { return ! operator== (o); }
    };
    /** The mix a strip is (false: it isn't a bus, a main or a matrix). */
    bool mixOf (MixerEngine&, const Strip&, Mix&);
    Strip* stripOf (MixerEngine&, const Mix&);
    /** Whether the mix has two sides: a stereo Aux, Group, FX send or Matrix; the LR main and
        the surround pair (Ls/Rs). The C, LFE and M mains are mono. */
    bool twoSided (MixerEngine&, const Mix&);
    /** Whether talkback goes to the mix now (the engine's talk destinations). */
    bool talksTo (MixerEngine&, const Mix&);
    /** Every mix SigGen and Talkback can reach, in the guide's order: Aux and stereo Aux,
        Matrices, Groups, then the mains (Sidecar's FX sends feed its FX, not speakers). */
    std::vector<Strip*> reachable (MixerEngine&);

    struct TalkGroup
    {
        /** Empty: "Talkback Group n". */
        juce::String name;
        std::vector<Mix> mixes;
        bool has (const Mix&) const;
        void toggle (const Mix&);
        bool operator== (const TalkGroup& o) const noexcept { return name == o.name && mixes == o.mixes; }
        bool operator!= (const TalkGroup& o) const noexcept { return ! operator== (o); }
    };

    struct SigGen
    {
        enum Type
        {
            Sine,
            WhiteNoise,
            PinkNoise,
            BandPassNoise
        };
        int type = PinkNoise;
        /** -inf (-144) to +18 dB, 0 dB being 0 dBu (-18 dBFS: +18 dBu is full scale). */
        float levelDb = -144.0f;
        float freqHz = 1000.0f;
        bool mute = false;
        /** A mix's sides it plays on: bit 0 left (a mono mix's only one), bit 1 right. */
        struct To
        {
            Mix mix;
            int sides = 0;
        };
        std::vector<To> to;
        int sidesOf (const Mix&) const;
        void setSides (const Mix&, int sides);
    };

    /** A Source Selector member's own name and colour (the guide's 9.9: apart from the source's
        own, for the operators); colour: a palette index (1-based), 0 the source's. */
    struct MemberLabel
    {
        juce::String name;
        int colour = 0;
        bool operator== (const MemberLabel& o) const noexcept { return name == o.name && colour == o.colour; }
        bool operator!= (const MemberLabel& o) const noexcept { return ! operator== (o); }
        bool isEmpty() const noexcept { return name.isEmpty() && colour <= 0; }
    };
    constexpr int kSelectors = 20, kSelectorMembers = 20;

    struct State
    {
        // Scene memories (the console text).
        gang::Set gangs;
        std::array<TalkGroup, kTalkGroups> talkGroups;
        /** Source Selector members' labels, by selector * kSelectorMembers + member. */
        std::map<int, MemberLabel> memberLabels;
        MemberLabel memberLabel (int selector, int member) const;
        void setMemberLabel (int selector, int member, const MemberLabel&);
        // The show alone (the console data).
        SigGen sigGen;
        std::array<bool, kTalkGroups> talkSelected {};
        bool talkAdditive = false;
        /** Global Scene Safes: a scene recall leaves these as they are. */
        bool safeGangs = false, safeTalkGroups = false;
        /** Virtual SoundCheck (the guide's 5.4), apart from scenes: while on, the input channels
            play their ALT patch (the recorder's playback channels) in place of their sockets,
            except the channels (0-based) kept live. */
        bool vscActive = false;
        std::vector<int> vscLive;
        bool isVscLive (int channel) const;
        void setVscLive (int channel, bool live);

        juce::String sceneText() const;
        juce::String showText() const;
        void readScene (const juce::String&);
        void readShow (const juce::String&);
        /** Talkback's destinations: the chosen groups' mixes. */
        std::vector<Mix> talkMixes() const;
        /** The groups are used at all (a group chosen or with mixes): only then do they set
            Talkback's destinations. */
        bool talkGroupsUsed() const;
        juce::String talkGroupName (int group) const;
    };

    /** The state as the engine holds it now. */
    State read (MixerEngine&);
    /** Sets it: into the engine's texts, with SigGen and Talkback set from it. */
    void write (MixerEngine&, const State&);
    /** SigGen and Talkback's destinations set from `state` (SigGen off while Talkback talks). */
    void apply (MixerEngine&, const State&);

    /** Keeps the engine playing the state: the surfaces' timers call sync(). A scene recall that
        changed the gangs or the Talkback Groups while a Global Scene Safe guards them puts them
        back; any change sets SigGen and Talkback again. adopt(): a show was loaded or the console
        made anew (the surfaces' refreshAll), its state taken as it is. */
    class Watcher
    {
    public:
        void sync (MixerEngine&);
        void adopt (MixerEngine&);

    private:
        uint64_t textVersion = 0, dataVersion = 0;
        const void* engine = nullptr;
        juce::String sceneSeen;
        bool talking = false, seen = false;
    };
} // namespace console

} // namespace livedaw::ui::dl
