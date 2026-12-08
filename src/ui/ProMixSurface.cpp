#include "ui/ProMixSurface.h"

#include "engine/MixerEngine.h"
#include "engine/ProMix.h"
#include "engine/ProMixMidi.h"
#include "engine/Show.h"
#include "ui/DotFont.h"
#include "ui/HardwareLook.h"
#include "ui/MeterBank.h"

#include <cmath>
#include <complex>
#include <optional>

namespace livedaw::ui
{

using namespace universal;

namespace
{
    constexpr int kTopBar = 48;
    constexpr int kKey = 34;
    constexpr int kStripWidth = 92;

    // The LCD's colours: a backlit panel, light pixels, the cursor inverted.
    // The ProMix 01's hardware look: its yellow-green LCD with dark pixels.
    const hw::Look& look() { return hw::Look::promix(); }
    const juce::Colour kLcd = hw::Look::promix().lcd, kLcdFrame = hw::Look::promix().lcd.darker (0.2f),
                       kPixel = hw::Look::promix().lcdPixel, kPixelDim = hw::Look::promix().lcdDim;
    // Its LEDs: SEL and ON red; its function keys' colours.
    const juce::Colour kSelLed (0xffff3030), kOnLed (0xffff3030), kOrangeKey (0xfff7ae6e), kBlueKey (0xffd2d9e6),
                       kGreenKey (0xffcbe2ca); // sampled from the owner's photos, the glare taken off

    // Parameter numbers (User's Guide, Add-5 to Add-15).
    constexpr int kChOn = 22, kChPan = 44, kSendLevel = 68, kSendPre = 136, kSend34Pan = 140, kCue = 157, kPhase = 179;
    constexpr int kEqOn = 196, kEq = 216, kPairFlag = 396, kFxType = 404, kFxParam = 406, kCompType = 446, kCompPatch = 449;
    constexpr int kCompKey = 452, kCompIn = 455, kCompOn = 458, kCompParam = 461, kSend34Flag = 476, kOsc = 477, kCueMode = 483;
    constexpr int kGroup = 484, kPanMode = 501, kGroupSelect = 502, kPairExecute = 503, kPatchPointSt = 511, kSend34Exec = 514;

    juce::Font lcdFont (float size, bool bold = false) { return type::font (size, bold); }

    // The LCD is 240 x 64 dots (counted on the owner's console): the pages are laid out
    // in the component's pixels, drawn on a bitmap one dot to a pixel, and shown as dots.
    constexpr int kLcdDotsW = 240, kLcdDotsH = 64, kPixelsPerDot = 3;
    // Sampled from the LCD photos; the FUNCTION / MEMORY / SEL CH text is paler than the page's in all four.
    const juce::Colour kDotBack (0xffa9e406), kDotInk (0xff356000), kDotInkPale (0xff4f7c04);
    // The pages are laid out on a fixed 840 x 224 and printed on the dots.
    constexpr float kLayoutW = 840.0f, kLayoutH = 224.0f;
    constexpr float dotsPerX = (float) kLcdDotsW / kLayoutW, dotsPerY = (float) kLcdDotsH / kLayoutH;

    // Measured off the User's Guide's LCD pictures and the owner's LCD photos (Sidecar's transcription of the dots).
    const char* const kStampMeterNums[] = { "..#....##....##.....#.........####....#...####...##..........##...#..#...#..#.#..#........#..#..#..#..#.###.#..#..", ".##...#..#..#..#...##.........#......#.......#..#..#........#..#..#.#.#.##.##.#.#.#.......#.#.#.#.##..#.#...#.#.#.", "..#...#..#.....#..#.#.........###...#.......#...#..#........#..#..#.#.#..#..#.#.#.#.......#...#.##.#..#.###.#.#...", "..#.....#....##...#.#............#..###....#.....##..........###..#.#.#..#..#.#...#.......#..#..##.#..#.#.#.#.##..", "..#....#.......#..####...........#..#..#...#....#..#...........#..#.#.#..#..#.#..#........#...#.#####.#...#.#.#.#.", "..#...#.....#..#....#.........#..#..#..#...#....#..#..........#...#.#.#..#..#.#.#.........#.#.#.#..#..#.#.#.#.#.#.", ".###..####...##.....#..........##....##....#.....##..........#....#..#...#..#.#.###.......#..#..#..#..#..#..#..#.." };
    const char* const kStampStin[] = { "..############....", "..#..........#....", "..#....#.....#....", "..#....##....#....", "..#..#####...#....", "..#..######..#....", "..#..#####...#....", "..#....##....#....", "..#....#..####....", "..#.......###.....", "..#.......##......", "..#########.......", "..................", ".##..###..#.#..#..", "#..#..#...#.##.#..", "#.....#...#.##.#..", ".##...#...#.#.##..", "...#..#...#.#.##..", "#..#..#...#.#..#..", ".##...#...#.#..#.." };
    const char* const kStampScale[] = { ".##..#...#.###..", "#..#.#...#.#..#.", "#....#...#.#..#.", "#....#...#.###..", "#..#.#...#.#....", ".##..###.#.#....", "................", "................", "...#....#...##..", "...#...##..#..#.", ".#####..#.....#.", "...#....#....#..", "...#....#...#...", ".......###.####.", "................", "................", "...#........##..", "...#.......#..#.", ".#####.....###..", "...#.......#..#.", "...#.......#..#.", "............##..", "................", "................", "............##..", "...........#..#.", "...........#..#.", "...........#..#.", "...........#..#.", "............##..", "................", "................", "........#...##..", ".......##..#..#.", ".####.#.#..#..#.", "......####.#..#.", "........#..#..#.", "........#...##.." };
    const char* const kStampAx100[] = { "#.###.###", "#.#.#.#.#", "#.#.#.#.#", "#.#.#.#.#", "#.###.###" };
    const char* const kStampAx1k[] = { "#...###.#..#", "#...#.#.#.#.", "#...#.#.##..", "#...#.#.#.#.", "#.#.###.#..#" };
    const char* const kStampAx10k[] = { "..#.###.#..#", "..#.#.#.#.#.", "..#.#.#.##..", "..#.#.#.#.#.", "..#.###.#..#" };
    const char* const kStampOval[] = { "...#############...", "..#.............#..", "..#.............##.", "...#...........###.", "....#############..", ".....###########..." };
    const char* const kStampGrOut[] = { "..##..###.....##..#..#.###...", ".#..#.#..#...#..#.#..#..#....", ".#....#..#...#..#.#..#..#....", ".#.##.###....#..#.#..#..#....", ".#..#.#.#....#..#.#..#..#....", "..###.#..#....##...##...#...." };
    // A fader, flashing in the FUNCTION area while the faders are sends (p.25; Sidecar's drawing).
    const char* const kStampFader[] = { "..#..", "..#..", "#####", "#...#", "#####", "..#..", "..#..", "..#.." };
    // SEL CH's stereo mark beside "STEREO" (pp.52-53; Sidecar's drawing): two arrows apart between two bars.
    const char* const kStampStereo[] = { "#.....#", "#.#.#.#", "##...##", "#.#.#.#", "#.....#" };
    const char* const kStampEdit[] = { "#########################", "###.....#....##.#.....###", "###.######.##.#.###.#####", "###....###.##.#.###.#####", "###.######.##.#.###.#####", "###.....#....##.###.#####", "#########################" };
    const char* const kStampPan[] = { ".................................###..", "#####....##...##..##............##....", "##..##..####..##..##........#...##....", "##..##.##..##.###.##.......#..######..", "##..##.##..##.###.##......#..##.##.##.", "#####..######.######.....#...##.##.##.", "##.....##..##.##.###....#....##.##.##.", "##.....##..##.##.###...#......######..", "##.....##..##.##..##..#.........##....", "##.....##..##.##..##............##....", "..............................###....." };
    // PHASE's N and R in their rings (p.20).
    const char* const kStampPhaseN[] = { "#....#", "##...#", "##...#", "#.#..#", "#..#.#", "#...##", "#...##", "#....#" };
    const char* const kStampPhaseR[] = { "#####.", "#....#", "#....#", "#####.", "#.#...", "#..#..", "#...#.", "#....#" };
    // GROUP's ST over its column, BAL ADJ's oval, the [SEL] key before SEL = GROUP (p.56).
    const char* const kStampGroupSt[] = { ".#...", "#.#.#", "#....", ".#..#", "..#.#", "#.#.#", ".#..#" };
    const char* const kStampBalOval[] = { "..###########...", ".#...........#..", "#.............#.", "#.............##", ".#...........###", "..#############.", "...###########.." };
    const char* const kStampSelKey[] = { ".############..", "#............##", "#.....##.....##", "#.....##.....##", "#............##", "#............##", "#............##",
                                         "#.##########.##", "#............##", ".##############", ".#############." };
    // PAIR's stereo mark in a paired box (p.58).
    const char* const kStampPaired[] = { "#.......#", "#.#...#.#", "#.#.#.#.#", "#.#...#.#", "#.......#" };
    struct DotGlyph { char c; const char* rows[10]; };
    const DotGlyph kTitleFont[] = {
        { '-', { ".....", ".....", ".....", ".....", "#####", ".....", ".....", ".....", ".....", "....." } },
        { '1', { ".##.", "###.", ".##.", ".##.", ".##.", ".##.", ".##.", ".##.", "####", "...." } },
        { '2', { ".####.", "##..##", "##..##", "....##", "...##.", "..##..", ".##...", "##....", "######", "......" } },
        { '3', { ".####.", "##..##", "##..##", "....##", "..###.", "....##", "##..##", "##..##", ".####.", "......" } },
        { '4', { "..###.", ".####.", "##.##.", "##.##.", "##.##.", "##.##.", "######", "...##.", "...##.", "......" } },
        { 'A', { "..##..", ".####.", "##..##", "##..##", "######", "##..##", "##..##", "##..##", "##..##", "......" } },
        { 'B', { "#####.", "##..##", "##..##", "##..##", "#####.", "##..##", "##..##", "##..##", "#####.", "......" } },
        { 'C', { ".####.", "##..##", "##..##", "##....", "##....", "##..##", "##..##", "##..##", ".####.", "......" } },
        { 'D', { "#####.", "##..##", "##..##", "##..##", "##..##", "##..##", "##..##", "##..##", "#####.", "......" } },
        { 'E', { "######", "##....", "##....", "##....", "#####.", "##....", "##....", "##....", "######", "......" } },
        { 'F', { "######", "##....", "##....", "##....", "#####.", "##....", "##....", "##....", "##....", "......" } },
        { 'G', { ".####.", "##..##", "##..##", "##....", "##.###", "##..##", "##..##", "##..##", ".#####", "......" } },
        { 'I', { "##", "##", "##", "##", "##", "##", "##", "##", "##", ".." } },
        { 'L', { "##....", "##....", "##....", "##....", "##....", "##....", "##....", "##....", "######", "......" } },
        { 'M', { "##...##", "###.###", "###.###", "#######", "##.#.##", "##.#.##", "##...##", "##...##", "##...##", "......." } },
        { 'N', { "##..##", "##..##", "###.##", "###.##", "######", "##.###", "##.###", "##..##", "##..##", "......" } },
        { 'O', { ".####.", "##..##", "##..##", "##..##", "##..##", "##..##", "##..##", "##..##", ".####.", "......" } },
        { 'P', { "#####.", "##..##", "##..##", "##..##", "#####.", "##....", "##....", "##....", "##....", "......" } },
        { 'Q', { ".####.", "##..##", "##..##", "##..##", "##..##", "##..##", "##..##", "##.###", ".####.", "....##" } },
        { 'R', { "#####.", "##..##", "##..##", "##..##", "#####.", "##..##", "##..##", "##..##", "##..##", "......" } },
        { 'S', { ".####.", "##..##", "##..##", "##....", ".####.", "....##", "##..##", "##..##", ".####.", "......" } },
        { 'T', { "######", "..##..", "..##..", "..##..", "..##..", "..##..", "..##..", "..##..", "..##..", "......" } },
        { 'U', { "##..##", "##..##", "##..##", "##..##", "##..##", "##..##", "##..##", "##..##", ".####.", "......" } },
        { 'Y', { "##..##", "##..##", "##..##", "##..##", ".####.", "..##..", "..##..", "..##..", "..##..", "......" } },
    };
    const DotGlyph kSmallFont[] = {
        { ' ', { "...", "...", "...", "...", "..." } },
        { '.', { ".", ".", ".", ".", "#" } },
        { '/', { "....#", "...#.", "..#..", ".#...", "#...." } },
        { ':', { "##", "##", "..", "##", "##" } },
        { '@', { ".###.", "#...#", "#.#.#", "#..#.", ".##.#" } },
        { 'A', { ".###.", "#...#", "#####", "#...#", "#...#" } },
        { 'B', { "####.", ".#..#", ".###.", ".#..#", "####." } }, // BAL ADJ (p.56)
        { 'C', { ".####", "#....", "#....", "#....", ".####" } },
        { 'D', { "####.", ".#..#", ".#..#", ".#..#", "####." } },
        { 'E', { "#####", "#....", "####.", "#....", "#####" } },
        { 'F', { "#####", "#....", "####.", "#....", "#...." } },
        { 'G', { ".####", "#....", "#.###", "#...#", ".####" } },
        { 'H', { "#...#", "#...#", "#####", "#...#", "#...#" } },
        { 'I', { "###", ".#.", ".#.", ".#.", "###" } },
        { 'J', { "..###", "...#.", "...#.", "#..#.", ".##.." } },
        { 'K', { "#..##", "#.#..", "##...", "#.#..", "#..##" } },
        { 'L', { "#....", "#....", "#....", "#....", "#####" } },
        { 'M', { "#...#", "##.##", "#.#.#", "#...#", "#...#" } },
        { 'N', { "#...#", "##..#", "#.#.#", "#..##", "#...#" } },
        { 'O', { ".###.", "#...#", "#...#", "#...#", ".###." } },
        { 'P', { "####.", "#...#", "####.", "#....", "#...." } }, // PROTECT (p.65)
        { 'Q', { ".###..", "#...#.", "#.#.#.", "#..##.", ".###.#" } },
        { 'R', { "####.", "#...#", "####.", "#..#.", "#...#" } },
        { 'S', { ".####", "#....", ".###.", "....#", "####." } },
        { 'T', { "#####", "..#..", "..#..", "..#..", "..#.." } },
        { 'U', { "#...#", "#...#", "#...#", "#...#", ".###." } },
        { 'V', { "#...#", "#...#", "#...#", ".#.#.", "..#.." } },
        { 'W', { "#...#", "#...#", "#.#.#", "#.#.#", ".#.#." } },
        { 'X', { "#...#", ".#.#.", "..#..", ".#.#.", "#...#" } },
        { 'o', { ".###.", "#...#", "#...#", "#...#", ".###." } },
    };
    struct Glyph57 { char c; uint8_t columns[5]; };
    const Glyph57 kOwnGlyphs[] = {
        { 'D', { 0x41, 0x7F, 0x41, 0x41, 0x3E } },
        { 'N', { 0x7F, 0x06, 0x08, 0x30, 0x7F } },
        { 'S', { 0x26, 0x49, 0x49, 0x49, 0x32 } },
        { 's', { 0x58, 0x54, 0x54, 0x54, 0x64 } },
        { 'h', { 0x7F, 0x10, 0x08, 0x08, 0x70 } }, // its arch a row lower (MIDI SETUP's "Tx Ch:", p.81)
        { 'B', { 0x41, 0x7F, 0x49, 0x49, 0x36 } },
        { 'm', { 0x7C, 0x04, 0x78, 0x04, 0x78 } },
        { 'G', { 0x3E, 0x41, 0x41, 0x49, 0x7A } },
        { 'c', { 0x38, 0x44, 0x44, 0x44, 0x28 } },
        { 'k', { 0x00, 0x7F, 0x10, 0x28, 0x44 } },
        { 'W', { 0x7F, 0x20, 0x18, 0x20, 0x7F } },
        { 'y', { 0x0E, 0x50, 0x50, 0x48, 0x3E } },
        { 'g', { 0x0C, 0x52, 0x52, 0x4C, 0x3E } },
        { 'u', { 0x3C, 0x40, 0x40, 0x3C, 0x40 } },
        { '!', { 0x00, 0x00, 0x4F, 0x00, 0x00 } },
        { 'f', { 0x00, 0x08, 0x7E, 0x09, 0x02 } },
    };


    /** The LCD's lettering for a size the page asked for: a 3 x 5 font; its 5 x 7; the
        5 x 7 made taller and bold (the function's name); the 5 x 7 three times over. */
    struct DotSize
    {
        int advance, rows, widen;
        bool tiny, bold;
    };
    constexpr DotSize kDotTiny { 4, 5, 1, true, false }, kDotNormal { 6, 7, 1, false, false }, kDotTall { 7, 8, 1, false, true }, kDotBig { 12, 18, 2, false, false };

    DotSize dotSizeFor (float fontHeight) noexcept
    {
        // A Font's height is about 0.78 of the size it was asked for.
        return fontHeight < 10.0f ? kDotTiny : fontHeight < 20.0f ? kDotNormal : fontHeight < 30.0f ? kDotTall : kDotBig;
    }

    DotSize smaller (const DotSize& d) noexcept
    {
        return d.widen == 2 ? kDotTall : d.bold ? kDotNormal : kDotTiny;
    }

    /** The text in what the LCD's fonts can print. */
    juce::String dotPrintable (const juce::String& s)
    {
        juce::String out;
        for (auto p = s.getCharPointer(); ! p.isEmpty();)
        {
            const auto c = p.getAndAdvance();
            if ((c >= 32 && c <= 126) || c == '\n') // a line break stays: dotText prints line by line
                out += juce::String::charToString (c);
            else if (c == 0x221e)
                out += "oo";
            else if (c == 0xf8 || c == 0xd8)
                out += juce::String::charToString ((juce::juce_wchar) 127); // the phase sign (dotStamp's)
            else if (c == 0x2192 || c == 0x25b6)
                out += ">";
            else if (c == 0x2190 || c == 0x25c0)
                out += "<";
            else if (c == 0x2013 || c == 0x2014)
                out += "-";
            else
                out += " ";
        }
        return out;
    }

    int dotLineWidth (const juce::String& line, const DotSize& d) noexcept
    {
        return line.isEmpty() ? 0 : line.length() * d.advance - (d.advance - (d.tiny ? 3 : 5 * d.widen) - (d.bold ? 1 : 0));
    }

    void dotStamp (juce::Graphics& g, juce::juce_wchar c, int x, int y, const DotSize& d)
    {
        const auto dot = [&g] (int px, int py)
        {
            g.fillRect (juce::Rectangle<float> ((float) px / dotsPerX, (float) py / dotsPerY, 1.0f / dotsPerX, 1.0f / dotsPerY));
        };
        if (d.tiny)
        {
            const auto* glyph = dots::tinyGlyph (c == 127 ? (juce::juce_wchar) '0' : c);
            for (int col = 0; col < 3; ++col)
                for (int row = 0; row < 5; ++row)
                    if ((glyph[col] >> row) & 1)
                        dot (x + col, y + row);
            return;
        }
        static const uint8_t plainZero[5] = { 0x3E, 0x41, 0x41, 0x41, 0x3E };
        static const uint8_t phase[5] = { 0x1C, 0x22, 0x7F, 0x22, 0x1C }; // PAN's sign, a ring with a stroke through it
        const uint8_t* own = nullptr;
        if (d.widen == 1)
            for (auto& o : kOwnGlyphs)
                if ((juce::juce_wchar) o.c == c)
                    own = o.columns; // the ProMix's own letter shapes
        const auto* glyph = c == 127 ? phase : c == '0' && d.widen > 1 ? plainZero : own != nullptr ? own : dots::kFont5x7[c >= 32 && c <= 126 ? (int) c - 32 : 0];
        for (int y1 = 0; y1 < d.rows; ++y1)
        {
            const int row = y1 * 7 / d.rows;
            for (int col = 0; col < 5; ++col)
                if ((glyph[col] >> row) & 1)
                    for (int w = 0; w < d.widen + (d.bold ? 1 : 0); ++w)
                        dot (x + col * d.widen + w, y + y1);
        }
    }

    void dotRect (juce::Graphics& g, int x, int y, int w, int h)
    {
        if (w > 0 && h > 0)
            g.fillRect (juce::Rectangle<float> ((float) x / dotsPerX, (float) y / dotsPerY, (float) w / dotsPerX, (float) h / dotsPerY));
    }

    void dotFrame (juce::Graphics& g, int x, int y, int w, int h)
    {
        dotRect (g, x, y, w, 1);
        dotRect (g, x, y + h - 1, w, 1);
        dotRect (g, x, y, 1, h);
        dotRect (g, x + w - 1, y, 1, h);
    }

    /** A bitmap of the LCD's, '#' a dot. */
    template <size_t N>
    void dotBitmap (juce::Graphics& g, const char* const (&rows)[N], int x, int y)
    {
        for (size_t r = 0; r < N; ++r)
            for (int c = 0; rows[r][c] != 0; ++c)
                if (rows[r][c] == '#')
                    dotRect (g, x + c, y + (int) r, 1, 1);
    }

    /** The LCD's 5 x 7 at its own pitch of six dots. */
    void dotLabel (juce::Graphics& g, const juce::String& s, int x, int y)
    {
        const auto text = dotPrintable (s);
        for (auto c = text.getCharPointer(); ! c.isEmpty(); x += 6)
            dotStamp (g, c.getAndAdvance(), x, y, kDotNormal);
    }

    /** Lays out (and, with a Graphics, prints) a variable-width dot font; returns the width. */
    template <size_t N>
    int fontLayout (const DotGlyph (&font)[N], int rows, int missing, bool digitGap, juce::Graphics* g, const juce::String& s, int x, int y)
    {
        const int start = x;
        juce::juce_wchar last = 0;
        for (auto p = s.getCharPointer(); ! p.isEmpty();)
        {
            const auto c = p.getAndAdvance();
            const DotGlyph* glyph = nullptr;
            for (auto& candidate : font)
                if ((juce::juce_wchar) candidate.c == c)
                    glyph = &candidate;
            if (glyph == nullptr)
            {
                x += missing;
                continue;
            }
            if (digitGap && juce::CharacterFunctions::isDigit (c) && juce::CharacterFunctions::isLetter (last))
                ++x; // a digit after a letter stands a dot further off (SEND1)
            int width = 0;
            while (glyph->rows[0][width] != 0)
                ++width;
            if (g != nullptr)
                for (int r = 0; r < rows; ++r)
                    for (int col = 0; col < width; ++col)
                        if (glyph->rows[r][col] == '#')
                            dotRect (*g, x + col, y + r, 1, 1);
            x += width + 1;
            last = c;
        }
        return x - start - 1;
    }

    int dotTitleWidth (const juce::String& s) { return fontLayout (kTitleFont, 10, 4, true, nullptr, s, 0, 0); }
    void dotTitle (juce::Graphics& g, const juce::String& s, int x, int y) { fontLayout (kTitleFont, 10, 4, true, &g, s, x, y); }
    int dotSmallWidth (const juce::String& s) { return fontLayout (kSmallFont, 5, 6, false, nullptr, s, 0, 0); }
    void dotSmall (juce::Graphics& g, const juce::String& s, int x, int y) { fontLayout (kSmallFont, 5, 6, false, &g, s, x, y); }

    // A meter's caption (RTN1 L R: p.32; GR OUT: p.72): six dots tall. The 2 is Sidecar's, in their style.
    const DotGlyph kCaptionFont[] = {
        { '1', { ".#.", "##.", ".#.", ".#.", ".#.", "###" } },
        { '2', { ".##.", "#..#", "...#", "..#.", ".#..", "####" } },
        { 'G', { ".##.", "#..#", "#...", "#.##", "#..#", ".###" } },
        { 'L', { "#...", "#...", "#...", "#...", "#...", "####" } },
        { 'N', { "#..#", "##.#", "##.#", "#.##", "#..#", "#..#" } },
        { 'O', { ".##.", "#..#", "#..#", "#..#", "#..#", ".##." } },
        { 'R', { "###.", "#..#", "#..#", "###.", "#.#.", "#..#" } },
        { 'T', { "###", ".#.", ".#.", ".#.", ".#.", ".#." } },
        { 'U', { "#..#", "#..#", "#..#", "#..#", "#..#", ".##." } },
    };
    // SEND3's name under its meter (p.45): seven dots tall. The 4 and the - are Sidecar's, in its style.
    const DotGlyph kSendFont[] = {
        { '-', { "...", "...", "...", "###", "...", "...", "..." } },
        { '3', { ".##.", "#..#", "...#", ".##.", "...#", "#..#", ".##." } },
        { '4', { "..#.", ".##.", "#.#.", "#.#.", "####", "..#.", "..#." } },
        { 'D', { "##..", "#.#.", "#..#", "#..#", "#..#", "#.#.", "##.." } },
        { 'E', { "####", "#...", "#...", "###.", "#...", "#...", "####" } },
        { 'N', { "#..#", "##.#", "##.#", "#.##", "#.##", "#..#", "#..#" } },
        { 'S', { ".###", "#...", "#...", ".##.", "...#", "...#", "###." } },
        { 'A', { ".##.", "#..#", "#..#", "####", "#..#", "#..#", "#..#" } }, // PAN under its link (p.46)
        { 'P', { "###.", "#..#", "#..#", "###.", "#...", "#...", "#..." } },
        { '1', { ".#.", "##.", ".#.", ".#.", ".#.", ".#.", "###" } }, // METER's second page (p.19)
        { '2', { ".##.", "#..#", "...#", "..#.", ".#..", "#...", "####" } },
        { '6', { ".##.", "#..#", "#...", "###.", "#..#", "#..#", ".##." } },
        { 'C', { ".##.", "#..#", "#...", "#...", "#...", "#..#", ".##." } },
        { 'H', { "#..#", "#..#", "#..#", "####", "#..#", "#..#", "#..#" } },
        { 'I', { "#", "#", "#", "#", "#", "#", "#" } },
        { 'R', { "###.", "#..#", "#..#", "###.", "#.#.", "#..#", "#..#" } },
        { 'T', { "###", ".#.", ".#.", ".#.", ".#.", ".#.", ".#." } },
    };
    void dotCaption (juce::Graphics& g, const juce::String& s, int x, int y) { fontLayout (kCaptionFont, 6, 3, false, &g, s, x, y); }
    void dotSendName (juce::Graphics& g, const juce::String& s, int x, int y) { fontLayout (kSendFont, 7, 3, false, &g, s, x, y); }

    /** A box of dots with `s` cut out of it: the cursor's. */
    void dotInverse (juce::Graphics& g, int x, int y, int w, int h, const juce::String& s, int tx, int ty)
    {
        g.setColour (kPixel);
        dotRect (g, x, y, w, h);
        g.setColour (kLcd);
        dotLabel (g, s, tx, ty);
        g.setColour (kPixel);
    }

    /** A key along a page's bottom (STORE, RECALL, EDIT, EXIT): framed, thick along its
        right and its bottom; inverted under the cursor (the COMP photo). */
    void dotKey (juce::Graphics& g, int x, int w, const juce::String& name, bool focused)
    {
        if (focused)
        {
            dotInverse (g, x, 51, w, 12, name, x + 2, 53);
            return;
        }
        dotFrame (g, x, 51, w, 12);
        dotRect (g, x + w, 52, 1, 12); // a second line outside the frame
        dotRect (g, x + 1, 63, w, 1);
        dotLabel (g, name, x + 2, 53);
    }

    /** A meter's lit segments: six dots tall over each of its rules, from the rule at `rule` up. */
    void dotBands (juce::Graphics& g, int x, int rule, int w, int lit)
    {
        for (int b = 0; b < lit; ++b)
            dotRect (g, x, rule - 6 - 8 * b, w, 6);
    }

    /** The rule along a page's bottom, short of the RTN / SEND marks (the METER photo). */
    void dotBottomRule (juce::Graphics& g) { dotRect (g, 56, 48, 179, 1); }

    /** A UTILITY or MIDI page's name over its hatched bar (the guide's pictures, pp.80-91):
        a dot wherever x + y is even across columns 56-232, rows 0-6, and the name in the
        5 x 7 centred over it, three dots clear each side. */
    void dotHatchTitle (juce::Graphics& g, const juce::String& name)
    {
        const int n = name.length();
        const int x0 = 146 - 3 * n - (n & 1), x1 = x0 + 6 * n - 2; // the name's first and last columns (pp.80-87)
        for (int y = 0; y < 7; ++y)
            for (int x = 56 + (y & 1); x <= 232; x += 2)
                if (x < x0 - 3 || x > x1 + 3)
                    dotRect (g, x, y, 1, 1);
        dotLabel (g, name, x0, 0);
    }

    /** The width of `s` on the LCD, in the component's pixels. */
    float dotWidth (const juce::Font& font, const juce::String& s)
    {
        return (float) dotLineWidth (dotPrintable (s), dotSizeFor (font.getHeight())) / dotsPerX;
    }

    /** Prints as Graphics::drawText would, in the Graphics' colour, on the LCD's dots. */
    template <typename Number, typename... Ignored>
    void dotText (juce::Graphics& g, const juce::String& source, juce::Rectangle<Number> area, juce::Justification j, Ignored...)
    {
        const auto r = area.toFloat();
        auto lines = juce::StringArray::fromLines (dotPrintable (source));
        lines.removeEmptyStrings (false);
        auto size = dotSizeFor (g.getCurrentFont().getHeight());
        const float boxW = r.getWidth() * dotsPerX, boxH = r.getHeight() * dotsPerY;
        const auto widest = [&lines] (const DotSize& d)
        {
            int w = 0;
            for (const auto& l : lines)
                w = juce::jmax (w, dotLineWidth (l, d));
            return w;
        };
        const auto height = [&lines] (const DotSize& d) { return lines.size() * d.rows + lines.size() - 1; };
        while (! size.tiny && ((float) widest (size) > boxW + 1.0f || (float) height (size) > boxH + 1.5f))
            size = smaller (size);
        const int total = lines.size() * size.rows + (lines.size() - 1) * 1;
        const int y0 = juce::roundToInt (j.testFlags (juce::Justification::top)      ? r.getY() * dotsPerY
                                         : j.testFlags (juce::Justification::bottom) ? r.getBottom() * dotsPerY - (float) total
                                                                                     : r.getY() * dotsPerY + (boxH - (float) total) * 0.5f);
        for (int n = 0; n < lines.size(); ++n)
        {
            // A little too wide (a two-digit number in its narrow column) prints anyway.
            const auto line = (float) dotLineWidth (lines[n], size) > boxW * 1.5f ? lines[n].substring (0, juce::jmax (1, juce::roundToInt (boxW + 1.0f) / size.advance)) : lines[n];
            const int w = dotLineWidth (line, size);
            int x = juce::roundToInt (j.testFlags (juce::Justification::right)                 ? r.getRight() * dotsPerX - (float) w
                                      : j.testFlags (juce::Justification::horizontallyCentred) ? r.getX() * dotsPerX + (boxW - (float) w) * 0.5f
                                                                                               : r.getX() * dotsPerX);
            for (auto c = line.getCharPointer(); ! c.isEmpty(); x += size.advance)
                dotStamp (g, c.getAndAdvance(), x, y0 + n * (size.rows + 1), size);
        }
    }

    // TITLE EDIT's characters (the console's set, as far as Sidecar's fonts draw them).
    const juce::String kTitleChars = " ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789!\"#$%&'()*+,-./:;<=>?@[]_";

    /** The RBJ biquad magnitude (dB) at `f` of a bell or shelf (the ProMix EQ's
        bands as livedaw_dsp designs them), for the EQ function's curve. */
    double bandDb (double f, double fc, double gainDb, double q, int shape) // 0 bell, 1 low shelf, 2 high shelf
    {
        constexpr double sr = 48000.0, pi = 3.14159265358979323846;
        const double A = std::pow (10.0, gainDb / 40.0), w0 = 2.0 * pi * fc / sr, cw = std::cos (w0), sw = std::sin (w0);
        const double alpha = sw / (2.0 * (shape == 0 ? q : 0.7071067811865476));
        double b0, b1, b2, a0, a1, a2;
        if (shape == 0)
        {
            b0 = 1 + alpha * A, b1 = -2 * cw, b2 = 1 - alpha * A, a0 = 1 + alpha / A, a1 = -2 * cw, a2 = 1 - alpha / A;
        }
        else
        {
            const double s = shape == 1 ? -1.0 : 1.0, r = 2.0 * std::sqrt (A) * alpha;
            b0 = A * ((A + 1) + s * (A - 1) * cw + r);
            b1 = -2 * s * A * ((A - 1) + s * (A + 1) * cw);
            b2 = A * ((A + 1) + s * (A - 1) * cw - r);
            a0 = (A + 1) - s * (A - 1) * cw + r;
            a1 = 2 * s * ((A - 1) - s * (A + 1) * cw);
            a2 = (A + 1) - s * (A - 1) * cw - r;
        }
        const double w = 2.0 * pi * f / sr;
        const std::complex<double> z1 = std::polar (1.0, -w), z2 = z1 * z1;
        const auto h = (b0 + b1 * z1 + b2 * z2) / (a0 + a1 * z1 + a2 * z2);
        return 20.0 * std::log10 (std::max (1e-9, std::abs (h)));
    }

    // The EQ tables (livedaw_dsp::promix: LOW_FREQS, MID_FREQS, HIGH_FREQS).
    constexpr float kMid[] = { 32, 36, 40, 45, 50, 56, 60, 70, 80, 90, 100, 110, 125, 140, 160, 180, 200, 220, 250, 280, 315,
                               360, 400, 450, 500, 560, 630, 700, 800, 900, 1000, 1100, 1250, 1400, 1600, 1800, 2000, 2200,
                               2500, 2800, 3200, 3600, 4000, 4500, 5000, 5600, 6300, 7000, 8000, 9000, 10000, 11000, 12000,
                               14000, 16000, 18000 };
    constexpr double kQ[] = { 8.65, 5.76, 4.32, 2.87, 1.90, 1.41, 0.92, 0.67, 0.40 };

    /** The LCD's level meters step through the five rows of their scale (the owner's
        console, METER and COMP pages): -40, 0, +6, +12, CLIP (0 at -20 dBFS). How many
        rows are lit at `db`. */
    int meterBands (float db) noexcept
    {
        int lit = 0;
        for (float mark : { -60.0f, -20.0f, -14.0f, -8.0f, -0.1f })
            lit += db >= mark ? 1 : 0;
        return lit;
    }
} // namespace

namespace promix
{
    //==========================================================================
    Fader::Fader (UiContext& c, const Theme& t) : ctx (c), theme (t) {}

    void Fader::setParam (int n)
    {
        param = n;
        refresh();
        repaint();
    }

    void Fader::refresh()
    {
        const bool local = isLocal && isLocal();
        const int now = local ? (getLocal ? juce::jlimit (0, 127, getLocal()) : 0) : param >= 0 ? juce::jmax (0, ctx.engine.getProMix().get (param)) : 0;
        if (now != step)
        {
            step = now;
            repaint();
        }
    }

    juce::Rectangle<float> Fader::track() const noexcept
    {
        // The slot runs down the strip's middle, under its keys (the panel photos).
        return getLocalBounds().toFloat().withTrimmedTop (56.0f).withTrimmedBottom (54.0f);
    }

    float Fader::yOf (int s) const noexcept
    {
        const auto t = track();
        return t.getBottom() - t.getHeight() * (float) s / 127.0f;
    }

    void Fader::moveTo (int s)
    {
        s = juce::jlimit (0, 127, s);
        if (isLocal && isLocal())
        {
            if (onLocal && s != step)
            {
                onLocal (s);
                refresh();
            }
            return;
        }
        if (param < 0 || s == step)
            return;
        ctx.engine.getProMix().set (param, s);
        refresh();
    }

    void Fader::paint (juce::Graphics& g)
    {
        const auto t = track();
        const float cx = t.getCentreX();
        // The panel's scale: 6, 0, 5, 10, 20, 40, 60 and oo beside the slot.
        const auto& law = ctx.engine.getFaderLaw();
        g.setFont (type::font (type::kCaption));
        const std::pair<float, const char*> scale[] = { { 6.0f, "6" },    { 0.0f, "0" },    { -5.0f, "5" }, { -10.0f, "10" },
                                                        { -20.0f, "20" }, { -40.0f, "40" }, { -60.0f, "60" } };
        for (auto [db, text] : scale)
        {
            const float y = t.getBottom() - t.getHeight() * law.toPosition (db);
            hw::silk (g, juce::Rectangle<float> (0.0f, y - 7.0f, 22.0f, 14.0f), text, look(), 10.0f, juce::Justification::centredRight, true);
            // Short at the left of the slot, longer at its right, 0 heavier.
            g.setColour (look().silk.withAlpha (0.8f));
            const float heavy = db == 0.0f ? 2.5f : 1.0f;
            g.fillRect (juce::Rectangle<float> (24.0f, y - heavy * 0.5f, cx - 12.0f - 24.0f, heavy));
            g.fillRect (juce::Rectangle<float> (cx + 12.0f, y - heavy * 0.5f, 26.0f, heavy));
        }
        // The unlabelled ticks between (3, 2.5, 7.5, 15 and 30 down).
        g.setColour (look().silk.withAlpha (0.7f));
        for (float db : { 3.0f, -2.5f, -7.5f, -15.0f, -30.0f })
        {
            const float y = t.getBottom() - t.getHeight() * law.toPosition (db);
            g.fillRect (juce::Rectangle<float> (27.0f, y - 0.5f, cx - 12.0f - 27.0f, 1.0f));
            g.fillRect (juce::Rectangle<float> (cx + 12.0f, y - 0.5f, 20.0f, 1.0f));
        }
        hw::silk (g, juce::Rectangle<float> (0.0f, t.getBottom() - 7.0f, 22.0f, 14.0f), juce::String (juce::CharPointer_UTF8 ("\xe2\x88\x9e")), look(),
                  10.0f, juce::Justification::centredRight, true);
        {
            // The slot is wide (about a sixth of the strip), black with a lit left wall, and
            // runs on above the 6 (the panel photos).
            const auto slot = juce::Rectangle<float> (cx - 6.0f, t.getY() - 28.0f, 12.0f, t.getHeight() + 32.0f);
            g.setColour (juce::Colour (0xff0e0e0f));
            g.fillRoundedRectangle (slot, 2.5f);
            g.setColour (juce::Colour (0xff3b3833));
            g.fillRoundedRectangle (slot.withWidth (5.0f).withTrimmedTop (2.0f), 1.5f);
        }
        if (param < 0)
            return;
        // ST IN's cap light blue, RTN / SEND's salmon, ST OUT's dark grey (the console's).
        const auto capColour = param == 16 ? juce::Colour (0xff9fb3d6)
                             : param >= 17 && param <= 20 ? juce::Colour (0xffe8a294)
                             : param == 21 ? juce::Colour (0xff55585c) : juce::Colour (0xffe0d6ba);
        // Never over the printed numbers (they end 22 px from the strip's edge): a narrower cap on a narrow strip.
        const float capHalf = juce::jlimit (10.0f, 22.0f, cx - 28.0f);
        hw::ribbedFaderCap (g, cx, yOf (step), capHalf, 46.0f, 18.0f * capHalf / 22.0f, capColour);
    }

    void Fader::mouseDown (const juce::MouseEvent&)
    {
        dragStart = step;
    }

    void Fader::mouseDrag (const juce::MouseEvent& e)
    {
        const float perStep = track().getHeight() / 127.0f;
        moveTo (dragStart - juce::roundToInt ((float) e.getDistanceFromDragStartY() / perStep));
    }

    void Fader::mouseDoubleClick (const juce::MouseEvent&)
    {
        moveTo (juce::roundToInt (ctx.engine.getFaderLaw().toPosition (0.0f) * 127.0f)); // 0 dB
    }

    void Fader::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
    {
        moveTo (step + (w.deltaY > 0 ? 1 : -1));
    }

    //==========================================================================
    Display::Display (UiContext& c, const Theme& t) : ctx (c), theme (t), pm (c.engine.getProMix())
    {
        build();
    }

    Display::~Display() = default;

    /** The UTILITY and MIDI menus, as p.96's map lists them; INITIALIZE is Sidecar's
        (the console's initialization is at power on, STORE and INC+ held: p.92). */
    const char* const kUtilityItems[] = { "OSCILLATOR", "SEND3,4 CONFIGURATION", "OUTPUT COMP PATCH POINT", "MEMORY PROTECT", "BATTERY CHECK",
                                          "INITIALIZE" };
    const char* const kMidiItems[] = { "MIDI SETUP", "PROGRAM CHANGE ASSIGN", "CONTROL CHANGE ASSIGN", "BULK DUMP/REQUEST", "LOCAL ON/OFF",
                                       "MEMORY CONTROL CHANGE OUT" };

    bool Display::isLocalOff() const
    {
        return function == Function::Midi && page == 5 && pm.isLocalOff(); // LOCAL ON/OFF, the MIDI menu's fifth item
    }

    bool Display::flashOn() const noexcept
    {
        // As the fader icon flashes: half a second on, half off.
        return flashPhase >= 0 ? flashPhase == 1 : (juce::Time::getMillisecondCounter() / 500) % 2 == 0;
    }

    bool Display::isFlashing (const Field& f) const
    {
        // Another program, memory, mode or option than the current one, chosen
        // and waiting for ENTER (pp.22, 34, 51, 58, 63, 72).
        if (! f.flashes || ! f.onEnter || f.pending < 0 || (! f.item && ! f.textOf))
            return false;
        const int current = f.get();
        return current >= 0 && f.pending != current;
    }

    bool Display::cancelBulk()
    {
        if (! bulkRunning)
            return false;
        bulkRunning = false;
        if (auto* midi = dynamic_cast<ProMixMidi*> (ctx.consoleMidi))
            midi->cancelBulk();
        return true;
    }

    void Display::savePanel()
    {
        ctx.settings.setValue (ProMixMidi::panelKey, pm.getPanelText());
    }

    void Display::saveBackup()
    {
        ProMixMidi::saveBackup (pm, ctx.settings);
    }

    bool Display::peakHold() const
    {
        return pm.peakHold();
    }

    void Display::setFunction (Function f)
    {
        // Another function cancels a bulk dump still going out (p.85).
        const bool cancelled = cancelBulk();
        leavingPage();
        enterArmed = false;
        confirmText.clear();
        if (f == function)
        {
            // Pressed again: the function's next page (PAN's two, then PHASE: pp.20, 26);
            // GROUP the next group (p.56); an EQ band's key its next value.
            if (f == Function::Pan && page == 0)
                page = 1;
            else if (f == Function::Pan)
            {
                function = Function::Phase;
                page = 0;
            }
            else if (f == Function::Phase)
                function = Function::Pan;
            else if (f == Function::Group)
                pm.set (kGroupSelect, (juce::jmax (0, pm.get (kGroupSelect)) + 1) % 4);
            else if (f == Function::Utility || f == Function::Midi)
                page = 0; // its key again: the menu (pp.65, 81)
            else if (f == Function::EqLow || f == Function::EqMid || f == Function::EqHigh)
            {
                const int band = f == Function::EqLow ? 0 : f == Function::EqMid ? 1 : 2;
                focus = 3 * band + ((focus / 3 == band ? focus % 3 : -1) + 1) % 3;
                repaint();
                return;
            }
            else
                page = (page + 1) % numPages();
        }
        else
        {
            if (function == Function::Group)
                pm.setBalAdj (false); // BAL ADJ is GROUP's
            popupText.clear(); // a message is its page's
            // SEND1's, SEND2's and COMP's EDIT come back if they weren't left (pp.32, 72).
            const auto edit = [] (Function x) { return x == Function::Send1 ? 0 : x == Function::Send2 ? 1 : x == Function::Comp ? 2 : -1; };
            if (edit (function) >= 0)
                editOpen[(size_t) edit (function)] = page == 1;
            function = f;
            page = edit (f) >= 0 && editOpen[(size_t) edit (f)] ? 1 : 0;
        }
        focus = 0;
        build();
        if (cancelled)
            showMessage ("BULK transmission\nwill be cancelled.");
    }

    void Display::leavingPage()
    {
        // OSC goes off when another function is chosen (p.90).
        if (function == Function::Utility && page == 1 && pm.get (kOsc) == 1)
            pm.set (kOsc, 0);
    }

    void Display::showMessage (const juce::String& text)
    {
        popupText = text;
        popupUntil = juce::Time::getMillisecondCounter() + 2000;
        repaint();
    }

    juce::String Display::getMessage() const
    {
        return juce::Time::getMillisecondCounter() < popupUntil ? popupText : juce::String();
    }

    void Display::askConfirm (const juce::String& question, std::function<void()> yes)
    {
        confirmText = question;
        confirmYes = std::move (yes);
        focus = 0;
        build();
    }

    void Display::setSelSend (int s)
    {
        s = s == 2 || s == 3 ? s : -1;
        if (s != selSend)
        {
            selSend = s;
            build(); // CUE's page is a send's (p.53)
        }
        repaint();
    }

    int Display::cueStrip() const noexcept
    {
        if (selSend >= 0)
            return 17 + selSend; // SEND3 19, SEND4 20
        return eqStrip == 19 ? 21 : eqStrip;
    }

    int Display::numPages() const
    {
        switch (function)
        {
            // The menu (page 0), then its items in the map's order (p.96).
            case Function::Utility: return 1 + (int) std::size (kUtilityItems);
            case Function::Midi:    return 1 + (int) std::size (kMidiItems);
            case Function::Meter:
            case Function::Pan:
            case Function::Send1:
            case Function::Send2:
            case Function::Comp:    return 2;
            case Function::Send3:
            case Function::Send4:   return pm.get (kSend34Flag) == 1 ? 2 : 1; // SEND3-4: its pans the second (p.47)
            case Function::Phase:
            case Function::Cue:
            case Function::EqLow:
            case Function::EqMid:
            case Function::EqHigh:
            case Function::Library:
            case Function::Group:
            case Function::Pair:
            case Function::MemoryStore:
            case Function::MemoryRecall:
            case Function::TitleEdit: return 1;
        }
        return 1;
    }

    void Display::editProgramName (int library, int n, int target)
    {
        nameFrom = function;
        nameLibrary = library;
        nameProgram = n;
        nameTarget = target;
        const auto name = pm.programName (library, n);
        for (int k = 0; k < 15; ++k)
            titleChars[(size_t) k] = juce::jmax (0, kTitleChars.indexOfChar (k < name.length() ? name[k] : ' '));
        function = Function::TitleEdit;
        page = 0;
        focus = 0;
        build();
    }

    Display::Field Display::exitField (juce::Rectangle<float> box)
    {
        // EXIT: back to the function's first page (an EDIT page's, pp.35, 76).
        Field f;
        f.label = "EXIT";
        f.style = Field::Style::Button;
        f.get = [] { return -1; };
        f.steps = [] { return 1; };
        f.text = [] { return juce::String(); };
        f.set = [this] (int) { setPage (0); };
        f.onEnter = true;
        f.pending = 0;
        f.box = box;
        return f;
    }

    Display::Field Display::storeField (int library, int first, int count, int target, juce::Rectangle<float> box)
    {
        Field f;
        f.label = "STORE";
        f.get = [] { return -1; };
        f.steps = [count] { return count; };
        f.text = [] { return juce::String ("ENTER"); };
        f.textOf = [this, library, first] (int v) { return juce::String (first + v + 1).paddedLeft ('0', 2) + " " + pm.programName (library, first + v); };
        f.set = [this, library, first, target] (int v) { editProgramName (library, first + v, target); };
        f.onEnter = true;
        f.pending = 0;
        f.box = box;
        return f;
    }

    void Display::editTitle (int m, const juce::String& title)
    {
        nameLibrary = -1;
        titleMemory = m;
        for (int k = 0; k < 8; ++k)
            titleChars[(size_t) k] = juce::jmax (0, kTitleChars.indexOfChar (k < title.length() ? title[k] : ' '));
        function = Function::TitleEdit;
        page = 0;
        focus = 0;
        build();
    }

    void Display::setPage (int p)
    {
        const bool cancelled = cancelBulk();
        leavingPage();
        enterArmed = false;
        page = juce::jlimit (0, numPages() - 1, p);
        focus = 0;
        build();
        if (cancelled)
            showMessage ("BULK transmission\nwill be cancelled.");
    }

    void Display::setProcessor (int p)
    {
        processor = (p % 3 + 3) % 3;
        build();
    }

    void Display::setEqStrip (int s)
    {
        const bool wasSend = selSend >= 0;
        selSend = -1;
        s = juce::jlimit (0, 19, s);
        if (s != eqStrip || wasSend)
        {
            eqStrip = s;
            build();
        }
        followStrip();
    }

    void Display::followStrip()
    {
        // A [SEL] picks its control on PAN (its display too) and PHASE (pp.20, 26).
        const int e = eqStrip;
        if (function == Function::Pan)
        {
            const int want = e < 16 ? 0 : 1;
            if (page != want)
            {
                page = want;
                build();
            }
            // A pair's one knob is its odd channel's; ST IN, RTN1, RTN2 their L, ST OUT its balance.
            const int at = e < 16 ? (pm.get (kPairFlag + e / 2) == 1 ? e & ~1 : e) : e == 19 ? 6 : 2 * (e - 16);
            focus = juce::jlimit (0, juce::jmax (0, (int) fields.size() - 1), at);
            repaint();
        }
        else if (function == Function::Phase && e <= 16)
        {
            focus = juce::jlimit (0, juce::jmax (0, (int) fields.size() - 1), e < 16 && pm.get (kPairFlag + e / 2) == 1 ? e & ~1 : e);
            repaint();
        }
    }

    namespace
    {
        /** A parameter's name as an EDIT page lists it (pp.35, 37-44, 76): the
            manual's own spellings ("Rev.time" as the LCD prints it, "Ini.Dly",
            "FB.Gain"), the rest in words with capitals ("Threshold", "Dly L"). */
        juce::String editName (const juce::String& label)
        {
            static const std::pair<const char*, const char*> names[] = {
                { "REV TIME", "Rev.Time" }, { "INI DLY", "Ini.Dly" }, { "MOD FREQ", "Mod.Freq" }, { "MOD DLY", "Mod.Dly" },
                { "MOD DEPTH", "Mod.Depth" }, { "REV DEPTH", "Rev.Depth" }, { "FB GAIN", "FB.Gain" }, { "FB DLY", "FB.Dly" },
                { "AM DEPTH", "AM Depth" }, { "PM DEPTH", "PM Depth" }, { "LPF", "LPF" }, { "HPF", "HPF" }, { "L/R DEPTH", "L/R Depth" },
                { "F/R DEPTH", "F/R Depth" } };
            for (auto [from, to] : names)
                if (label == from)
                    return to;
            juce::StringArray words;
            words.addTokens (label, " ", "");
            for (auto& w : words)
                w = w.length() <= 1 ? w : w.substring (0, 1) + w.substring (1).toLowerCase();
            return words.joinIntoString (" ");
        }

        /** A value as an EDIT page shows it: no space before the unit ("2.8s",
            "10ms", "0dB"), a ratio as "2:1". */
        juce::String editValue (const juce::String& label, juce::String text)
        {
            text = text.removeCharacters (" ");
            if (label == "RATIO" && text != "INF")
            {
                if (text.containsChar ('.'))
                    text = text.trimCharactersAtEnd ("0").trimCharactersAtEnd (".");
                return text + ":1";
            }
            if (text.startsWith ("+0") && text.removeCharacters ("+0.dB").isEmpty())
                return "0dB";
            return text;
        }
    }

    Display::Field Display::paramField (int n, juce::Rectangle<float> box, bool enter)
    {
        Field f;
        auto& p = pm;
        f.label = p.label (n);
        f.text = [&p, n] { return p.text (n); };
        f.get = [&p, n] { return p.get (n); };
        f.steps = [&p, n] { return p.steps (n); };
        f.set = [&p, n] (int v) { p.set (n, v); };
        f.textOf = [&p, n] (int v) { return p.text (n, v); };
        f.onEnter = enter;
        f.box = box;
        return f;
    }

    Display::Field Display::listField (const juce::String& label, int library, int count, int param, juce::Rectangle<float> box)
    {
        Field f = paramField (param, box, true);
        f.label = label;
        f.steps = [count] { return count; };
        auto& p = pm;
        f.item = [&p, library] (int i) { return juce::String (i + 1).paddedLeft ('0', 2) + " " + p.programName (library, i); };
        return f;
    }

    void Display::row (std::initializer_list<int> params, float y, float h, float x0, float x1, bool enter)
    {
        const float w = (x1 - x0) / (float) params.size();
        float x = x0;
        for (int n : params)
        {
            fields.push_back (paramField (n, { x, y, w, h }, enter));
            x += w;
        }
    }

    void Display::build()
    {
        fields.clear();
        scrollFirst = 0;
        const int e = eqStrip;
        if (confirmText.isNotEmpty())
        {
            // "Are you sure?": NO (the cursor's at first) and YES; ENTER on either (pp.82, 84).
            for (int k = 0; k < 2; ++k)
            {
                Field f;
                f.label = k == 0 ? "NO" : "YES";
                f.style = Field::Style::Button;
                f.get = [] { return -1; };
                f.steps = [] { return 1; };
                f.text = [] { return juce::String(); };
                f.set = [] (int) {};
                f.enterAction = [this, k]
                {
                    auto yes = std::move (confirmYes);
                    confirmText.clear();
                    confirmYes = nullptr;
                    if (k == 1 && yes)
                        yes();
                    focus = 0;
                    build();
                };
                f.box = { k == 0 ? 0.2f : 0.5f, 0.62f, 0.24f, 0.2f };
                fields.push_back (std::move (f));
            }
            focus = juce::jlimit (0, 1, focus);
            repaint();
            return;
        }
        switch (function)
        {
            case Function::Meter:
            {
                // PEAK HOLD: ENTER switches it.
                Field f;
                f.label = "PEAK HOLD";
                f.get = [this] { return peakHold() ? 1 : 0; };
                f.steps = [] { return 2; };
                f.set = [this] (int v)
                {
                    pm.setPeakHold (v != 0);
                    peaks.fill (0);
                    saveBackup();
                };
                f.text = [this] { return juce::String (peakHold() ? "ON" : "OFF"); };
                f.box = { 0.25f, 0.78f, 0.47f, 0.17f };
                f.style = Field::Style::Inline;
                fields.push_back (std::move (f));
                break;
            }
            case Function::Pan:
                if (page == 0)
                {
                    for (int ch = 0; ch < 16; ++ch)
                    {
                        auto f = paramField (kChPan + ch, { 0.1f * (float) (ch % 8), ch < 8 ? 0.0f : 0.35f, 0.1f, 0.35f });
                        f.style = Field::Style::Knob;
                        f.label = juce::String (ch + 1);
                        if (pm.get (kPairFlag + ch / 2) == 1)
                            f.span = ch % 2 == 0 ? 2 : 0;
                        fields.push_back (std::move (f));
                    }
                    // ENTER's oval, CONTROL: and under it GANG (the PAN photo).
                    auto mode = paramField (kPanMode, { 0.61f, 0.715f, 0.39f, 0.285f });
                    mode.label = "CONTROL";
                    mode.style = Field::Style::Paddle;
                    fields.push_back (std::move (mode));
                }
                else
                {
                    // ST IN's, RTN1's and RTN2's L and R knobs, ST OUT's balance, SEND3-4's
                    // as a stereo pair (p.47), their names over them (painted).
                    for (int k = 0; k < 6; ++k)
                    {
                        auto f = paramField (60 + k, { 0.1f * (float) k, 0.17f, 0.1f, 0.48f });
                        f.style = Field::Style::Knob;
                        f.label = k % 2 == 0 ? "L" : "R";
                        fields.push_back (std::move (f));
                    }
                    auto st = paramField (67, { 0.66f, 0.17f, 0.12f, 0.48f });
                    st.style = Field::Style::Knob;
                    st.label = "BAL";
                    fields.push_back (std::move (st));
                    if (pm.get (kSend34Flag) == 1)
                    {
                        auto s34 = paramField (66, { 0.81f, 0.17f, 0.12f, 0.48f });
                        s34.style = Field::Style::Knob;
                        s34.label = "BAL";
                        fields.push_back (std::move (s34));
                    }
                }
                break;
            case Function::Phase:
                // As p.20's picture: 1-8 beside the PAN link, 9-16 and ST IN under them;
                // the legend under the rule.
                for (int i = 0; i < 17; ++i)
                {
                    auto f = paramField (kPhase + i, dotBox (i < 16 ? 74 + 18 * (i % 8) : 218, i < 8 ? 1 : 25, 14, 23));
                    f.style = Field::Style::Circle;
                    f.label = i < 16 ? juce::String (i + 1) : juce::String ("STIN");
                    fields.push_back (std::move (f));
                }
                break;
            case Function::EqLow:
            case Function::EqMid:
            case Function::EqHigh:
            {
                const int focusBand = function == Function::EqLow ? 0 : function == Function::EqMid ? 1 : 2;
                for (int band = 0; band < 3; ++band)
                    for (int row = 0; row < 3; ++row)
                    {
                        const int what = row == 0 ? 1 : row == 1 ? 0 : 2; // G, F, Q
                        auto f = paramField (kEq + 20 * (3 * band + what) + e, { 0.232f + 0.2365f * (float) band, 0.6f + 0.118f * (float) row, 0.2365f, 0.118f });
                        f.style = Field::Style::Bare;
                        fields.push_back (std::move (f));
                    }
                {
                    auto on = paramField (kEqOn + e, { 0.0f, 0.47f, 0.135f, 0.485f });
                    on.label = "ON/\nOFF:"; // under ENTER's oval, on two lines (the EQ photo)
                    on.style = Field::Style::Value;
                    fields.push_back (std::move (on));
                }
                focus = juce::jlimit (0, (int) fields.size() - 1, focus == 0 ? 3 * focusBand : focus);
                break;
            }
            case Function::Library:
            {
                // As p.22's picture: four programs ("1.RESET"), the curve at the
                // right; STORE and RECALL along the bottom.
                Field f;
                auto& p = pm;
                f.text = [] { return juce::String(); };
                // The program last recalled or stored on the strip is the current one (its "=").
                f.get = [this] { return pm.eqCurrent (eqStrip); };
                f.steps = [] { return 50; };
                f.set = [&p, this] (int n)
                {
                    p.recallEq (eqStrip, n);
                    p.setEqCurrent (eqStrip, n);
                    if (eqStrip < 16 && p.get (kPairFlag + eqStrip / 2) == 1)
                        p.setEqCurrent (eqStrip ^ 1, n); // a pair's partner too
                    saveBackup();
                };
                f.onEnter = true;
                f.item = [&p] (int i) { return juce::String (i + 1) + "." + p.programName (ProMix::Eq, i); };
                f.box = dotBox (58, 15, 116, 32);
                f.rows = 4;
                f.pending = juce::jmax (0, pm.eqCurrent (eqStrip));
                const int list = (int) fields.size();
                fields.push_back (std::move (f));
                fields.push_back (storeField (ProMix::Eq, 30, 20, eqStrip, dotBox (59, 51, 35, 13)));
                fields.back().style = Field::Style::Button;
                Field recall;
                recall.label = "RECALL";
                recall.style = Field::Style::Button;
                recall.get = [] { return -1; };
                recall.steps = [] { return 1; };
                recall.text = [] { return juce::String(); };
                recall.set = [this, list] (int)
                {
                    auto& l = fields[(size_t) list];
                    if (l.pending >= 0)
                        l.set (l.pending);
                };
                recall.onEnter = true;
                recall.pending = 0;
                recall.box = dotBox (98, 51, 40, 13);
                fields.push_back (recall);
                break;
            }
            case Function::Send1:
            case Function::Send2:
            {
                const int fx = function == Function::Send1 ? 0 : 1;
                if (page == 0)
                {
                    // As p.33's picture: three programs, "(FADER = SEND1)" under them;
                    // STORE, RECALL, EDIT and SEND: PRE / POST along the bottom.
                    const int list = (int) fields.size();
                    {
                        auto f = listField ({}, ProMix::Effects, 40, kFxType + fx, dotBox (58, 15, 116, 24));
                        auto& p = pm;
                        f.item = [&p] (int i) { return juce::String (i + 1) + "." + p.programName (ProMix::Effects, i); };
                        f.rows = 3;
                        fields.push_back (std::move (f));
                    }
                    fields.push_back (storeField (ProMix::Effects, 30, 10, fx, dotBox (59, 51, 35, 13)));
                    fields.back().style = Field::Style::Button;
                    Field recall;
                    recall.label = "RECALL";
                    recall.style = Field::Style::Button;
                    recall.get = [] { return -1; };
                    recall.steps = [] { return 1; };
                    recall.text = [] { return juce::String(); };
                    recall.set = [this, list] (int)
                    {
                        auto& l = fields[(size_t) list];
                        if (l.pending >= 0)
                            l.set (l.pending);
                    };
                    recall.onEnter = true;
                    recall.pending = 0;
                    recall.box = dotBox (98, 51, 40, 13);
                    fields.push_back (recall);
                    Field edit = recall;
                    edit.label = "EDIT";
                    edit.set = [this] (int) { setPage (1); };
                    edit.box = dotBox (143, 51, 28, 13);
                    fields.push_back (edit);
                    auto send = paramField (kSendPre + fx, dotBox (176, 51, 56, 13));
                    send.label = "SEND";
                    send.style = Field::Style::Inline;
                    fields.push_back (std::move (send));
                }
                else
                {
                    // EFFECT EDIT (p.35): the parameters as a list, "[1]Rev.Time= 2.8s",
                    // three at a time under the program's name; EXIT at the bottom right.
                    scrollArea = dotBox (58, 23, 120, 24);
                    scrollRows = 3;
                    for (int k = 0; k < 10; ++k)
                    {
                        const int n = kFxParam + 20 * fx + 2 * k;
                        const auto name = pm.label (n);
                        if (name.isEmpty())
                            break;
                        auto f = paramField (n, {});
                        f.label = "[" + juce::String (k + 1) + "]" + editName (name) + "=";
                        auto& p = pm;
                        f.text = [&p, n, name] { return editValue (name, p.text (n)); };
                        f.style = Field::Style::Row;
                        f.scroll = k;
                        fields.push_back (std::move (f));
                    }
                    fields.push_back (exitField (dotBox (206, 51, 26, 13)));
                }
                break;
            }
            case Function::Send3:
            case Function::Send4:
            {
                // As p.45: "(FADER = SEND3)", the send's meter at the right, SEND: PRE /
                // POST at the bottom right; as a stereo pair (p.47) the channels' and
                // ST IN's SEND3-4 pans above, the pair's balance.
                const int send = function == Function::Send3 ? 2 : 3;
                const bool stereo = pm.get (kSend34Flag) == 1;
                if (! stereo || page == 0)
                {
                    auto pre = paramField (kSendPre + (stereo ? 2 : send), dotBox (176, 51, 56, 13));
                    pre.label = "SEND";
                    pre.style = Field::Style::Inline;
                    fields.push_back (std::move (pre));
                }
                else
                {
                    for (int i = 0; i < 17; ++i)
                    {
                        auto f = paramField (kSend34Pan + i, { 0.08f * (float) (i % 9), i < 9 ? 0.0f : 0.3f, 0.08f, 0.3f });
                        f.style = Field::Style::Knob;
                        f.label = i < 16 ? juce::String (i + 1) : juce::String ("STIN");
                        fields.push_back (std::move (f));
                    }
                }
                break;
            }
            case Function::Comp:
            {
                const int k = processor;
                if (page == 0)
                {
                    auto line = [this] (Field f, const juce::String& label)
                    {
                        f.style = Field::Style::Inline;
                        f.label = label;
                        fields.push_back (std::move (f));
                    };
                    line (paramField (kCompOn + k, { 0.22f, 0.0f, 0.34f, 0.125f }), "ON/OFF");
                    {
                        auto patch = paramField (kCompPatch + k, { 0.22f, 0.115f, 0.34f, 0.125f }, true);
                        auto set = patch.set;
                        patch.set = [this, set, k] (int v)
                        {
                            set (v);
                            // A pair's patch is its odd channel's.
                            const int want = v >= 1 && v <= 16 && pm.get (kPairFlag + (v - 1) / 2) == 1 ? ((v - 1) & ~1) + 1 : v;
                            if (pm.get (kCompPatch + k) != want)
                                showMessage ("This COMP is\nstill in use.");
                        };
                        line (std::move (patch), "PATCH");
                    }
                    line (paramField (kCompKey + k, { 0.22f, 0.23f, 0.34f, 0.125f }, true), "KEYIN");
                    line (paramField (kCompIn + k, { 0.56f, 0.115f, 0.16f, 0.125f }), "IN");
                    const int list = (int) fields.size();
                    {
                        auto f = listField ({}, ProMix::Dynamics, 20, kCompType + k, { -0.01f, 0.365f, 0.665f, 0.355f });
                        auto& p = pm;
                        f.item = [&p] (int i) { return juce::String (i + 1) + "." + p.programName (ProMix::Dynamics, i); };
                        f.rows = 3;
                        fields.push_back (std::move (f));
                    }
                    fields.push_back (storeField (ProMix::Dynamics, 10, 10, k, { 0.0f, 0.75f, 0.19f, 0.2f }));
                    fields.back().style = Field::Style::Button;
                    Field recall;
                    recall.label = "RECALL";
                    recall.style = Field::Style::Button;
                    recall.get = [] { return -1; };
                    recall.steps = [] { return 1; };
                    recall.text = [] { return juce::String(); };
                    recall.set = [this, list] (int)
                    {
                        // RECALL: the program chosen in the list.
                        auto& l = fields[(size_t) list];
                        if (l.pending >= 0)
                            l.set (l.pending);
                    };
                    recall.onEnter = true;
                    recall.pending = 0;
                    recall.box = { 0.22f, 0.75f, 0.225f, 0.2f };
                    fields.push_back (recall);
                    Field edit = recall;
                    edit.label = "EDIT";
                    edit.set = [this] (int) { setPage (1); };
                    edit.box = { 0.477f, 0.75f, 0.143f, 0.2f };
                    fields.push_back (edit);
                }
                else
                {
                    // COMP EDIT (p.76): the program's name, its parameters as a list
                    // ("Threshold= 0dB", four at a time) beside the gain curve; ON/OFF
                    // and PATCH along the bottom, EXIT at the right.
                    scrollArea = { 0.02f, 0.2f, 0.46f, 0.58f };
                    scrollRows = 4;
                    for (int i = 0; i < 5; ++i)
                    {
                        const int n = kCompParam + 5 * k + i;
                        const auto name = pm.label (n);
                        if (name.isEmpty())
                            break;
                        auto f = paramField (n, {});
                        f.label = editName (name) + "=";
                        auto& p = pm;
                        f.text = [&p, n, name] { return editValue (name, p.text (n)); };
                        f.style = Field::Style::Row;
                        f.scroll = i;
                        fields.push_back (std::move (f));
                    }
                    auto on = paramField (kCompOn + k, { 0.0f, 0.8f, 0.3f, 0.2f });
                    on.label = "ON/OFF";
                    on.style = Field::Style::Inline;
                    fields.push_back (std::move (on));
                    fields.push_back (exitField ({ 0.84f, 0.8f, 0.14f, 0.2f }));
                }
                break;
            }
            case Function::Cue:
            {
                // The selected strip at a glance (pp.52-54): CUE: along the top; an
                // input's group, PHASE and PAN (ST IN's dual pan), a return's or ST
                // OUT's balance; its fader with ON over it (an input's sends beside
                // it, PRE / POST over them), the EQ curve and EQ:.
                using S = Field::Style;
                auto cue = paramField (kCueMode, { 0.36f, 0.0f, 0.36f, 0.16f }, true);
                cue.style = S::Inline;
                cue.label = "CUE";
                // The wheel's three modes: MIX, LAST CUE, ST FIX (GROUP CUE is GROUP's, p.50).
                cue.get = [this] { const int m = pm.get (kCueMode); return m == 3 ? 2 : m == 2 ? 1 : juce::jmax (0, m); };
                cue.steps = [] { return 3; };
                cue.set = [this] (int v) { pm.set (kCueMode, v == 2 ? 3 : v); };
                cue.textOf = [this] (int v) { return pm.text (kCueMode, v == 2 ? 3 : v); };
                fields.push_back (std::move (cue));
                if (selSend >= 0)
                {
                    buildCueSend();
                    break;
                }
                const bool input = e <= 16, stOut = e == 19;
                const int level = stOut ? 21 : e; // CH1-16, ST IN, RTN1-2 are their own levels' numbers
                auto on = paramField (kChOn + level, { 0.0f, 0.3f, 0.08f, 0.12f });
                on.style = S::Value;
                on.label = {};
                fields.push_back (std::move (on));
                auto fader = paramField (level, { 0.0f, 0.42f, 0.08f, 0.58f });
                fader.style = S::Fader;
                fader.label = e < 16 ? "CH" : e == 16 ? "STIN" : stOut ? "STOUT" : "RTN";
                fields.push_back (std::move (fader));
                if (input)
                {
                    for (int k = 0; k < 4; ++k)
                    {
                        auto s = paramField (kSendLevel + 17 * k + e, { 0.08f + 0.07f * (float) k, 0.42f, 0.07f, 0.58f });
                        s.style = S::Fader;
                        s.label = "S" + juce::String (k + 1);
                        fields.push_back (std::move (s));
                    }
                    auto group = paramField (kGroup + e, { 0.0f, 0.0f, 0.1f, 0.29f });
                    group.style = S::Groups;
                    group.label = {};
                    fields.push_back (std::move (group));
                    auto phase = paramField (kPhase + e, { 0.11f, 0.07f, 0.1f, 0.22f }); // under its heading
                    phase.style = S::Circle;
                    phase.label = {};
                    fields.push_back (std::move (phase));
                }
                // PAN: a channel's knob; ST IN's and a return's dual pan (L, R); ST OUT's balance.
                const int pan = e < 16 ? kChPan + e : e == 16 ? 60 : e <= 18 ? 62 + 2 * (e - 17) : 67;
                auto knob = paramField (pan, { 0.22f, 0.07f, 0.1f, 0.22f });
                knob.style = S::Knob;
                knob.label = {};
                fields.push_back (std::move (knob));
                if (e < 20)
                {
                    auto eq = paramField (kEqOn + e, { 0.36f, 0.84f, 0.3f, 0.16f });
                    eq.style = S::Inline;
                    eq.label = "EQ";
                    fields.push_back (std::move (eq));
                }
                break;
            }
            case Function::Group:
            {
                // As p.56's picture: the channels' numbers over the dots, the group
                // shown inverted; BAL ADJ at the right; SEL = GROUP under them.
                fields.push_back (paramField (kGroupSelect, dotBox (86, 50, 100, 13)));
                fields.back().label = "SEL = GROUP";
                fields.back().style = Field::Style::Inline;
                // BAL ADJ (p.56): ENTER lets the group go while one fader is set.
                Field bal;
                bal.label = "BAL ADJ";
                bal.get = [this] { return pm.balAdj() ? 1 : 0; };
                bal.steps = [] { return 2; };
                bal.set = [this] (int v) { pm.setBalAdj (v != 0); };
                bal.text = [this] { return juce::String (pm.balAdj() ? "ON" : "OFF"); };
                bal.box = dotBox (210, 7, 25, 33);
                bal.style = Field::Style::Inline;
                fields.push_back (std::move (bal));
                for (int m = 0; m < 17; ++m)
                {
                    fields.push_back (paramField (kGroup + m, dotBox ((m < 16 ? 82 + 6 * (m % 4) + 30 * (m / 4) : 202) - 3, 0, 6, 40)));
                    fields.back().label = m < 16 ? juce::String (m + 1) : juce::String ("St");
                    fields.back().style = Field::Style::Number;
                }
                break;
            }
            case Function::Pair:
                // As p.58's picture: the eight pairs' boxes in two rows; the one
                // under the cursor's setting under them.
                for (int p = 0; p < 8; ++p)
                {
                    fields.push_back (paramField (kPairExecute + p, dotBox (61 + 42 * (p % 4), p < 4 ? 6 : 22, 37, 11), true));
                    fields.back().style = Field::Style::PairBox;
                    fields.back().index = p;
                    auto set = fields.back().set;
                    fields.back().set = [this, set, p] (int v)
                    {
                        // A processor on either channel loses its patch: the console says so.
                        int patched = -1;
                        for (int k = 0; k < 3; ++k)
                            if (const int at = pm.get (kCompPatch + k); at == 2 * p + 1 || at == 2 * p + 2)
                                patched = k;
                        set (v);
                        if (v != 0 && patched >= 0)
                            showMessage ("CAUTION! COMP" + juce::String (patched + 1) + " patch\nwill be cancelled.");
                    };
                }
                break;
            case Function::Utility:
            {
                if (page == 0)
                {
                    menu (kUtilityItems, (int) std::size (kUtilityItems));
                    break;
                }
                const int item = page - 1;
                if (item == 1)
                {
                    // SEND3,4 CONFIGURATION (p.46): the flag shown, the Execute set by ENTER.
                    auto mode = paramField (kSend34Exec, { 0.1f, 0.4f, 0.7f, 0.16f }, true);
                    auto& p = pm;
                    mode.text = [&p] { return p.text (kSend34Flag); };
                    mode.get = [&p] { return p.get (kSend34Flag); };
                    mode.label = "MODE";
                    mode.style = Field::Style::Inline;
                    fields.push_back (std::move (mode));
                }
                else if (item == 2)
                {
                    // OUTPUT COMP PATCH POINT (p.74): SEND3, SEND4 and STEREO, PRE or POST FADER.
                    const std::pair<int, const char*> points[] = { { 512, "SEND3" }, { 513, "SEND4" }, { kPatchPointSt, "STEREO" } };
                    float y = 0.34f;
                    for (auto [n, name] : points)
                    {
                        auto f = paramField (n, { 0.1f, y, 0.7f, 0.15f });
                        auto& p = pm;
                        f.text = [&p, n] { return p.text (n) + " FADER"; };
                        f.label = name;
                        f.style = Field::Style::Inline;
                        fields.push_back (std::move (f));
                        y += 0.15f;
                    }
                }
                else if (item == 0)
                {
                    // OSCILLATOR (p.90): ON, LEVEL, FREQ, and where it goes.
                    // As p.90's picture: ASSIGN's three, OSC: and FREQ: down the left;
                    // the LEVEL fader; the meters of SEND3, SEND4 and ST.
                    row ({ kOsc, kOsc + 1, kOsc + 2 }, 0.1f, 0.34f, 0.0f, 0.75f);
                    row ({ 480, 481, 482 }, 0.55f, 0.34f, 0.0f, 0.75f);
                    const juce::Rectangle<float> boxes[] = { { 0.0f, 0.68f, 0.38f, 0.15f }, { 0.42f, 0.18f, 0.1f, 0.82f }, { 0.0f, 0.84f, 0.38f, 0.15f },
                                                             { 0.04f, 0.29f, 0.36f, 0.13f }, { 0.04f, 0.42f, 0.36f, 0.13f }, { 0.04f, 0.55f, 0.36f, 0.13f } };
                    const char* names[] = { "OSC", "LEVEL", "FREQ", "SEND3", "SEND4", "ST OUT" };
                    for (size_t k = 0; k < 6 && k < fields.size(); ++k)
                    {
                        fields[k].box = boxes[k];
                        fields[k].label = names[k];
                        fields[k].style = k == 1 ? Field::Style::Fader : Field::Style::Inline;
                    }
                }
                else if (item == 3)
                {
                    // MEMORY PROTECT (p.65): STORE refuses a protected memory.
                    for (int half = 0; half < 2; ++half)
                    {
                        Field f;
                        f.get = [this, half] { return isProtected && isProtected (half) ? 1 : 0; };
                        f.set = [this, half] (int v) { if (setProtected) setProtected (half, v != 0); };
                        f.steps = [] { return 2; };
                        f.text = [this, half] { return juce::String (isProtected && isProtected (half) ? "ON" : "OFF"); };
                        f.label = half == 0 ? "Scene memory No.01-No.25" : "Scene memory No.26-No.50";
                        f.style = Field::Style::Inline;
                        f.box = { 0.04f, 0.36f + 0.16f * (float) half, 0.9f, 0.16f };
                        fields.push_back (std::move (f));
                    }
                }
                else if (item == 4)
                {
                    // BATTERY CHECK (p.91): the memory's backup battery.
                    Field f;
                    f.get = [] { return 0; };
                    f.set = [] (int) {};
                    f.steps = [] { return 1; };
                    f.text = [] { return juce::String ("Battery is OK!!"); };
                    f.style = Field::Style::Text;
                    f.box = { 0.04f, 0.42f, 0.9f, 0.18f };
                    fields.push_back (std::move (f));
                }
                else
                {
                    // INITIALIZE (p.92): what it clears, painted; EXECUTE asks twice
                    // (Sidecar's: the console has no question, it initializes at power on).
                    Field go;
                    go.label = "EXECUTE";
                    go.style = Field::Style::Button;
                    go.get = [] { return -1; };
                    go.steps = [] { return 1; };
                    go.text = [] { return juce::String(); };
                    go.set = [] (int) {};
                    go.enterAction = [this]
                    {
                        askConfirm ("Initialize the memory?", [this]
                        {
                            askConfirm ("All data will be lost.\nAre you sure?", [this]
                            {
                                if (initializeAll)
                                    initializeAll(); // no EQ program current any more (the console's)
                                showMessage ("Initializing Memory");
                            });
                        });
                    };
                    go.box = { 0.3f, 0.8f, 0.3f, 0.2f };
                    fields.push_back (std::move (go));
                }
                break;
            }
            case Function::Midi:
            {
                if (page == 0)
                {
                    menu (kMidiItems, (int) std::size (kMidiItems));
                    break;
                }
                const int mp = midiPage();
                // MIDI SETUP's values (p.81): the protocol's own (the console's, with
                // or without MIDI running), kept in the app settings.
                auto value = [this] (int i) { juce::StringArray v; v.addTokens (pm.getSetupText(), " ", ""); return v[i].getIntValue(); };
                auto setValue = [this] (int i, int x)
                {
                    juce::StringArray v;
                    v.addTokens (pm.getSetupText(), " ", "");
                    v.set (i, juce::String (x));
                    pm.setSetupText (v.joinIntoString (" "));
                    ctx.settings.setValue (ProMixMidi::setupKey, pm.getSetupText());
                };
                auto field = [&] (const juce::String& label, int i, int steps, int offset, juce::Rectangle<float> box, std::function<juce::String (int)> text)
                {
                    Field f;
                    f.label = label;
                    f.get = [value, i, offset] { return value (i) - offset; };
                    f.steps = [steps] { return steps; };
                    f.set = [setValue, i, offset] (int x) { setValue (i, x + offset); };
                    f.text = [value, i, text] { return text (value (i)); };
                    f.box = box;
                    fields.push_back (std::move (f));
                };
                auto number = [] (int x) { return juce::String (x); };
                auto onOff = [] (int x) { return juce::String (x != 0 ? "ON" : "OFF"); };
                if (mp == 5)
                {
                    // MEMORY CONTROL CHANGE OUT (p.87), as its picture: OUTPUT:EXECUTE
                    // (ENTER sends), MEMORY (the Edit Buffer or a stored scene
                    // memory), the data types in two columns. The choices are the
                    // Setup Memory's (p.99), kept in the app settings.
                    Field out;
                    out.label = "OUTPUT";
                    out.get = [] { return -1; };
                    out.steps = [] { return 1; };
                    out.text = [this] { return ccOutMessage.isEmpty() ? juce::String ("EXECUTE") : ccOutMessage; };
                    out.set = [] (int) {};
                    out.enterAction = [this] { runCcOut(); };
                    out.style = Field::Style::Inline;
                    out.box = { 0.0f, 0.17f, 0.6f, 0.14f };
                    fields.push_back (std::move (out));
                    Field memory;
                    memory.label = "MEMORY";
                    // The Edit Buffer (0), then the memories the show holds (01-50).
                    const auto stored = [this] { return juce::jmin (50, ctx.show.getNumScenes()); };
                    memory.get = [this, stored] { return juce::jlimit (0, stored(), pm.ccOutMemory()); };
                    memory.steps = [stored] { return 1 + stored(); };
                    memory.set = [this] (int v)
                    {
                        pm.setCcOut (v, pm.ccOutMask());
                        ccOutMessage.clear();
                        savePanel();
                    };
                    memory.text = [this, stored]
                    {
                        const int m = juce::jlimit (0, stored(), pm.ccOutMemory());
                        if (m == 0)
                            return juce::String ("EDIT BUFFER");
                        const auto title = memoryTitle ? memoryTitle (m) : juce::String();
                        return juce::String (m).paddedLeft ('0', 2) + "." + title.substring (0, 8);
                    };
                    memory.style = Field::Style::Inline;
                    memory.box = { 0.0f, 0.31f, 0.8f, 0.13f };
                    fields.push_back (std::move (memory));
                    const char* const types[] = { "ON/OFF", "LEVEL", "EQ", "COMP", "PAN", "SEND", "EFFECT", "OTHERS" };
                    for (int k = 0; k < 8; ++k)
                    {
                        Field f;
                        f.label = types[k];
                        f.get = [this, k] { return (pm.ccOutMask() >> k & 1) != 0 ? 1 : 0; };
                        f.steps = [] { return 2; };
                        f.set = [this, k] (int v)
                        {
                            const auto mask = pm.ccOutMask();
                            pm.setCcOut (pm.ccOutMemory(), v != 0 ? mask | 1u << k : mask & ~(1u << k));
                            ccOutMessage.clear();
                            savePanel();
                        };
                        f.text = [this, k] { return juce::String ((pm.ccOutMask() >> k & 1) != 0 ? "ON" : "OFF"); };
                        f.style = Field::Style::Inline;
                        f.box = { k < 4 ? 0.0f : 0.4f, 0.44f + 0.14f * (float) (k % 4), 0.38f, 0.14f };
                        fields.push_back (std::move (f));
                    }
                    break;
                }
                if (mp == 4)
                {
                    // LOCAL ON/OFF (p.86): with Local OFF the faders and CH1-16 [SEL]
                    // control another device (control and program changes), only
                    // while this page shows; the faders' values in hex. Both are the console's
                    // Setup Memory (p.99): the levels kept in the app settings, Local ON at power on.
                    Field local;
                    local.label = "LOCAL ON/OFF";
                    local.get = [this] { return pm.isLocalOff() ? 0 : 1; };
                    local.steps = [] { return 2; };
                    local.set = [this] (int v) { pm.setLocalOff (v == 0); localMessage.clear(); };
                    local.text = [this] { return juce::String (pm.isLocalOff() ? "OFF" : "ON"); };
                    local.style = Field::Style::Inline;
                    local.box = { 0.0f, 0.2f, 0.66f, 0.16f };
                    fields.push_back (std::move (local));
                    Field message;
                    message.get = [] { return 0; };
                    message.steps = [] { return 1; };
                    message.set = [] (int) {};
                    message.text = [this] { return localMessage; };
                    message.style = Field::Style::Text;
                    message.box = { 0.66f, 0.2f, 0.34f, 0.16f };
                    fields.push_back (std::move (message));
                    for (int k = 0; k < 16; ++k)
                    {
                        Field f;
                        f.label = juce::String (k + 1);
                        f.get = [] { return 0; };
                        f.steps = [] { return 1; };
                        f.set = [] (int) {};
                        f.text = [this, k] { return juce::String::toHexString (juce::jmax (0, pm.localLevel (k))).paddedLeft ('0', 2).toUpperCase(); };
                        f.style = Field::Style::Grid;
                        f.box = { 0.02f + 0.1f * (float) (k % 8), k < 8 ? 0.44f : 0.72f, 0.1f, 0.28f };
                        fields.push_back (std::move (f));
                    }
                    break;
                }
                if (mp == 3)
                {
                    // CONTROL CHANGE ASSIGN (p.83): a parameter picked, its bank and
                    // controller (bank "--": none); the eight after it.
                    auto& p = pm;
                    const auto save = [this, &p] { ctx.settings.setValue (ProMixMidi::ccKey, p.getCcText()); };
                    const auto ccText = [&p] (int n) { const int c = p.ccCode (n); return c < 0 ? juce::String ("--") : "B" + juce::String (c >> 8) + " CC" + juce::String (c & 0xff); };
                    // A parameter's name, cut to fit its column clear of EXIT.
                    const auto ccName = [] (int n)
                    {
                        return juce::String (n).paddedLeft ('0', 3) + " "
                               + ProMix::name (n).replace ("Channel Input ", "CH").replace ("Channel ", "CH").substring (0, 13);
                    };
                    Field param;
                    param.label = "PARAMETER";
                    param.get = [this] { return ccParam; };
                    param.steps = [] { return 531; };
                    param.set = [this] (int v) { ccParam = v; build(); };
                    param.text = [this, ccName] { return ccName (ccParam); };
                    param.style = Field::Style::Text;
                    param.label = {}; // the number and name alone, under NO. and NAME
                    param.box = { 0.01f, 0.3f, 0.52f, 0.15f };
                    fields.push_back (std::move (param));
                    Field bank;
                    bank.label = "BANK";
                    bank.get = [this, &p] { const int c = p.ccCode (ccParam); return c < 0 ? 16 : c >> 8; };
                    bank.steps = [] { return 17; };
                    bank.set = [this, &p, save] (int v)
                    {
                        const int c = p.ccCode (ccParam);
                        p.setCcCode (ccParam, v >= 16 ? -1 : v << 8 | (c < 0 ? 0 : c & 0xff));
                        save();
                    };
                    bank.text = [this, &p] { const int c = p.ccCode (ccParam); return c < 0 ? juce::String ("--") : juce::String (c >> 8); };
                    bank.style = Field::Style::Bare;
                    bank.box = { 0.54f, 0.3f, 0.14f, 0.15f };
                    fields.push_back (std::move (bank));
                    Field cc;
                    cc.label = "CC";
                    cc.get = [this, &p] { const int c = p.ccCode (ccParam); return c < 0 ? 0 : c & 0xff; };
                    cc.steps = [] { return 96; };
                    cc.set = [this, &p, save] (int v)
                    {
                        const int c = p.ccCode (ccParam);
                        p.setCcCode (ccParam, (c < 0 ? 0 : c >> 8) << 8 | v);
                        save();
                    };
                    cc.text = [this, &p] { const int c = p.ccCode (ccParam); return c < 0 ? juce::String ("--") : juce::String (c & 0xff); };
                    cc.style = Field::Style::Bare;
                    cc.box = { 0.68f, 0.3f, 0.14f, 0.15f };
                    fields.push_back (std::move (cc));
                    Field reset;
                    reset.label = "RESET";
                    reset.style = Field::Style::Button;
                    reset.get = [] { return -1; };
                    reset.steps = [] { return 1; };
                    reset.text = [] { return juce::String(); };
                    reset.set = [] (int) {};
                    reset.enterAction = [this, &p, save]
                    {
                        askConfirm ("Are you sure?", [this, &p, save]
                        {
                            p.resetTable (1);
                            save();
                            build();
                        });
                    };
                    reset.box = { 0.84f, 0.3f, 0.16f, 0.2f };
                    fields.push_back (std::move (reset));
                    for (int k = 0; k < 2; ++k) // two, MODE under them
                    {
                        const int n = (ccParam + 1 + k) % 531;
                        Field f;
                        f.label = ccName (n).paddedRight (' ', 17);
                        f.get = [] { return 0; };
                        f.steps = [] { return 1; };
                        f.set = [] (int) {};
                        f.text = [ccText, n] { return ccText (n); };
                        f.style = Field::Style::Text;
                        f.box = { 0.0f, 0.45f + 0.15f * (float) k, 0.83f, 0.15f };
                        fields.push_back (std::move (f));
                    }
                    // MODE: Channel or Register (p.83's picture, along the bottom).
                    field ("MODE", 14, 2, 0, dotBox (91, 51, 49, 11), [] (int x) { return juce::String (x != 0 ? "REGISTER" : "CHANNEL"); });
                    fields.back().style = Field::Style::Inline;
                    break;
                }
                if (mp == 2)
                {
                    // PROGRAM CHANGE ASSIGN (p.82): a program picked, the memory it recalls; the twelve from it.
                    auto& p = pm;
                    Field pgm;
                    pgm.label = "PGM";
                    pgm.get = [this] { return pcProgram; };
                    pgm.steps = [] { return 128; };
                    pgm.set = [this] (int v) { pcProgram = v; build(); };
                    pgm.text = [this] { return juce::String (pcProgram + 1); };
                    pgm.style = Field::Style::Inline;
                    pgm.box = { 0.04f, 0.2f, 0.26f, 0.15f };
                    fields.push_back (std::move (pgm));
                    Field mem;
                    mem.label = "MEMORY";
                    mem.get = [this, &p] { return p.pcScene (pcProgram) + 1; };
                    mem.steps = [] { return 52; };
                    mem.set = [this, &p] (int v)
                    {
                        p.setPcScene (pcProgram, v - 1);
                        ctx.settings.setValue (ProMixMidi::pcKey, p.getPcText());
                    };
                    mem.text = [this, &p] { const int s = p.pcScene (pcProgram); return s < 0 ? juce::String ("--") : juce::String (s).paddedLeft ('0', 2); };
                    mem.label = "MEM";
                    mem.style = Field::Style::Inline;
                    mem.box = { 0.34f, 0.2f, 0.26f, 0.15f };
                    fields.push_back (std::move (mem));
                    Field reset;
                    reset.label = "RESET";
                    reset.style = Field::Style::Button;
                    reset.get = [] { return -1; };
                    reset.steps = [] { return 1; };
                    reset.text = [] { return juce::String(); };
                    reset.set = [] (int) {};
                    reset.enterAction = [this, &p]
                    {
                        askConfirm ("Are you sure?", [this, &p]
                        {
                            p.resetTable (0);
                            ctx.settings.setValue (ProMixMidi::pcKey, p.getPcText());
                        });
                    };
                    reset.box = { 0.64f, 0.17f, 0.18f, 0.2f };
                    fields.push_back (std::move (reset));
                    for (int k = 0; k < 9; ++k)
                    {
                        const int pc = (pcProgram + 1 + k) % 128;
                        Field f;
                        f.label = juce::String (pc + 1) + "= ";
                        f.style = Field::Style::Text;
                        f.get = [] { return 0; };
                        f.steps = [] { return 1; };
                        f.set = [] (int) {};
                        f.text = [&p, pc] { const int s = p.pcScene (pc); return s < 0 ? juce::String ("--") : juce::String (s).paddedLeft ('0', 2); };
                        f.box = { 0.04f + 0.25f * (float) (k % 3), 0.5f + 0.16f * (float) (k / 3), 0.24f, 0.16f };
                        fields.push_back (std::move (f));
                    }
                    break;
                }
                if (mp == 1)
                {
                    // BULK DUMP/REQUEST (p.85): MODE; the data types, ENTER on one
                    // sends it (SCENE its memories, the wheel setting them); the
                    // interval between two dumps' messages.
                    Field mode;
                    mode.label = "MODE";
                    mode.get = [this] { return bulkMode; };
                    mode.steps = [] { return 2; };
                    mode.set = [this] (int v) { bulkMode = v; };
                    mode.text = [this] { return juce::String (bulkMode == 0 ? "BULK DUMP" : "BULK REQUEST"); };
                    mode.style = Field::Style::Inline;
                    mode.box = { 0.0f, 0.15f, 0.8f, 0.135f };
                    fields.push_back (std::move (mode));
                    // Six lines as p.85's picture: MODE, the data types' three, INTERVAL
                    // TIME, and the status line in brackets (painted).
                    const char* const types[] = { "ALL", "SCENE", "EDIT BUFFER", "SETUP MEMORY", "CONTROL", "PROGRAM" };
                    const juce::Rectangle<float> boxes[] = { { 0.0f, 0.285f, 0.2f, 0.135f },  { 0.3f, 0.285f, 0.24f, 0.135f }, { 0.0f, 0.42f, 0.42f, 0.135f },
                                                             { 0.44f, 0.42f, 0.5f, 0.135f }, { 0.0f, 0.555f, 0.42f, 0.135f },  { 0.44f, 0.555f, 0.4f, 0.135f } };
                    for (int k = 0; k < 6; ++k)
                    {
                        Field f;
                        f.get = [] { return 0; };
                        f.steps = [] { return 2; }; // inverted under the cursor
                        f.set = [] (int) {};
                        f.text = [k, types] { return juce::String (types[k]); };
                        f.style = Field::Style::Text;
                        f.box = boxes[k];
                        f.enterAction = [this, k] { runBulk (k); };
                        fields.push_back (std::move (f));
                        if (k == 1)
                            for (int end = 0; end < 2; ++end)
                            {
                                // SCENE's first and last memories, "01-50".
                                Field n;
                                n.get = [this, end] { return (end == 0 ? bulkFrom : bulkTo) - 1; };
                                n.steps = [] { return 50; };
                                n.set = [this, end] (int v) { (end == 0 ? bulkFrom : bulkTo) = v + 1; };
                                n.text = [this, end] { return juce::String (end == 0 ? bulkFrom : bulkTo).paddedLeft ('0', 2); };
                                n.style = Field::Style::Bare;
                                n.box = { end == 0 ? 0.52f : 0.655f, 0.285f, end == 0 ? 0.11f : 0.09f, 0.135f };
                                n.enterAction = [this] { runBulk (1); };
                                fields.push_back (std::move (n));
                            }
                    }
                    field ("INTERVAL TIME", 15, 11, 0, { 0.0f, 0.69f, 0.72f, 0.135f }, [] (int x) { return juce::String (x * 100) + "ms"; });
                    fields.back().style = Field::Style::Inline;
                    break;
                }
                // As p.81's picture: Tx Ch: and Rx Ch: over the table of PROGRAM,
                // CONTROL and BULK against TX, RX, OMNI and ECHO (BULK has no ECHO:
                // p.99's list); MODE is CONTROL CHANGE ASSIGN's (p.83).
                field ("Tx Ch", 0, 16, 1, dotBox (116, 10, 13, 11), number);
                field ("Rx Ch", 1, 16, 1, dotBox (188, 10, 13, 11), number);
                for (auto& f : fields)
                    f.style = Field::Style::Inline;
                const char* kinds[] = { "PROGRAM", "CONTROL", "BULK" };
                const char* switches[] = { "Tx", "Rx", "OMNI", "ECHO" };
                for (int k = 0; k < 3; ++k)
                    for (int s = 0; s < (k == 2 ? 3 : 4); ++s)
                    {
                        field (juce::String (kinds[k]) + " " + switches[s], 2 + 4 * k + s, 2, 0, dotBox (108 + 30 * s, 32 + 9 * k, 29, 8), onOff);
                        fields.back().style = Field::Style::Bare;
                    }
                break;
            }
            case Function::MemoryStore:
            case Function::MemoryRecall:
            {
                // The memories 00-50, the current one "=", the chosen one in the
                // middle (INC, DEC, the wheel); ENTER (or the key again) stores
                // or recalls it.
                // As pp.63-65: five memories, the list going round ("50.MEMORY50",
                // "00.InitData", "01=InitData"), an empty one named MEMORYnn.
                const bool store = function == Function::MemoryStore;
                Field f;
                f.get = [this] { return ctx.show.getCurrentSceneIndex() + 1; };
                f.steps = [] { return 51; };
                f.text = [] { return juce::String(); };
                f.item = [this] (int m)
                {
                    const auto t = memoryTitle ? memoryTitle (m) : juce::String();
                    const auto nn = juce::String (m).paddedLeft ('0', 2);
                    return nn + "." + (t.isEmpty() ? "MEMORY" + nn : t);
                };
                f.rows = 5;
                f.wrap = true;
                f.set = [this, store] (int m)
                {
                    if (chooseMemory)
                        chooseMemory (m);
                    if (store ? (bool) storeChosen : (bool) recallChosen)
                        (store ? storeChosen : recallChosen)();
                };
                f.onEnter = true;
                f.pending = chosenMemory ? chosenMemory() : 1;
                f.box = dotBox (58, 23, 76, 41);
                fields.push_back (std::move (f));
                break;
            }
            case Function::TitleEdit:
            {
                // As pp.22 and 63: the name's characters on a line after its number
                // ("31. USER LIBRARY 1", "01.InitData"), the cursor's inverted; the
                // characters around it scroll in the box above; ENTER keeps the
                // name, CANCEL leaves it.
                const int n = nameLibrary < 0 ? 8 : 15;
                const float w = 0.026f;
                for (int k = 0; k < n; ++k)
                {
                    Field f;
                    f.get = [this, k] { return titleChars[(size_t) k]; };
                    f.set = [this, k] (int v) { titleChars[(size_t) k] = v; };
                    f.steps = [] { return kTitleChars.length(); };
                    f.text = [this, k] { return juce::String::charToString (kTitleChars[titleChars[(size_t) k]]); };
                    f.box = dotBox (109 + 6 * k, 39, 7, 9);
                    juce::ignoreUnused (w);
                    f.style = Field::Style::Bare;
                    fields.push_back (std::move (f));
                }
                Field cancel;
                cancel.label = "CANCEL";
                cancel.style = Field::Style::Button;
                cancel.get = [] { return -1; };
                cancel.steps = [] { return 1; };
                cancel.text = [] { return juce::String(); };
                cancel.set = [] (int) {};
                cancel.box = dotBox (198, 51, 34, 13);
                fields.push_back (cancel);
                break;
            }
        }
        if ((function == Function::Utility || function == Function::Midi) && page > 0)
            fields.push_back (exitField (dotBox (206, 51, 26, 13))); // back to the menu (pp.65, 81)
        focus = juce::jlimit (0, juce::jmax (0, (int) fields.size() - 1), focus);
        repaint();
    }

    void Display::buildCueSend()
    {
        // SEND3, SEND4 or SEND3-4 as SEL CH (p.53): CUE: (already the first field);
        // the send's ON over its output fader ("SEND"); SEND3-4's output balance
        // as a knob under BAL. A send has no EQ, group, phase or sends of its own.
        using S = Field::Style;
        const bool stereo = pm.get (kSend34Flag) == 1;
        const int level = stereo ? 19 : 17 + selSend; // SEND3 19, SEND4 20; the pair's is SEND3's
        auto on = paramField (kChOn + level, { 0.0f, 0.3f, 0.08f, 0.12f });
        on.style = S::Value;
        on.label = {};
        fields.push_back (std::move (on));
        auto fader = paramField (level, { 0.0f, 0.42f, 0.08f, 0.58f });
        fader.style = S::Fader;
        fader.label = "SEND";
        fields.push_back (std::move (fader));
        if (stereo)
        {
            auto bal = paramField (66, { 0.22f, 0.07f, 0.1f, 0.22f }); // Send 3/4 Balance
            bal.style = S::Knob;
            bal.label = {};
            fields.push_back (std::move (bal));
        }
    }

    void Display::paintCueSend (juce::Graphics& g)
    {
        // As p.53's pictures: the page's left empty but for ON and the fader, BAL over
        // SEND3-4's knob; CUE: and a processor patched to the send (COMPn:ON) at the top;
        // no EQ curve; at the right the processor's GR and the send's meter (SEND3-4's
        // two), "3", "4" or "34" under them.
        const auto area = pageArea();
        const bool stereo = pm.get (kSend34Flag) == 1;
        const int send = stereo ? 2 : selSend;
        g.setColour (kPixel);
        g.setFont (lcdFont (type::kValue, true));
        if (stereo)
        {
            dotText (g, "BAL", juce::Rectangle<float> (area.getX() + area.getWidth() * 0.22f, area.getY(), area.getWidth() * 0.1f, 14.0f), juce::Justification::centred);
            g.fillRect (area.getX() + area.getWidth() * 0.215f, area.getY(), 1.5f, area.getHeight() * 0.29f);
        }
        int patched = -1;
        for (int k = 0; k < 3; ++k)
            if (const int at = pm.get (kCompPatch + k); at == 15 + send || (stereo && at == 18)) // 17 SEND3, 18 SEND4
                patched = k;
        if (patched >= 0)
            dotText (g, "COMP" + juce::String (patched + 1) + ":" + pm.text (kCompOn + patched),
                     juce::Rectangle<float> (area.getX() + area.getWidth() * 0.36f, area.getY() + area.getHeight() * 0.15f, area.getWidth() * 0.4f, area.getHeight() * 0.14f),
                     juce::Justification::centredLeft);
        g.fillRect (area.getX(), area.getY() + area.getHeight() * 0.29f, area.getWidth() * 0.82f, 1.5f);
        g.fillRect (area.getX() + area.getWidth() * 0.345f, area.getY(), 1.5f, area.getHeight());
        g.fillRect (area.getX() + area.getWidth() * 0.82f, area.getY(), 1.5f, area.getHeight());
        if (pm.get (kCueMode) == 0)
        {
            // MIX: [SEL] puts strips in the CUE (p.50), RTN / SEND's too.
            const auto box = juce::Rectangle<float> (area.getX() + area.getWidth() * 0.36f, area.getY() + area.getHeight() * 0.32f, area.getWidth() * 0.44f, area.getHeight() * 0.5f);
            g.drawRect (box.reduced (2.0f, 6.0f), 1.5f);
            g.setFont (lcdFont (type::kValue + 2.0f, false));
            auto lines = box.reduced (6.0f, 10.0f);
            const float lineH = lines.getHeight() / 3.0f;
            for (auto* text : { "Select a", "channel", "to CUE" })
                dotText (g, text, lines.removeFromTop (lineH), juce::Justification::centred);
        }
        const auto& buses = ctx.engine.getBuses();
        Strip* bus = juce::isPositiveAndBelow (send, (int) buses.size()) ? buses[(size_t) send].get() : nullptr;
        auto m = juce::Rectangle<float> (area.getX() + area.getWidth() * 0.84f, area.getY(), area.getWidth() * 0.16f, area.getHeight() * 0.8f);
        auto caption = m.removeFromBottom (16.0f);
        auto bars = m.withTrimmedLeft (m.getWidth() * 0.5f).reduced (2.0f, 4.0f);
        // The scale as METER's (the CUE page's own lambda isn't reachable here).
        {
            const auto col = m.withWidth (m.getWidth() * 0.48f).withTrimmedTop (4.0f).withTrimmedBottom (4.0f);
            const float rowH = col.getHeight() / 5.0f, dy = 1.0f / dotsPerY;
            for (int r = 0; r < 5; ++r)
            {
                const auto row = col.withY (col.getY() + rowH * (float) r).withHeight (rowH);
                const int ruleY = juce::roundToInt ((row.getBottom() - dy) * dotsPerY), right = juce::roundToInt (col.getRight() * dotsPerX);
                for (int k = 0; k < 6; ++k)
                    for (int c = 0; kStampScale[8 * r + k][c] != 0; ++c)
                        if (kStampScale[8 * r + k][c] == '#')
                            dotRect (g, right - 16 + c, ruleY - 6 + k, 1, 1);
                g.fillRect (bars.getX(), (float) ruleY / dotsPerY, bars.getWidth(), dy);
            }
        }
        const int sides = stereo ? 2 : 1, cols = sides + (patched >= 0 ? 1 : 0);
        for (int c = 0; c < cols; ++c)
        {
            auto col = bars.withWidth (bars.getWidth() / (float) cols).withX (bars.getX() + bars.getWidth() / (float) cols * (float) c).reduced (1.5f, 0.0f);
            if (patched >= 0 && c == 0)
            {
                // GR, from the top (p.72).
                const float gr = bus != nullptr ? std::abs (bus->meters.dynReductionDb.load()) : 0.0f;
                g.fillRect (col.withHeight (col.getHeight() * juce::jlimit (0.0f, 1.0f, gr / 30.0f)));
                continue;
            }
            const int ch = c - (patched >= 0 ? 1 : 0);
            const float db = juce::Decibels::gainToDecibels (bus != nullptr ? ctx.meters.get (bus, MeterPoint::Output, ch) : 0.0f, -100.0f);
            g.fillRect (col.withTop (col.getBottom() - col.getHeight() * (float) meterBands (db) / 5.0f));
        }
        g.setFont (lcdFont (type::kLabel, true));
        dotText (g, (patched >= 0 ? "GR" + juce::String (patched + 1) + " " : juce::String()) + (stereo ? "34" : send == 2 ? "3" : "4"), caption,
                 juce::Justification::centredRight);
    }

    void Display::runCcOut()
    {
        // MEMORY CONTROL CHANGE OUT's OUTPUT:EXECUTE (p.87): the chosen memory's data
        // types as control changes, the Edit Buffer's or a stored scene memory's (as
        // the show holds it, not recalled); the console's messages when it can't (p.103).
        if (ctx.consoleMidi == nullptr)
        {
            ccOutMessage = "MIDI IS OFF";
            return;
        }
        ccOutMessage.clear();
        const int m = juce::jlimit (0, juce::jmin (50, ctx.show.getNumScenes()), pm.ccOutMemory());
        std::vector<uint8_t> scene;
        if (m > 0)
        {
            scene = ctx.show.getProMixSceneBytes (pm.getHandle(), m);
            if (scene.empty())
            {
                showMessage ("Scene memory " + juce::String (m).paddedLeft ('0', 2) + "\nholds no mix."); // Sidecar's: an item, not a mix
                return;
            }
        }
        switch (pm.ccOut (scene, pm.ccOutMask()))
        {
            case ProMix::CcOutSent: ccOutMessage = "....DONE"; break;
            case ProMix::CcOutTxOff: showMessage ("Control Change\nTransmit(TX) OFF!"); break;
            case ProMix::CcOutNotAssigned: showMessage ("Parameter not assigned."); break;
            case ProMix::CcOutNoData: showMessage ("MIDI IS OFF"); break;
        }
    }

    void Display::runBulk (int kind)
    {
        // BULK DUMP/REQUEST's ENTER (p.85): the data out, or its request; the
        // console's messages (p.103) when it can't. The blocks go out INTERVAL
        // TIME apart, the one going named on the status line; DONE when the last has.
        const char* const names[] = { "ALL", "SCENE", "EDIT BUFFER", "SETUP MEMORY", "CONTROL", "PROGRAM" };
        auto* midi = dynamic_cast<ProMixMidi*> (ctx.consoleMidi);
        if (midi == nullptr)
        {
            showMessage ("MIDI IS OFF");
            return;
        }
        cancelBulk();
        if (! pm.bulk (bulkMode == 1, kind, bulkFrom, bulkTo))
        {
            showMessage ("BULK Transmit(TX) OFF!");
            return;
        }
        juce::String what = names[juce::jlimit (0, 5, kind)];
        if (kind == 1)
            what << " " << juce::String (juce::jmin (bulkFrom, bulkTo)).paddedLeft ('0', 2) << "-" << juce::String (juce::jmax (bulkFrom, bulkTo)).paddedLeft ('0', 2);
        bulkDone = juce::String (bulkMode == 0 ? "BULK DUMP" : "BULK REQUEST") + "\n" + what + " ....DONE";
        midi->sendFeedback(); // the blocks to the interval's queue now (scenes through the show)
        if (midi->getBulkPending() > 0)
        {
            bulkRunning = true;
            repaint();
        }
        else
            showMessage (bulkDone);
    }

    void Display::menu (const char* const* items, int count)
    {
        // The UTILITY or MIDI menu (p.96's map; Sidecar's drawing): its items
        // listed, ENTER opens the one chosen.
        Field f;
        f.get = [] { return -1; };
        f.steps = [count] { return count; };
        f.text = [] { return juce::String(); };
        f.item = [items] (int i) { return juce::String (i + 1) + "." + items[i]; };
        f.set = [this] (int i) { menuChoice = i; setPage (i + 1); };
        f.onEnter = true;
        f.flashes = false; // a menu has no current item
        f.pending = juce::jlimit (0, count - 1, menuChoice);
        f.rows = 6;
        f.box = dotBox (56, 15, 177, 48); // six rows of eight dots (p.80)
        fields.push_back (std::move (f));
    }

    int Display::midiPage() const
    {
        // MIDI's items in the menu's order, as the pages they were built as:
        // 0 SETUP, 1 BULK, 2 PROGRAM CHANGE, 3 CONTROL CHANGE, 4 LOCAL, 5 MEMORY CC OUT.
        static constexpr int pages[] = { 0, 2, 3, 1, 4, 5 };
        return function == Function::Midi && page > 0 ? pages[juce::jlimit (0, 5, page - 1)] : -1;
    }

    void Display::cursor (int delta)
    {
        // Past a page's first or last value: the function's other page (METER's,
        // PAN's, a SEND's or COMP's EDIT), else round again.
        const bool paged = (function == Function::Meter || function == Function::Pan || function == Function::Comp
                            || function == Function::Send1 || function == Function::Send2 || numPages() == 2) // SEND3-4's (p.47)
                           && confirmText.isEmpty();
        enterArmed = false;
        if (cancelBulk())
        {
            // A cursor key cancels a bulk dump still going out (p.85).
            showMessage ("BULK transmission\nwill be cancelled.");
            return;
        }
        const int n = (int) fields.size(), next = focus + delta;
        if (paged && (n == 0 || next < 0 || next >= n))
        {
            setPage (page == 0 ? 1 : 0);
            return;
        }
        if (n == 0)
            return;
        focus = (next + n) % n;
        repaint();
    }

    void Display::turn (int delta)
    {
        enterArmed = false;
        if (fields.empty())
            return;
        auto& f = fields[(size_t) focus];
        const int n = juce::jmax (1, f.steps());
        if (f.onEnter)
        {
            const int from = f.pending >= 0 ? f.pending : juce::jmax (0, f.get());
            f.pending = juce::jlimit (0, n - 1, from + delta);
            if ((function == Function::MemoryStore || function == Function::MemoryRecall) && chooseMemory)
                chooseMemory (f.pending);
        }
        else
        {
            f.set (juce::jlimit (0, n - 1, juce::jmax (0, f.get()) + delta));
        }
        repaint();
    }

    void Display::enter()
    {
        if (fields.empty())
            return;
        if (function == Function::TitleEdit && fields[(size_t) focus].label == "CANCEL")
        {
            // CANCEL: back without the name (a memory already stored keeps its old one).
            if (nameLibrary >= 0)
            {
                nameLibrary = -1;
                function = nameFrom;
                focus = 0;
                build();
            }
            else
                setFunction (Function::MemoryRecall);
            return;
        }
        if (function == Function::TitleEdit)
        {
            juce::String title;
            for (int k = 0; k < (nameLibrary < 0 ? 8 : 15); ++k)
                title << kTitleChars[titleChars[(size_t) k]];
            if (nameLibrary >= 0)
            {
                // The program stored under its name, now the current one (highlighted, its
                // "=": pp.22, 36, 77); back to its page.
                if (pm.storeProgram (nameLibrary, nameProgram, nameTarget, title.trimEnd()))
                {
                    if (nameLibrary == ProMix::Eq)
                    {
                        pm.setEqCurrent (juce::jlimit (0, 19, nameTarget), nameProgram);
                        saveBackup();
                    }
                    else // recalling what was just stored changes nothing on the slot or processor
                        pm.set ((nameLibrary == ProMix::Effects ? kFxType : kCompType) + nameTarget, nameProgram);
                }
                if (libraryChanged)
                    libraryChanged();
                nameLibrary = -1;
                function = nameFrom;
                focus = 0;
                build();
                return;
            }
            if (setMemoryTitle)
                setMemoryTitle (titleMemory, title.trimEnd());
            setFunction (Function::MemoryRecall);
            return;
        }
        if (function == Function::Group)
        {
            // ENTER turns BAL ADJ on and off (p.56), wherever the cursor is.
            pm.setBalAdj (! pm.balAdj());
            build();
            return;
        }
        auto& f = fields[(size_t) focus];
        if (f.enterAction)
        {
            const auto action = f.enterAction; // it may rebuild the page
            action();
            repaint();
            return;
        }
        if (f.style == Field::Style::Row && page == 1)
        {
            // An EDIT page's parameter: ENTER twice leaves the page (pp.35, 76).
            if (enterArmed)
            {
                enterArmed = false;
                setPage (0);
                return;
            }
            enterArmed = true;
            return;
        }
        if (f.onEnter)
        {
            // What ENTER does may rebuild the page (TITLE EDIT): the field isn't touched after it.
            const auto set = f.set;
            const int pending = f.pending;
            if (! f.item)
                f.pending = -1;
            if (pending >= 0)
                set (pending);
        }
        else if (f.steps() == 2)
        {
            f.set (f.get() == 0 ? 1 : 0);
        }
        build(); // a type or a mode changes the page's fields
    }

    void Display::localMoved (int fader, int value)
    {
        // Sent and kept (the Setup Memory's fader levels, p.99), or only kept with MIDI off.
        if (ctx.consoleMidi != nullptr)
            pm.localFader (fader, value);
        else
            pm.setLocalLevel (fader, value);
        savePanel();
        repaint();
    }

    void Display::localSelected (int ch)
    {
        if (ctx.consoleMidi != nullptr)
            pm.localSelect (ch);
        localMessage = ctx.consoleMidi != nullptr ? "Program Change Transmitted" : "MIDI IS OFF";
        repaint();
    }

    void Display::refresh()
    {
        // A bulk dump going out INTERVAL TIME apart: DONE once the last block has (p.85).
        auto* midi = dynamic_cast<ProMixMidi*> (ctx.consoleMidi);
        if (bulkRunning && (midi == nullptr || midi->getBulkPending() == 0))
        {
            bulkRunning = false;
            showMessage (bulkDone);
        }
        juce::String now = title() + "|" + subtitle() + "|" + (memoryName ? memoryName() : juce::String()) + "|"
                           + juce::String (chosenMemory ? chosenMemory() : 0) + (memoryEdited && memoryEdited() ? "E" : "");
        // The message, the MIDI indicator, SEL CH's SEND, the question, the bulk status.
        now << "|" << getMessage() << (pm.receivedWithin (300) ? "M" : "") << selSend << confirmText << (rtnSendShown ? rtnSendShown() : 0);
        if (bulkRunning && midi != nullptr)
            now << "|" << midi->getBulkSending() << midi->getBulkPending();
        bool flashing = false;
        for (size_t i = 0; i < fields.size(); ++i)
        {
            const auto& f = fields[i];
            now << "|" << f.text() << f.pending;
            // A choice waiting for ENTER; STORE's user program while the cursor is on it.
            flashing = flashing || isFlashing (f) || ((int) i == focus && f.style == Field::Style::Button && f.textOf && f.pending >= 0);
        }
        if (flashing)
            now << (flashOn() ? "|F" : "|f"); // a choice waiting for ENTER flashes
        if (function == Function::Meter || function == Function::Send1 || function == Function::Send2 || function == Function::Send3
            || function == Function::Send4 || function == Function::Comp)
        {
            // The meters move: the page on the dots 10 times a second, repainted when a dot changed
            // (it was repainted 10 times a second whether one did or not).
            if (meterTick++ % 3 == 0 && renderDots())
                repaint();
        }
        if (now != shown)
        {
            shown = now;
            repaint();
        }
    }

    juce::String Display::title() const
    {
        // The FUNCTION area's name, as the console's LCD prints it.
        const char* names[] = { "METER", "PAN/\xc3\xb8", "PAN/\xc3\xb8", "COMP", "CUE", "SEND1", "SEND2", "SEND3", "SEND4", "EQ", "EQ", "EQ",
                                "LIBRARY", "GROUP", "PAIR", "UTILITY", "MIDI", "STORE", "RECALL", "TITLE" };
        if (function == Function::TitleEdit && nameLibrary >= 0)
        {
            // A program's name page keeps its function's name (pp.22, 36, 77).
            const int from = (int) nameFrom;
            return juce::String::fromUTF8 (names[juce::jlimit (0, (int) std::size (names) - 1, from)]);
        }
        if (function == Function::MemoryStore || function == Function::MemoryRecall || function == Function::TitleEdit)
            return "SCENE MEMORY";
        if ((function == Function::Send3 || function == Function::Send4) && pm.get (kSend34Flag) == 1)
            return "SEND 3-4"; // a stereo pair (p.47)
        return juce::String::fromUTF8 (names[(int) function]);
    }

    juce::String Display::subtitle() const
    {
        switch (function)
        {
            case Function::Phase: return {}; // p.20: no second line
            case Function::Group: return "FADER";
            case Function::Pair: return "STEREO";
            case Function::Cue: return "CH VIEW";
            case Function::Comp: return "NO." + juce::String (processor + 1); // as the photo and p.76: no EDIT
            case Function::Send1:
            case Function::Send2: return {}; // EFFECT EDIT too (p.35)
            case Function::Library: return "EQ";
            case Function::Pan:
            case Function::Meter: return page == 0 ? "" : "STIN/RTN"; // in the column's width
            case Function::Utility:
            case Function::Midi:
                return {}; // the page's name is its banner
            case Function::TitleEdit:
                return nameLibrary == ProMix::Eq ? "EQ" : nameLibrary == ProMix::Dynamics ? "NO." + juce::String (nameTarget + 1) : juce::String();
            case Function::Send3:
            case Function::Send4:
            case Function::EqLow:
            case Function::EqMid:
            case Function::EqHigh:
            case Function::MemoryStore:
            case Function::MemoryRecall: return {};
        }
        return {};
    }

    juce::Rectangle<float> Display::leftColumn() const
    {
        // Its rules and the page's divider sit where the photographed LCD has them.
        return juce::Rectangle<float> (kLayoutW, kLayoutH).reduced (8.0f, 10.0f).withWidth (177.0f);
    }

    juce::Rectangle<float> Display::pageArea() const
    {
        auto a = juce::Rectangle<float> (kLayoutW, kLayoutH).reduced (14.0f, 4.0f);
        a.removeFromLeft (leftColumn().getWidth() + 16.0f); // the column and its rule
        return a.withTrimmedRight (26.0f);                  // the RTN / SEND arrow
    }

    juce::Rectangle<float> Display::pageLink() const
    {
        const auto a = pageArea();
        if (function == Function::Phase)
            return { a.getX(), a.getY(), a.getWidth() * 0.1f, a.getHeight() * 0.38f };
        return { a.getX() + a.getWidth() * 0.875f, a.getY() + a.getHeight() * 0.38f, a.getWidth() * 0.115f, a.getHeight() * 0.31f };
    }

    juce::Rectangle<float> Display::boxOf (const Field& f) const
    {
        const auto a = pageArea();
        auto box = f.box;
        if (f.scroll >= 0)
        {
            // A row of the scrolling list, if it's among the rows shown (the
            // cursor's row kept in view); else nowhere.
            if (juce::isPositiveAndBelow (focus, (int) fields.size()) && fields[(size_t) focus].scroll >= 0)
            {
                const int at = fields[(size_t) focus].scroll;
                scrollFirst = juce::jlimit (at - scrollRows + 1, at, scrollFirst);
            }
            const int row = f.scroll - scrollFirst;
            if (row < 0 || row >= scrollRows)
                return {};
            const float h = scrollArea.getHeight() / (float) scrollRows;
            box = { scrollArea.getX(), scrollArea.getY() + h * (float) row, scrollArea.getWidth(), h };
        }
        return { a.getX() + box.getX() * a.getWidth(), a.getY() + box.getY() * a.getHeight(), box.getWidth() * a.getWidth(), box.getHeight() * a.getHeight() };
    }

    void Display::resized() {}

    void Display::paintField (juce::Graphics& g, const Field& f, bool focused) const
    {
        auto box = boxOf (f).reduced (3.0f);
        using Style = Field::Style;
        if (f.item)
        {
            // A program list: the chosen one in the middle, the current one marked "=" (p.34).
            const int count = f.steps(), current = f.get(), chosen = f.pending >= 0 ? f.pending : juce::jmax (0, current);
            if (f.label.isNotEmpty())
            {
                g.setColour (kPixelDim);
                g.setFont (lcdFont (type::kCaption, true));
                dotText (g, f.label, box.removeFromTop (18.0f), juce::Justification::centredLeft);
            }
            const float rowH = f.rows > 0 ? box.getHeight() / (float) f.rows : 22.0f;
            const int rows = f.rows > 0 ? f.rows : juce::jmax (1, (int) (box.getHeight() / rowH));
            const int first = f.wrap ? chosen - rows / 2 : juce::jlimit (0, juce::jmax (0, count - rows), chosen - rows / 2);
            const bool flashing = isFlashing (f);
            for (int j = first; j < (f.wrap ? first + rows : juce::jmin (count, first + rows)); ++j)
            {
                const int i = count > 0 ? (j % count + count) % count : j;
                auto r = box.removeFromTop (rowH);
                // The chosen one inverted under the cursor (pp.22, 32); a short
                // list's framed when the cursor is elsewhere (the COMP photo). Another
                // than the current one flashes until ENTER, the current one framed
                // meanwhile (pp.22, 34, 63).
                const bool sel = i == chosen && (! flashing || flashOn());
                g.setColour (kPixel);
                if (sel && focused)
                    g.fillRect (r);
                else if ((sel || (flashing && i == current)) && f.rows > 0)
                    g.drawRect (r.reduced (0.0f, 1.0f), 2.0f);
                g.setColour (sel && focused ? kLcd : i == current || f.rows > 0 ? kPixel : kPixelDim);
                g.setFont (lcdFont (f.rows > 0 ? type::kValue + 2.0f : type::kLabel, i == current));
                auto text = f.item (i);
                if (i == current)
                {
                    const int mark = text.indexOfAnyOf (" .");
                    if (mark >= 0)
                        text = text.substring (0, mark) + "=" + text.substring (mark + 1);
                }
                // A three-row list is indented in its frame (the COMP photo).
                dotText (g, text, r.reduced (f.rows == 3 ? 24.0f : 6.0f, 0.0f), juce::Justification::centredLeft);
            }
            return;
        }
        if (f.style == Style::Bare)
        {
            // A cell of a table: the value alone, inverted under the cursor.
            if (focused)
            {
                g.setColour (kPixel);
                g.fillRect (box);
            }
            g.setColour (focused ? kLcd : kPixel);
            g.setFont (lcdFont (type::kValue + 1.0f, true));
            dotText (g, f.text().trim(), box.reduced (4.0f, 0.0f).toNearestInt(), juce::Justification::centredRight, 1, 0.6f); // padded text would go tiny
            return;
        }
        if (f.style == Style::Inline)
        {
            // "LABEL :VALUE", the value inverted under the cursor; a choice waiting
            // for ENTER flashing (pp.51, 72).
            juce::String value = f.text();
            const bool flashing = isFlashing (f);
            if (flashing)
            {
                value = f.textOf (f.pending);
                focused = flashOn();
            }
            else if (f.onEnter && f.pending >= 0 && f.pending != f.get() && f.textOf)
                value = f.textOf (f.pending) + "?"; // waiting for ENTER
            g.setFont (lcdFont (type::kValue + 1.0f, true));
            // The name in its full width, leaving the value's.
            const float labelW = juce::jmin (juce::jmax (box.getWidth() * 0.4f, box.getWidth() - dotWidth (g.getCurrentFont(), value) - 10.0f),
                                             dotWidth (g.getCurrentFont(), f.label + " :") + 6.0f);
            g.setColour (kPixel);
            dotText (g, f.label + (f.label.length() < 6 ? " :" : ":"), box.removeFromLeft (labelW), juce::Justification::centredLeft);
            auto v = box.withWidth (juce::jmin (box.getWidth(), dotWidth (g.getCurrentFont(), value) + 8.0f));
            if (focused)
            {
                g.fillRect (v);
                g.setColour (kLcd);
            }
            dotText (g, value, v.toNearestInt(), juce::Justification::centred, 1, 0.6f);
            return;
        }
        if (f.style == Style::Row)
        {
            // "Name=" then the value at the right, the value inverted under the cursor (pp.35, 76).
            g.setFont (lcdFont (type::kValue + 1.0f, true));
            g.setColour (kPixel);
            dotText (g, f.label, box, juce::Justification::centredLeft);
            const auto value = f.text();
            auto v = box.removeFromRight (juce::jmin (box.getWidth() * 0.45f, dotWidth (g.getCurrentFont(), value) + 10.0f));
            if (focused)
            {
                g.fillRect (v);
                g.setColour (kLcd);
            }
            dotText (g, value, v.toNearestInt(), juce::Justification::centredRight, 1, 0.6f);
            return;
        }
        if (f.style == Style::Button)
        {
            // A key on the screen: framed twice, inverted under the cursor.
            g.setColour (kPixel);
            if (focused)
                g.fillRect (box);
            else
            {
                g.drawRect (box, 2.0f);
                g.drawRect (box.reduced (3.0f), 1.0f);
            }
            g.setColour (focused ? kLcd : kPixel);
            g.setFont (lcdFont (type::kValue + 1.0f, true));
            dotText (g, f.label, box.toNearestInt(), juce::Justification::centred, 1, 0.6f);
            return;
        }
        if (f.style == Style::Paddle)
        {
            // ENTER's oval, "NAME:" beside it, its value on the line under (PAN's CONTROL).
            auto top = box.removeFromTop (box.getHeight() * 0.5f);
            const auto oval = top.removeFromLeft (top.getHeight() * 2.4f).reduced (2.0f, 4.0f);
            g.setColour (kPixel);
            g.drawRoundedRectangle (oval, oval.getHeight() * 0.5f, 1.8f);
            g.setFont (lcdFont (type::kValue + 1.0f, true));
            dotText (g, f.label + ":", top.reduced (4.0f, 0.0f), juce::Justification::centredLeft);
            const auto value = f.text();
            auto v = box.withTrimmedLeft (14.0f).withWidth (juce::jmin (box.getWidth() - 14.0f, dotWidth (g.getCurrentFont(), value) + 10.0f));
            if (focused)
            {
                g.fillRect (v);
                g.setColour (kLcd);
            }
            dotText (g, value, v.toNearestInt(), juce::Justification::centred, 1, 0.6f);
            return;
        }
        if (f.style == Style::Knob)
        {
            // A pan knob: its pointer from L16 (down left) to R16 (down right),
            // the channel's number under it (inverted under the cursor).
            auto num = box.removeFromBottom (juce::jmin (20.0f, box.getHeight() * 0.32f));
            g.setFont (lcdFont (type::kValue, true));
            auto numBox = num.withSizeKeepingCentre (juce::jmin (num.getWidth(), juce::jmax (26.0f, dotWidth (g.getCurrentFont(), f.label) + 8.0f)), num.getHeight());
            if (focused)
            {
                g.setColour (kPixel);
                g.fillRect (numBox);
            }
            g.setColour (focused ? kLcd : kPixel);
            g.setFont (lcdFont (type::kValue, true));
            dotText (g, f.label, numBox, juce::Justification::centred);
            if (f.span == 0)
                return; // a pair's: drawn over its partner's box and this one
            const float span = (float) f.span;
            const auto c = juce::Point<float> (box.getX() + box.getWidth() * span / 2.0f, box.getCentreY());
            const float r = juce::jmin (box.getWidth() * 0.4f, box.getHeight() * 0.46f) * (span > 1.0f ? 1.15f : 1.0f);
            g.setColour (kPixel);
            g.drawEllipse (juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (c), 1.6f);
            if (span > 1.0f)
                g.drawEllipse (juce::Rectangle<float> (r * 1.6f, r * 1.6f).withCentre (c), 1.2f);
            const int steps = juce::jmax (2, f.steps());
            const float t = (float) juce::jlimit (0, steps - 1, f.get()) / (float) (steps - 1);
            const float a = juce::MathConstants<float>::pi * (-0.75f + 1.5f * t); // 0 = up
            const juce::Point<float> dir (std::sin (a), -std::cos (a));
            g.drawLine (juce::Line<float> (c + dir * (r * 0.2f), c + dir * (r * 0.95f)), 2.5f);
            return;
        }
        // A word, inverted under the cursor.
        const auto word = [&g, focused] (juce::Rectangle<float> r, const juce::String& text, float size)
        {
            g.setFont (lcdFont (size, true));
            auto w = r.withSizeKeepingCentre (juce::jmin (r.getWidth(), dotWidth (g.getCurrentFont(), text) + 8.0f), r.getHeight());
            g.setColour (kPixel);
            if (focused)
            {
                g.fillRect (w);
                g.setColour (kLcd);
            }
            dotText (g, text, w.toNearestInt(), juce::Justification::centred, 1, 0.6f);
        };
        if (f.style == Style::Circle)
        {
            // N in a ring, R in a filled one; the number under it.
            word (box.removeFromBottom (juce::jmin (20.0f, box.getHeight() * 0.34f)), f.label, type::kValue + 1.0f);
            const float r = juce::jmin (box.getWidth(), box.getHeight()) * 0.42f;
            const auto ring = juce::Rectangle<float> (2.0f * r, 2.0f * r).withCentre (box.getCentre());
            const auto letter = f.text().substring (0, 1);
            const bool rev = letter == "R";
            g.setColour (kPixel);
            if (rev)
                g.fillEllipse (ring);
            else
                g.drawEllipse (ring, 2.0f);
            g.setColour (rev ? kLcd : kPixel);
            g.setFont (lcdFont (r * 1.3f, true));
            dotText (g, letter, ring, juce::Justification::centred);
            return;
        }
        if (f.style == Style::PairBox)
        {
            // The two channels at its ends; between them the stereo mark when paired.
            const bool paired = pm.get (kPairFlag + f.index) == 1;
            const auto r = box.reduced (2.0f, box.getHeight() * 0.12f);
            g.setColour (kPixel);
            if (focused)
                g.fillRect (r);
            else
            {
                g.drawRect (r, 2.0f);
                g.drawRect (r.reduced (3.0f), 1.0f);
            }
            g.setColour (focused ? kLcd : kPixel);
            g.setFont (lcdFont (r.getHeight() * 0.62f, false));
            auto in = r.reduced (8.0f, 0.0f);
            dotText (g, juce::String (2 * f.index + 1), in, juce::Justification::centredLeft);
            dotText (g, juce::String (2 * f.index + 2), in, juce::Justification::centredRight);
            if (paired)
            {
                const auto c = r.getCentre();
                const float s = r.getHeight() * 0.2f;
                juce::Path mark;
                mark.addTriangle (c.x - 1.5f * s, c.y, c.x - 0.3f * s, c.y - s, c.x - 0.3f * s, c.y + s);
                mark.addTriangle (c.x + 1.5f * s, c.y, c.x + 0.3f * s, c.y - s, c.x + 0.3f * s, c.y + s);
                mark.addRectangle (c.x - 2.1f * s, c.y - s, 1.5f, 2.0f * s);
                mark.addRectangle (c.x + 2.1f * s - 1.5f, c.y - s, 1.5f, 2.0f * s);
                g.fillPath (mark);
            }
            return;
        }
        if (f.style == Style::Fader)
        {
            // Its slot and knob at the level; its name under it.
            word (box.removeFromBottom (18.0f), f.label, type::kValue + 1.0f);
            const auto slot = box.reduced (0.0f, 6.0f);
            g.setColour (kPixel);
            g.fillRect (juce::Rectangle<float> (3.0f, slot.getHeight()).withCentre (slot.getCentre()));
            const int steps = juce::jmax (2, f.steps());
            const float t = (float) juce::jlimit (0, steps - 1, f.get()) / (float) (steps - 1);
            const auto knobAt = juce::Rectangle<float> (juce::jmin (16.0f, box.getWidth() * 0.6f), 6.0f).withCentre ({ slot.getCentreX(), slot.getBottom() - t * slot.getHeight() });
            g.fillRect (knobAt);
            return;
        }
        if (f.style == Style::Number)
        {
            word (box, f.label, type::kValue + 1.0f);
            return;
        }
        if (f.style == Style::Text)
        {
            // Its name and value on a line, the value inverted under the cursor.
            g.setFont (lcdFont (type::kValue + 2.0f, false));
            g.setColour (kPixel);
            const float nameW = f.label.isEmpty() ? 0.0f : dotWidth (g.getCurrentFont(), f.label);
            dotText (g, f.label, box.removeFromLeft (nameW + 2.0f), juce::Justification::centredLeft);
            auto v = box.withWidth (juce::jmin (box.getWidth(), dotWidth (g.getCurrentFont(), f.text()) + 8.0f));
            if (focused && f.steps() > 1)
            {
                g.fillRect (v);
                g.setColour (kLcd);
            }
            dotText (g, f.text(), v.toNearestInt(), juce::Justification::centredLeft, 1, 0.6f);
            return;
        }
        if (f.style == Style::Groups)
        {
            // A B over C D (p.52): the strip's group filled with its letter, the
            // others dotted; framed under the cursor.
            const int group = f.get(); // 0 none, 1-4 A-D
            const float s = juce::jmin (box.getWidth(), box.getHeight()) * 0.46f;
            g.setFont (lcdFont (s * 0.85f, true));
            for (int k = 0; k < 4; ++k)
            {
                auto sq = juce::Rectangle<float> (box.getCentreX() - s + s * (float) (k % 2), box.getCentreY() - s + s * (float) (k / 2), s, s).reduced (2.0f);
                g.setColour (kPixel);
                if (k + 1 == group)
                {
                    g.fillRect (sq);
                    g.setColour (kLcd);
                    dotText (g, juce::String::charToString ((juce::juce_wchar) ('A' + k)), sq, juce::Justification::centred);
                }
                else
                    for (float x = sq.getX(); x < sq.getRight(); x += 3.0f)
                    {
                        g.fillRect (x, sq.getY(), 1.0f, 1.0f);
                        g.fillRect (x, sq.getBottom() - 1.0f, 1.0f, 1.0f);
                    }
            }
            if (focused)
            {
                g.setColour (kPixel);
                g.drawRect (box, 1.5f);
            }
            return;
        }
        if (f.style == Style::Grid)
        {
            // A ruled cell: its name over its value.
            g.setColour (kPixel);
            g.drawRect (box.expanded (3.0f, 3.0f), 1.5f);
            g.setFont (lcdFont (type::kValue + 2.0f, true));
            dotText (g, f.label, box.removeFromTop (box.getHeight() * 0.5f), juce::Justification::centred);
            if (focused)
            {
                g.fillRect (box);
                g.setColour (kLcd);
            }
            dotText (g, f.text(), box, juce::Justification::centred);
            return;
        }
        if (f.style == Style::Value)
        {
            // Its name, and the value boxed under it.
            if (f.label.containsChar ('\n'))
            {
                // ENTER's oval over the name on its two lines (EQ's ON/OFF:).
                const auto oval = box.removeFromTop (20.0f).withSizeKeepingCentre (box.getWidth() * 0.62f, 16.0f);
                g.setColour (kPixel);
                g.drawRoundedRectangle (oval, oval.getHeight() * 0.5f, 1.8f);
                g.setFont (lcdFont (type::kValue, true));
                dotText (g, f.label, box.removeFromTop (56.0f).toNearestInt(), juce::Justification::centredLeft, 2, 0.6f);
            }
            else if (f.label.isNotEmpty())
            {
                g.setColour (kPixel);
                g.setFont (lcdFont (type::kValue, true));
                dotText (g, f.label, box.removeFromTop (box.getHeight() * 0.4f).toNearestInt(), juce::Justification::centredLeft, 2, 0.6f);
            }
            const auto v = box.reduced (2.0f, 2.0f);
            g.setColour (kPixel);
            if (focused)
                g.fillRect (v);
            else
                g.drawRect (v, 2.0f);
            g.setColour (focused ? kLcd : kPixel);
            g.setFont (lcdFont (juce::jmin (v.getHeight() * 0.9f, 30.0f), true));
            dotText (g, f.text(), v.toNearestInt(), juce::Justification::centred, 1, 0.6f);
            return;
        }
        if (focused)
        {
            g.setColour (kPixel);
            g.fillRoundedRectangle (box, 3.0f);
        }
        else
        {
            g.setColour (kLcdFrame);
            g.drawRoundedRectangle (box, 3.0f, 1.0f);
        }
        const auto ink = focused ? kLcd : kPixel;
        auto inner = box.reduced (4.0f, 2.0f);
        g.setColour (focused ? kLcd : kPixelDim);
        g.setFont (lcdFont (type::kCaption, true));
        dotText (g, f.label, inner.removeFromTop (juce::jmin (18.0f, inner.getHeight() / 2.0f)).toNearestInt(), juce::Justification::centred, 1, 0.6f);
        juce::String value = f.text();
        if (isFlashing (f))
            value = flashOn() ? f.textOf (f.pending) : juce::String(); // a choice waiting for ENTER, flashing
        else if (f.onEnter && f.pending >= 0 && f.pending != f.get() && f.textOf)
            value = "> " + f.textOf (f.pending);
        g.setColour (ink);
        g.setFont (lcdFont (type::kValue, true));
        dotText (g, value, inner.toNearestInt(), juce::Justification::centred, 1, 0.6f);
    }

    void Display::paintMeters (juce::Graphics& g, juce::Rectangle<float> area) const
    {
        // METER (p.19): the inputs post GAIN, pre phase and EQ; RTN post effect;
        // SEND3-4 post fader.
        std::vector<std::pair<juce::String, float>> bars;
        auto level = [this] (Strip* s, MeterPoint p, int ch) { return s != nullptr ? ctx.meters.get (s, p, ch) : 0.0f; };
        const auto& chs = ctx.engine.getChannels();
        const auto& aux = ctx.engine.getAux();
        const auto& buses = ctx.engine.getBuses();
        if (page == 0)
        {
            for (int i = 0; i < 16 && i < (int) chs.size(); ++i)
                bars.push_back ({ juce::String (i + 1), level (chs[(size_t) i].get(), MeterPoint::Input, 0) });
        }
        else
        {
            const char* names[] = { "STL", "STR", "R1L", "R1R", "R2L", "R2R" };
            for (int i = 0; i < 6 && i / 2 < (int) aux.size(); ++i)
                bars.push_back ({ names[i], level (aux[(size_t) (i / 2)].get(), MeterPoint::Input, i % 2) });
            for (int b = 2; b < 4 && b < (int) buses.size(); ++b)
                bars.push_back ({ "S" + juce::String (b + 1), level (buses[(size_t) b].get(), MeterPoint::Output, 0) });
        }
        // Bars three dots wide stepping through the scale's five rows, the channels in
        // fours, a tick on each row's rule, the channels' numbers under them; a held
        // peak an open square (the METER photo: CLIP, +12, +6, 0, -40).
        const float dx = 1.0f / dotsPerX, dy = 1.0f / dotsPerY;
        auto rows = area;
        auto digits = rows.removeFromBottom (area.getHeight() * 0.15f);
        const float rowH = rows.getHeight() / 5.0f, barW = 3.0f * dx;
        const float scaleFactor = area.getWidth() / 385.0f; // the photographed width's channel pitches
        const auto centreOf = [this, &area, &bars, scaleFactor] (int i) -> float
        {
            if (page == 0)
                return area.getX() + (5.0f + 101.5f * (float) (i / 4) + 21.0f * (float) (i % 4)) * scaleFactor;
            return area.getX() + area.getWidth() * ((float) i + 0.5f) / (float) juce::jmax (1, (int) bars.size());
        };
        g.setColour (kPixel);
        for (int r = 1; r <= 5; ++r)
            for (size_t i = 0; i < bars.size(); ++i)
                g.fillRect (centreOf ((int) i), rows.getY() + rowH * (float) r - dy * 2.0f, dx, dy);
        for (size_t i = 0; i < bars.size(); ++i)
        {
            const float cx = centreOf ((int) i);
            const float db = juce::Decibels::gainToDecibels (bars[i].second, -100.0f);
            const int lit = meterBands (db);
            if (i < peaks.size())
                peaks[i] = peakHold() ? juce::jmax (peaks[i], lit) : 0;
            const int held = i < peaks.size() ? peaks[i] : 0;
            const auto cell = [&rows, rowH, barW, cx] (int band)
            {
                return juce::Rectangle<float> (cx - barW * 0.5f, rows.getBottom() - rowH * (float) (band + 1), barW, rowH);
            };
            g.setColour (kPixel);
            for (int b = 0; b < lit; ++b)
                g.fillRect (cell (b).reduced (0.0f, dy * 0.5f));
            if (peakHold() && held > lit)
                g.drawRect (cell (held - 1).reduced (0.0f, rowH * 0.2f), 1.0f);
            // The numbers: 1-9 in the 5 x 7, 10-16 squeezed into the 3 x 5.
            g.setFont (lcdFont (page == 0 && i < 9 ? type::kValue : type::kCaption, true));
            const float slot = page == 0 ? 24.0f : area.getWidth() / (float) bars.size();
            dotText (g, bars[i].first, juce::Rectangle<float> (cx - slot * 0.5f, digits.getY(), slot, digits.getHeight()), juce::Justification::centred);
        }
    }

    void Display::paintEqCurve (juce::Graphics& g, juce::Rectangle<float> area) const
    {
        // The axes, as the console draws them: dB ticks up the left, the 0 dB
        // line with 100, 1.0K and 10K marked under it.
        const auto xOf = [area] (double f) { return area.getX() + area.getWidth() * (float) (std::log10 (f / 20.0) / 3.0); };
        g.setColour (kPixel);
        // Seven ticks (+18 ... -18 every 6 dB) against the page's left edge; no axis line.
        for (int k = -3; k <= 3; ++k)
            g.fillRect (area.getX(), area.getCentreY() - (float) k * 6.0f / 18.0f * area.getHeight() / 2.0f, 11.0f, 1.5f);
        g.fillRect (area.getX(), area.getCentreY(), area.getWidth(), 1.0f);
        g.setFont (lcdFont (type::kCaption, true));
        for (auto [f, text] : { std::pair<double, const char*> { 100.0, "100" }, { 1000.0, "1.0K" }, { 10000.0, "10K" } })
        {
            const float x = xOf (f);
            g.fillRect (x, area.getCentreY() - 5.0f, 1.0f, 10.0f);
            dotText (g, text, juce::Rectangle<float> (x - 24.0f, area.getCentreY() + 3.0f, 48.0f, 14.0f), juce::Justification::centred);
        }
        const int e = eqStrip;
        auto v = [this] (int n) { return juce::jmax (0, pm.get (n)); };
        const bool on = v (kEqOn + e) != 0;
        struct Band
        {
            double f, g, q;
            int shape;
        } bands[3];
        for (int b = 0; b < 3; ++b)
        {
            const int fi = v (kEq + 20 * (3 * b) + e), gi = v (kEq + 20 * (3 * b + 1) + e), qi = v (kEq + 20 * (3 * b + 2) + e);
            const float f = b == 2 ? kMid[30 + juce::jmin (fi, 25)] : kMid[juce::jmin (fi, b == 0 ? 30 : 55)];
            const bool shelf = b != 1 && qi == 9;
            bands[b] = { f, (double) (gi - 15), kQ[juce::jmin (qi, 8)], shelf ? (b == 0 ? 1 : 2) : 0 };
        }
        juce::Path p, filled;
        filled.startNewSubPath (area.getX(), area.getCentreY());
        for (int i = 0; i <= 200; ++i)
        {
            const double f = 20.0 * std::pow (1000.0, i / 200.0);
            double db = 0.0;
            if (on)
                for (auto& b : bands)
                    if (b.g != 0.0)
                        db += bandDb (f, b.f, b.g, b.q, b.shape);
            const float x = area.getX() + area.getWidth() * (float) i / 200.0f;
            const float y = area.getCentreY() - (float) juce::jlimit (-18.0, 18.0, db) / 18.0f * area.getHeight() / 2.0f;
            filled.lineTo (x, y);
            if (i == 0)
                p.startNewSubPath (x, y);
            else
                p.lineTo (x, y);
        }
        filled.lineTo (area.getRight(), area.getCentreY());
        filled.closeSubPath();
        g.setColour (on ? kPixel : kPixelDim);
        // The console fills between the curve and the 0 dB line (the EQ photo).
        g.fillPath (filled);
        g.strokePath (p, juce::PathStrokeType (2.0f));
        // The band under the cursor: a dotted line at its frequency.
        if (function != Function::Library && focus < 9)
        {
            const float x = area.getX() + area.getWidth() * (float) (std::log10 (bands[focus / 3].f / 20.0) / 3.0);
            g.setColour (kPixel);
            for (float y = area.getY(); y < area.getBottom(); y += 5.0f)
                g.fillRect (x, y, 1.5f, 2.0f);
        }
    }

    void Display::paintGroups (juce::Graphics& g, juce::Rectangle<float> area) const
    {
        // The FADER GROUP display (p.56): groups A-D down the side, the channels
        // across (their numbers over them, the fields), the shown group's row
        // inverted; a big dot where a channel is in the group, a small one where not.
        const int shownGroup = juce::jmax (0, pm.get (kGroupSelect));
        const float rowH = area.getHeight() / 4.0f, labelW = area.getWidth() * 0.1f, colW = (area.getWidth() - labelW) / 17.0f;
        for (int grp = 0; grp < 4; ++grp)
        {
            auto r = area.withY (area.getY() + rowH * (float) grp).withHeight (rowH);
            const bool inverted = grp == shownGroup;
            if (inverted)
            {
                g.setColour (kPixel);
                g.fillRect (r.reduced (0.0f, 1.0f));
            }
            const auto ink = inverted ? kLcd : kPixel;
            g.setColour (ink);
            g.setFont (lcdFont (type::kValue + 2.0f, true));
            const auto letter = juce::String::charToString ((juce::juce_wchar) ('A' + grp));
            dotText (g, inverted ? "[" + letter + "]" : letter, r.removeFromLeft (labelW), juce::Justification::centredLeft);
            for (int m = 0; m < 17; ++m)
            {
                const auto c = juce::Rectangle<float> (r.getX() + colW * (float) m, r.getY(), colW, rowH).getCentre();
                const float d = pm.get (kGroup + m) == grp + 1 ? juce::jmin (colW, rowH) * 0.6f : 3.0f;
                g.fillEllipse (juce::Rectangle<float> (d, d).withCentre (c));
            }
        }
    }

    void Display::paintLeftColumn (juce::Graphics& g) const
    {
        // Down the LCD's left: FUNCTION, MEMORY and SEL CH, ruled off, a two-dot line from
        // the page. Every position is in the LCD's dots (the owner's photos, the Guide's pictures).
        g.setColour (kPixel);
        dotRect (g, 1, 20, 52, 1);
        dotRect (g, 1, 48, 52, 1);
        dotRect (g, 53, 0, 2, 64);

        const auto name = title();
        if (name.startsWith ("PAN"))
            dotBitmap (g, kStampPan, 9, 0);
        else if (name.containsChar (' '))
        {
            // SCENE over MEMORY; SEND over 3-4.
            const auto first = name.upToFirstOccurrenceOf (" ", false, false), second = name.fromFirstOccurrenceOf (" ", false, false);
            const bool send = first == "SEND";
            dotTitle (g, first, send ? 5 : 11, 0);
            dotTitle (g, second, send ? 12 : 6, 10);
        }
        else
            dotTitle (g, name, name.startsWith ("SEND") ? 5 : name == "COMP" ? 14 : 27 - dotTitleWidth (name) / 2, 1);
        const auto sub = subtitle();
        if (sub.startsWith ("NO."))
        {
            // "No." small, the processor's number large (the COMP photo).
            dotSmall (g, "No.", 28, 13);
            dotTitle (g, sub.fromLastOccurrenceOf (".", false, false), 43, 9);
        }
        else if (sub == "EQ")
            dotSmall (g, sub, 35, 13);
        else if (sub.isNotEmpty())
            dotSmall (g, sub, 27 - dotSmallWidth (sub) / 2, 13);

        dotLabel (g, (memoryName ? memoryName() : juce::String()).substring (0, 8), 2, 24);
        {
            // Two wide digits, fourteen dots tall.
            static constexpr DotSize kDotMemory { 12, 14, 2, false, false };
            const auto digits = juce::String (chosenMemory ? chosenMemory() : 0).paddedLeft ('0', 2);
            dotStamp (g, digits[0], 2, 33, kDotMemory);
            dotStamp (g, digits[1], 14, 33, kDotMemory);
        }
        if (memoryEdited && memoryEdited())
            dotBitmap (g, kStampEdit, 27, 40);

        // MIDI received: its indicator in the MEMORY area (p.80).
        if (pm.receivedWithin (300))
            dotSmall (g, "MIDI", 30, 33);
        // A SEND function: the faders are sends, a fader flashing beside its name (p.25).
        if ((function == Function::Send1 || function == Function::Send2 || function == Function::Send3 || function == Function::Send4)
            && (juce::Time::getMillisecondCounter() / 500) % 2 == 0)
            dotBitmap (g, kStampFader, name.containsChar (' ') ? 44 : 24, 11);

        const char* stripNames[] = { "ST IN", "RTN 1", "RTN 2", "ST OUT" };
        juce::String selCh = eqStrip < 16 ? "CH " + juce::String (eqStrip + 1) : juce::String (stripNames[juce::jlimit (0, 3, eqStrip - 16)]);
        // A stereo pair (p.52) and SEND3-4 as one (p.53): "STEREO" and its mark over its name.
        const bool pairCh = selSend < 0 && eqStrip < 16 && pm.get (kPairFlag + eqStrip / 2) == 1;
        if (pairCh)
            selCh = "CH" + juce::String ((eqStrip & ~1) + 1) + "-" + juce::String ((eqStrip & ~1) + 2);
        if (selSend >= 0) // the RTN / SEND [SEL]'s SEND3, SEND4, SEND3-4 (p.12)
            selCh = pm.get (kSend34Flag) == 1 ? "SEND3-4" : selSend == 2 ? "SEND3" : "SEND4";
        if (pairCh || (selSend >= 0 && pm.get (kSend34Flag) == 1))
        {
            dotSmall (g, "STEREO", 4, 50);
            dotBitmap (g, kStampStereo, 6 + dotSmallWidth ("STEREO"), 50);
        }
        dotLabel (g, selCh, selCh.length() > 6 ? 4 : 8, 56);
    }

    void Display::paintEditHeader (juce::Graphics& g, juce::Rectangle<float> area, const juce::String& name, float width) const
    {
        // An EDIT page's top line: the program's number and name, a rule under it.
        g.setColour (kPixel);
        g.setFont (lcdFont (type::kValue + 2.0f, true));
        dotText (g, name, juce::Rectangle<float> (area.getX() + 8.0f, area.getY(), area.getWidth() * width - 8.0f, area.getHeight() * 0.18f),
                    juce::Justification::centredLeft);
        g.fillRect (area.getX(), area.getY() + area.getHeight() * 0.18f, area.getWidth() * width, 1.5f);
    }

    void Display::paintGainCurve (juce::Graphics& g, juce::Rectangle<float> r) const
    {
        // The processor's output level against its input (p.76), from -60 to
        // +18 dB both ways: 1:1 below the threshold, the ratio above it; a
        // gate's or a ducker's the line alone (Sidecar's drawing).
        const int base = kCompParam + 5 * processor;
        const bool comp = pm.label (base) == "THRESHOLD" && pm.label (base + 1) == "RATIO";
        g.setColour (kPixel);
        g.drawLine (r.getX(), r.getBottom(), r.getX(), r.getY(), 1.0f);
        g.drawLine (r.getX(), r.getBottom(), r.getRight(), r.getBottom(), 1.0f);
        float thr = 18.0f, ratio = 1.0f;
        if (comp)
        {
            thr = pm.text (base).removeCharacters ("dB +").getFloatValue();
            const auto rt = pm.text (base + 1);
            ratio = rt == "INF" ? 1000.0f : juce::jmax (1.0f, rt.getFloatValue());
        }
        const auto at = [r] (float in, float out)
        {
            return juce::Point<float> (r.getX() + r.getWidth() * (in + 60.0f) / 78.0f, r.getBottom() - r.getHeight() * juce::jlimit (0.0f, 1.0f, (out + 60.0f) / 78.0f));
        };
        juce::Path p;
        p.startNewSubPath (at (-60.0f, -60.0f));
        p.lineTo (at (thr, thr));
        p.lineTo (at (18.0f, thr + (18.0f - thr) / ratio));
        g.strokePath (p, juce::PathStrokeType (1.5f));
    }

    void Display::paint (juce::Graphics& screen)
    {
        if (getWidth() <= 0 || getHeight() <= 0)
            return;
        renderDots();
        screen.setImageResamplingQuality (juce::Graphics::lowResamplingQuality); // whole dots at the design size
        screen.drawImage (dotsImage, getLocalBounds().toFloat());
    }

    bool Display::renderDots()
    {
        if (! lowRes.isValid())
            lowRes = juce::Image (juce::Image::RGB, kLcdDotsW, kLcdDotsH, false);
        {
            juce::Graphics g (lowRes);
            g.fillAll (kLcd);
            g.addTransform (juce::AffineTransform::scale (dotsPerX, dotsPerY));
            paintPage (g);
        }
        // What's dark enough on the bitmap is a dot.
        std::vector<uint8_t> now ((size_t) (kLcdDotsW * kLcdDotsH));
        {
            const float back = kLcd.getPerceivedBrightness(), limit = back - 0.2f * (back - kPixel.getPerceivedBrightness());
            juce::Image::BitmapData source (lowRes, juce::Image::BitmapData::readOnly);
            for (int y = 0; y < kLcdDotsH; ++y)
                for (int x = 0; x < kLcdDotsW; ++x)
                    now[(size_t) (y * kLcdDotsW + x)] = source.getPixelColour (x, y).getPerceivedBrightness() < limit ? 1 : 0;
        }
        if (now == shownDots && dotsImage.isValid())
            return false;
        {
            shownDots = std::move (now);
            if (! dotsImage.isValid())
                dotsImage = juce::Image (juce::Image::RGB, kLcdDotsW * kPixelsPerDot, kLcdDotsH * kPixelsPerDot, false);
            const auto grid = kDotBack.darker (0.05f), inkEdge = kDotInk.interpolatedWith (kDotBack, 0.4f), paleEdge = kDotInkPale.interpolatedWith (kDotBack, 0.4f);
            juce::Image::BitmapData out (dotsImage, juce::Image::BitmapData::writeOnly);
            for (int y = 0; y < out.height; ++y)
                for (int x = 0; x < out.width; ++x)
                {
                    const bool gap = x % kPixelsPerDot == kPixelsPerDot - 1 || y % kPixelsPerDot == kPixelsPerDot - 1;
                    const int dotX = x / kPixelsPerDot, dotY = y / kPixelsPerDot;
                    const bool on = shownDots[(size_t) (dotY * kLcdDotsW + dotX)] != 0;
                    const bool pale = dotX < 53 && dotY != 20 && dotY != 48; // the left column's text, not its rules
                    out.setPixelColour (x, y, on ? (gap ? (pale ? paleEdge : inkEdge) : pale ? kDotInkPale : kDotInk) : gap ? grid : kDotBack);
                }
        }
        return true;
    }

    bool Display::paintExactPage (juce::Graphics& g)
    {
        // The pages the owner photographed, dot for dot (x, y in the LCD's 240 x 64): METER, PAN, COMP and EQ.
        const bool eq = function == Function::EqLow || function == Function::EqMid || function == Function::EqHigh;
        if (! eq && ! (page == 0 && (function == Function::Meter || function == Function::Pan || function == Function::Comp)))
            return false;
        g.setColour (kPixel);
        const auto inverted = [&g] (int x, int y, int w, int h, const juce::String& s, int tx, int ty)
        {
            g.setColour (kPixel);
            dotRect (g, x, y, w, h);
            g.setColour (kLcd);
            dotLabel (g, s, tx, ty);
            g.setColour (kPixel);
        };
        // A value as shown: a choice waiting for ENTER (PATCH, KEYIN) instead of the current one.
        const auto valueOf = [this] (const Field& f)
        {
            return isFlashing (f) ? f.textOf (f.pending) : f.onEnter && f.pending >= 0 && f.pending != f.get() && f.textOf ? f.textOf (f.pending) + "?" : f.text().trim();
        };
        // Inverted under the cursor; a choice waiting for ENTER flashing wherever the cursor is.
        const auto inverse = [this] (const Field& f, bool focused) { return isFlashing (f) ? flashOn() : focused; };
        const auto bands = [&g] (int x, int rule, int w, int lit)
        {
            for (int b = 0; b < lit; ++b)
                dotRect (g, x, rule - 6 - 8 * b, w, 6);
        };
        if (! eq)
            dotBottomRule (g); // the rule under the page (the EQ photo has its table there instead)
        if (function == Function::Meter)
        {
            dotBitmap (g, kStampScale, 74, 1);
            dotBitmap (g, kStampMeterNums, 92, 40);
            dotBitmap (g, kStampStin, 212, 27);
            const auto& chs = ctx.engine.getChannels();
            for (int r = 0; r < 5; ++r)
                dotRect (g, 91, 7 + 8 * r, 116, 1);
            for (int i = 0; i < 16; ++i)
            {
                const int cx = 94 + 30 * (i / 4) + 6 * (i % 4);
                for (int r = 0; r < 5; ++r)
                    dotRect (g, cx, 6 + 8 * r, 1, 1);
                const float level = i < (int) chs.size() ? ctx.meters.get (chs[(size_t) i].get(), MeterPoint::Input, 0) : 0.0f;
                const int lit = meterBands (juce::Decibels::gainToDecibels (level, -100.0f));
                peaks[(size_t) i] = peakHold() ? juce::jmax (peaks[(size_t) i], lit) : 0;
                bands (cx - 2, 39, 4, lit);
                if (peakHold() && peaks[(size_t) i] > lit)
                    dotFrame (g, cx - 2, 33 - 8 * (peaks[(size_t) i] - 1), 4, 4);
            }
            dotLabel (g, "PEAK HOLD:", 104, 53);
            const auto value = fields[0].text();
            inverted (164, 51, 21, 11, value, 164 + (22 - 6 * value.length()) / 2, 53);
            return true;
        }
        if (function == Function::Comp)
        {
            dotLabel (g, "COMP", 62, 0);
            dotRect (g, 66, 8, 14, 13);
            g.setColour (kLcd);
            const auto digit = juce::String (processor + 1);
            dotTitle (g, digit, 73 - dotTitleWidth (digit) / 2, 10);
            g.setColour (kPixel);
            dotRect (g, 56, 23, 128, 1);
            const char* const names[] = { "ON/OFF:", "PATCH :", "KEYIN :" };
            for (int k = 0; k < 3; ++k)
            {
                const int y = 8 * k;
                dotLabel (g, names[k], 98, y);
                const auto value = valueOf (fields[(size_t) k]);
                if (inverse (fields[(size_t) k], focus == k))
                    inverted (139, juce::jmax (0, y - 1), 6 * value.length() + 1, y == 0 ? 8 : 9, value, 140, y);
                else
                    dotLabel (g, value, 140, y);
            }
            {
                // Sidecar's own: the key's input (no such word on the photographed page).
                const auto in = valueOf (fields[3]);
                const int x = 184 - 6 * in.length();
                if (inverse (fields[3], focus == 3))
                    inverted (x - 1, 7, 6 * in.length() + 1, 9, in, x, 8);
                else
                    dotLabel (g, in, x, 8);
            }
            paintProgramList (g, fields[4], 3, 24, 119, focus == 4, true);
            // STORE, RECALL, EDIT: thick along the right and the bottom (the COMP photo).
            dotKey (g, 59, 34, "STORE", focus == 5);
            dotKey (g, 98, 39, "RECALL", focus == 6);
            dotKey (g, 143, 27, "EDIT", focus == 7);
            if (juce::isPositiveAndBelow (focus, (int) fields.size()) && fields[(size_t) focus].style == Field::Style::Button
                && fields[(size_t) focus].textOf && fields[(size_t) focus].pending >= 0 && flashOn())
                dotLabel (g, ("> " + fields[(size_t) focus].textOf (fields[(size_t) focus].pending)).substring (0, 11), 172, 53); // STORE's choice, flashing until ENTER
            // At the right the processor's gain reduction (top down, p.72) and its output.
            dotRect (g, 185, 0, 1, 47);
            dotBitmap (g, kStampScale, 191, 1);
            dotBitmap (g, kStampGrOut, 205, 41);
            for (int r = 0; r < 5; ++r)
            {
                dotRect (g, 208, 7 + 8 * r, 24, 1);
                for (int x : { 215, 222, 228 })
                    dotRect (g, x, 6 + 8 * r, 1, 1);
            }
            const int patch = pm.get (kCompPatch + processor);
            auto& e = ctx.engine;
            auto pick = [] (const MixerEngine::StripList& l, int k) -> Strip* { return juce::isPositiveAndBelow (k, (int) l.size()) ? l[(size_t) k].get() : nullptr; };
            Strip* st = patch >= 1 && patch <= 16 ? pick (e.getChannels(), patch - 1) : patch == 17 ? pick (e.getBuses(), 2)
                      : patch == 18 ? pick (e.getBuses(), 3) : patch == 19 ? pick (e.getMains(), 0) : nullptr;
            const float gr = st != nullptr ? std::abs (st->meters.dynReductionDb.load()) : 0.0f;
            dotRect (g, 213, 0, 4, juce::roundToInt (juce::jlimit (0.0f, 1.0f, gr / 30.0f) * 39.0f));
            bands (224, 39, 4, meterBands (juce::Decibels::gainToDecibels (st != nullptr ? ctx.meters.get (st, MeterPoint::Output, 0) : 0.0f, -100.0f)));
            return true;
        }
        if (function == Function::Pan)
        {
            const auto ring = [&g] (int cx, int cy, int r)
            {
                for (int k = 0; k < 96; ++k)
                {
                    const float a = juce::MathConstants<float>::twoPi * (float) k / 96.0f;
                    dotRect (g, cx + juce::roundToInt ((float) r * std::sin (a)), cy - juce::roundToInt ((float) r * std::cos (a)), 1, 1);
                }
            };
            for (int ch = 0; ch < 16 && ch < (int) fields.size(); ++ch)
            {
                const auto& f = fields[(size_t) ch];
                const int cx = 70 + 18 * (ch % 8), cy = ch < 8 ? 7 : 31, numberY = ch < 8 ? 16 : 40;
                const int numberX = f.label.length() > 1 ? cx - 5 : cx - 2;
                if (focus == ch)
                    inverted (cx - 6, numberY - 1, 13, 9, f.label, numberX, numberY);
                else
                    dotLabel (g, f.label, numberX, numberY);
                if (f.span == 0)
                    continue; // a pair's: drawn with its partner
                const bool pair = f.span == 2;
                const int kx = pair ? cx + 9 : cx, r = pair ? 8 : 7;
                ring (kx, cy, r);
                if (pair)
                    ring (kx, cy, 6);
                const int steps = juce::jmax (2, f.steps());
                const float t = (float) juce::jlimit (0, steps - 1, f.get()) / (float) (steps - 1);
                const float a = juce::MathConstants<float>::pi * (-0.75f + 1.5f * t);
                const float dx = std::sin (a), dy = -std::cos (a);
                const int stem = pair ? 5 : 6;
                for (int k = 0; k <= stem; ++k)
                    dotRect (g, kx + juce::roundToInt (dx * (float) k), cy + juce::roundToInt (dy * (float) k), 2, 1);
                // The tee at the pointer's end (the PAN photo).
                const int tipX = kx + juce::roundToInt (dx * (float) stem), tipY = cy + juce::roundToInt (dy * (float) stem);
                if (std::abs (dx) < 0.7f)
                    dotRect (g, tipX - 1, tipY, 4, 1);
                else
                    dotRect (g, tipX, tipY - 1, 1, 4);
            }
            dotBitmap (g, kStampStin, 212, 27);
            if (eqStrip < 16)
            {
                // The selected channel's pan as a slider.
                dotLabel (g, juce::String (eqStrip + 1), 59, 56);
                dotFrame (g, 68, 57, 70, 6);
                const int steps = juce::jmax (2, pm.steps (kChPan + eqStrip));
                dotRect (g, 68 + 69 * juce::jmax (0, pm.get (kChPan + eqStrip)) / (steps - 1) - 1, 55, 3, 9);
                inverted (139, 54, 19, 10, pm.text (kChPan + eqStrip).trim(), 141, 56);
            }
            dotRect (g, 166, 49, 1, 15);
            dotBitmap (g, kStampOval, 167, 50);
            dotLabel (g, "CONTROL:", 185, 49);
            if (fields.size() > 16)
            {
                const auto value = fields[16].text();
                const int x = 199 - (6 * value.length() - 1) / 2;
                if (focus == 16)
                    inverted (x - 1, 56, 6 * value.length() + 1, 8, value, x, 57);
                else
                    dotLabel (g, value, x, 57);
            }
            return true;
        }
        // EQ: the curve (59 dots a decade, 15 rows to 18 dB), its table under it.
        const int tick[] = { 3, 4, 3, 5, 3, 4, 3 };
        for (int k = 0; k < 7; ++k)
            dotRect (g, 56, 5 * k, tick[k], 1);
        dotRect (g, 62, 15, 171, 1);
        for (int x : { 95, 154, 213 })
            dotRect (g, x, 13, 1, 5);
        dotBitmap (g, kStampAx100, 90, 19);
        dotBitmap (g, kStampAx1k, 149, 19);
        dotBitmap (g, kStampAx10k, 208, 19);
        {
            const int e = eqStrip;
            auto v = [this] (int n) { return juce::jmax (0, pm.get (n)); };
            struct Band { double f, g, q; int shape; } curve[3];
            for (int b = 0; b < 3; ++b)
            {
                const int fi = v (kEq + 20 * (3 * b) + e), gi = v (kEq + 20 * (3 * b + 1) + e), qi = v (kEq + 20 * (3 * b + 2) + e);
                const float f = b == 2 ? kMid[30 + juce::jmin (fi, 25)] : kMid[juce::jmin (fi, b == 0 ? 30 : 55)];
                const bool shelf = b != 1 && qi == 9;
                curve[b] = { f, (double) (gi - 15), kQ[juce::jmin (qi, 8)], shelf ? (b == 0 ? 1 : 2) : 0 };
            }
            const bool on = v (kEqOn + e) != 0;
            for (int x = 62; x <= 232; ++x)
            {
                const double f = 100.0 * std::pow (10.0, (double) (x - 95) / 59.0);
                double db = 0.0;
                if (on)
                    for (auto& b : curve)
                        if (b.g != 0.0)
                            db += bandDb (f, b.f, b.g, b.q, b.shape);
                const int y = 15 - juce::roundToInt (juce::jlimit (-18.0, 18.0, db) * 15.0 / 18.0);
                dotRect (g, x, juce::jmin (y, 15), 1, std::abs (y - 15) + 1);
            }
            if (focus < 9)
            {
                const int x = juce::jlimit (62, 232, juce::roundToInt (95.0 + 59.0 * std::log10 (curve[focus / 3].f / 100.0)));
                for (int y = 0; y <= 30; y += 2)
                    dotRect (g, x, y, 1, 1);
            }
        }
        // ON/OFF: ENTER's oval, the name on two lines, the value big in its box.
        dotBitmap (g, kStampOval, 61, 29);
        dotSmall (g, "ON/", 61, 37);
        dotSmall (g, "OFF:", 61, 43); // a row apart from ON/ (the EQ photo)
        if (fields.size() > 9)
        {
            const auto value = fields[9].text().trim();
            if (focus == 9)
                dotRect (g, 59, 50, 24, 14);
            else
                dotFrame (g, 59, 50, 24, 14);
            g.setColour (focus == 9 ? kLcd : kPixel);
            dotTitle (g, value, 71 - dotTitleWidth (value) / 2, 53);
            g.setColour (kPixel);
        }
        // LOW, MID, HIGH on their tabs; G, F, Q boxed at the left; no rules between the rows.
        const int cellX[] = { 101, 143, 185 }, valueEnd[] = { 140, 182, 224 };
        dotRect (g, 87, 39, 140, 1);
        dotRect (g, 87, 63, 140, 1);
        dotRect (g, 87, 47, 13, 1);
        dotRect (g, 87, 55, 13, 1);
        dotRect (g, 87, 40, 1, 23);
        dotRect (g, 100, 32, 1, 31);
        dotRect (g, 226, 32, 1, 31);
        for (int x : { 142, 184 })
            dotRect (g, x, 32, 1, 7);
        for (int x : cellX)
            dotRect (g, x, 31, 41, 1);
        dotSmall (g, "LOW", 113, 33);
        dotSmall (g, "MID", 156, 33);
        dotSmall (g, "HIGH", 195, 33);
        dotSmall (g, "G", 92, 41);
        dotSmall (g, "F", 92, 49);
        dotSmall (g, "@", 92, 57);
        for (int band = 0; band < 3; ++band)
            for (int row = 0; row < 3; ++row)
            {
                const int index = 3 * band + row, y = 40 + 8 * row;
                const auto text = fields[(size_t) index].text().trim();
                const int x = valueEnd[band] - 6 * text.length();
                if (focus == index)
                    inverted (cellX[band], y, 41, 8, text, x, y);
                else
                    dotLabel (g, text, x, y);
            }
        return true;
    }

    juce::Rectangle<float> Display::dotBox (int x, int y, int w, int h) const
    {
        const auto a = pageArea();
        return { ((float) x / dotsPerX - a.getX()) / a.getWidth(), ((float) y / dotsPerY - a.getY()) / a.getHeight(), (float) w / dotsPerX / a.getWidth(),
                 (float) h / dotsPerY / a.getHeight() };
    }

    void Display::paintProgramList (juce::Graphics& g, const Field& list, int rows, int y0, int width, bool focused, bool centred) const
    {
        // Another program than the current one flashes, the current one framed meanwhile (p.77);
        // the current one's "." an "=" (the COMP photo). The number ends where a one-digit one does.
        const int count = list.steps(), current = list.get(), chosen = list.pending >= 0 ? list.pending : juce::jmax (0, current);
        const bool flashing = isFlashing (list);
        const int first = centred ? chosen - rows / 2 : juce::jlimit (0, juce::jmax (0, count - rows), chosen - 1);
        g.setColour (kPixel);
        for (int k = 0; k < rows; ++k)
        {
            const int i = first + k, y = y0 + 8 * k;
            if (i < 0 || i >= count || ! list.item)
                continue;
            auto text = list.item (i);
            const int digits = juce::jmax (1, text.indexOfChar ('.'));
            if (i == current)
                text = text.replaceSection (digits, 1, "=");
            const int x = 74 - 6 * digits;
            text = text.substring (0, (58 + width - x) / 6);
            const bool sel = i == chosen && (! flashing || flashOn());
            if (sel && focused)
                dotInverse (g, 58, y - 1, width, 9, text, x, y);
            else
            {
                if (sel || (flashing && i == current))
                    dotFrame (g, 58, y - 1, width, 9);
                dotLabel (g, text, x, y);
            }
        }
    }

    void Display::paintMeterScale (juce::Graphics& g, int scaleX, std::initializer_list<int> ticks) const
    {
        // CLIP, +12, +6, 0, -40 down the left; a rule under each row of segments, a dot over it at each meter (the COMP photo).
        g.setColour (kPixel);
        dotBitmap (g, kStampScale, scaleX, 1);
        for (int r = 0; r < 5; ++r)
        {
            dotRect (g, 208, 7 + 8 * r, 24, 1);
            for (int x : ticks)
                dotRect (g, x, 6 + 8 * r, 1, 1);
        }
    }

    bool Display::paintGuidePage (juce::Graphics& g)
    {
        // Laid out dot for dot from the User's Guide's pictures (x, y in the LCD's 240 x 64),
        // with the photographed pages' keys, lists and meters.
        g.setColour (kPixel);
        const auto has = [this] (int n) { return (int) fields.size() > n; };
        // STORE's choice, waiting for ENTER: "> 31.USER".
        const auto storeChoice = [this]() -> juce::String
        {
            if (juce::isPositiveAndBelow (focus, (int) fields.size()))
            {
                const auto& f = fields[(size_t) focus];
                if (f.style == Field::Style::Button && f.textOf && f.pending >= 0)
                    return "> " + f.textOf (f.pending);
            }
            return {};
        };
        // A setting in its frame (SEND: POST), inverted under the cursor.
        const auto framed = [&g] (const juce::String& value, int x, int y, int w, int h, bool focused)
        {
            if (focused)
                dotInverse (g, x, y, w, h, value, x + 2, y + 2);
            else
            {
                dotFrame (g, x, y, w, h);
                dotLabel (g, value, x + 2, y + 2);
            }
        };
        // A meter's level in its five rows of segments (0 at -20 dBFS: METER's).
        const auto lit = [this] (Strip* s, int ch, MeterPoint at)
        {
            return meterBands (juce::Decibels::gainToDecibels (s != nullptr ? ctx.meters.get (s, at, ch) : 0.0f, -100.0f));
        };
        // The link to a function's other page: a sheet with an arrow on it (the photos), its name under it.
        const auto sheet = [&g] (int x, int y)
        {
            for (int r = 0; r < 12; ++r)
                for (int c = 0; kStampStin[r][c] != 0; ++c)
                    if (kStampStin[r][c] == '#')
                        dotRect (g, x + c, y + r, 1, 1);
        };

        if (midiPage() == 0)
        {
            // MIDI SETUP (p.81): Tx Ch: and Rx Ch: in their boxes; the table under them,
            // its heads in tabs, the kinds down its left, ON or OFF under each head.
            if (! has (13))
                return false;
            dotHatchTitle (g, "MIDI SETUP");
            for (int c = 0; c < 2; ++c)
            {
                const auto v = fields[(size_t) c].text();
                const int bx = 116 + 72 * c, tx = bx + (14 - 6 * v.length()) / 2;
                dotLabel (g, c == 0 ? "Tx Ch:" : "Rx Ch:", 80 + 72 * c, 12);
                if (focus == c)
                    dotInverse (g, bx, 10, 13, 11, v, tx, 12);
                else
                {
                    dotFrame (g, bx, 10, 13, 11);
                    dotLabel (g, v, tx, 12);
                }
            }
            const char* const heads[] = { "TX", "RX", "OMNI", "ECHO" };
            for (int s = 0; s < 4; ++s)
            {
                const int x0 = 107 + 30 * s;
                dotRect (g, x0 + 1, 23, 29, 1); // a tab, its corners cut
                dotRect (g, x0, 24, 2, 1);
                dotRect (g, x0 + 29, 24, 2, 1);
                dotRect (g, x0, 24, 1, 7);
                dotSmall (g, heads[s], x0 + 15 - dotSmallWidth (heads[s]) / 2, 25);
            }
            dotRect (g, 227, 24, 1, 25);
            dotRect (g, 62, 31, 166, 1);
            const char* const kinds[] = { "PROGRAM", "CONTROL", "BULK" };
            for (int k = 0; k < 3; ++k)
            {
                const int y0 = 31 + 9 * k;
                dotRect (g, 61, y0 + 1, 2, 1); // the kind's box, its left corners round
                dotRect (g, 61, y0 + 2, 1, 6);
                dotRect (g, 61, y0 + 8, 2, 1);
                dotRect (g, 62, y0 + 9, k == 2 ? 136 : 46, 1);
                dotSmall (g, kinds[k], 85 - dotSmallWidth (kinds[k]) / 2, y0 + 3);
                for (int s = 0; s < (k == 2 ? 3 : 4); ++s)
                {
                    const int n = 2 + 4 * k + s;
                    const auto v = fields[(size_t) n].text();
                    const int x = 123 + 30 * s - 3 * v.length();
                    if (focus == n)
                        dotInverse (g, 108 + 30 * s, y0 + 1, 29, 8, v, x, y0 + 2);
                    else
                        dotLabel (g, v, x, y0 + 2);
                }
            }
            dotRect (g, 107, 32, 1, 26);
            dotRect (g, 197, 49, 31, 1); // BULK has no ECHO
            dotRect (g, 197, 50, 1, 8);
            dotKey (g, 206, 25, "EXIT", focus == 13);
            return true;
        }

        if ((function == Function::Utility || function == Function::Midi) && page == 0)
        {
            // The menu (p.80): its items down the page in the 5 x 7, eight dots apart, the
            // chosen one inverted across the page.
            if (! has (0))
                return false;
            const bool utility = function == Function::Utility;
            dotHatchTitle (g, utility ? "UTILITY" : "MIDI");
            const auto& f = fields[0];
            const int count = juce::jmin (6, f.steps());
            const int chosen = juce::jlimit (0, count - 1, f.pending);
            for (int i = 0; i < count; ++i)
            {
                const juce::String item (utility ? kUtilityItems[i] : kMidiItems[i]);
                if (i == chosen)
                    dotInverse (g, 56, 15 + 8 * i, 177, 9, item, 62, 16 + 8 * i);
                else
                    dotLabel (g, item, 62, 16 + 8 * i);
            }
            return true;
        }

        if (function == Function::Send1 || function == Function::Send2)
        {
            const int fx = function == Function::Send1 ? 1 : 2;
            const juce::String fader = fx == 1 ? "(FADER = SEND1)" : "(FADER = SEND2)";
            int line = 178;
            if (page == 0)
            {
                // The programs, three at a time (p.32), "(FADER = SEND1)" under them; STORE,
                // RECALL, EDIT and SEND: POST along the bottom.
                if (! has (4))
                    return false;
                paintProgramList (g, fields[0], 3, 16, 116, focus == 0, false);
                dotRect (g, 56, 39, 121, 1);
                const auto choice = storeChoice();
                if (choice.isEmpty())
                    dotLabel (g, fader, 74, 40);
                else if (flashOn())
                    dotLabel (g, choice.substring (0, 18), 62, 40);
                dotKey (g, 59, 34, "STORE", focus == 1);
                dotKey (g, 98, 39, "RECALL", focus == 2);
                dotKey (g, 143, 27, "EDIT", focus == 3);
                dotLabel (g, "SEND:", 176, 54);
                framed (fields[4].text().trim(), 205, 52, 27, 11, focus == 4);
            }
            else
            {
                // EFFECT EDIT (p.35): the program over a rule; its parameters three at a
                // time, the cursor's value inverted; "(FADER = SEND1)" and EXIT along the bottom.
                line = 184;
                const int prog = juce::jmax (0, pm.get (kFxType + fx - 1));
                const auto number = juce::String (prog + 1);
                dotLabel (g, number + "." + pm.programName (ProMix::Effects, prog), 74 - 6 * number.length(), 0);
                dotRect (g, 56, 15, 127, 1);
                for (size_t i = 0; i < fields.size(); ++i)
                {
                    const auto& f = fields[i];
                    if (f.scroll < 0)
                        continue;
                    const auto box = boxOf (f); // keeps the cursor's row in view
                    const int row = f.scroll - scrollFirst;
                    if (box.isEmpty() || row < 0 || row >= scrollRows)
                        continue;
                    const int y = 24 + 8 * row;
                    dotLabel (g, f.label, 62, y);
                    const auto value = f.text().trim();
                    if ((int) i == focus)
                        dotInverse (g, 143, y - 1, 35, 9, value, 176 - 6 * value.length(), y);
                    else
                        dotLabel (g, value, 176 - 6 * value.length(), y);
                }
                dotLabel (g, fader, 80, 56);
                dotKey (g, 206, 25, "EXIT", focus == (int) fields.size() - 1);
            }
            // The effect's return at the right: L and R on the CLIP ... -40 scale, "RTN1 L R" under them (pp.32, 35).
            dotRect (g, line, 0, 1, 47);
            paintMeterScale (g, 188, { 214, 226 });
            const auto& aux = ctx.engine.getAux();
            auto* rtn = fx < (int) aux.size() ? aux[(size_t) fx].get() : nullptr;
            dotBands (g, 212, 39, 4, lit (rtn, 0, MeterPoint::Output));
            dotBands (g, 224, 39, 4, lit (rtn, 1, MeterPoint::Output));
            dotCaption (g, "RTN" + juce::String (fx), 188, 41);
            dotCaption (g, "L", 212, 41);
            dotCaption (g, "R", 224, 41);
            dotBottomRule (g);
            return true;
        }
        if ((function == Function::Send3 || function == Function::Send4) && page == 0)
        {
            // "(FADER = SEND3)" over the rule (p.45), the send's meter at the right, SEND: PRE
            // at the bottom right; as a stereo pair (p.46) SEND3-4's two meters, and the link to its pans.
            if (! has (0))
                return false;
            const bool stereo = pm.get (kSend34Flag) == 1;
            const int send = function == Function::Send3 ? 3 : 4;
            dotRect (g, 56, 39, 121, 1);
            dotRect (g, 178, 0, 1, 47);
            if (stereo)
            {
                dotLabel (g, "(FADER = SEND3-4)", 68, 40);
                sheet (157, 16);
                dotSendName (g, "PAN", 158, 29);
            }
            else
                dotLabel (g, "(FADER = SEND" + juce::String (send) + ")", 74, 40);
            const auto& buses = ctx.engine.getBuses();
            const auto bus = [&buses] (int k) -> Strip* { return juce::isPositiveAndBelow (k, (int) buses.size()) ? buses[(size_t) k].get() : nullptr; };
            if (stereo)
            {
                paintMeterScale (g, 188, { 214, 226 });
                dotBands (g, 212, 39, 4, lit (bus (2), 0, MeterPoint::Output));
                dotBands (g, 224, 39, 4, lit (bus (2), 1, MeterPoint::Output));
                dotLabel (g, "3", 212, 40);
                dotLabel (g, "4", 224, 40);
            }
            else
            {
                paintMeterScale (g, 188, { 220 });
                dotBands (g, 218, 39, 4, lit (bus (send - 1), 0, MeterPoint::Output));
                dotSendName (g, "SEND" + juce::String (send), 205, 40);
            }
            dotLabel (g, "SEND:", 176, 54);
            framed (fields[0].text().trim(), 205, 52, 27, 11, focus == 0);
            dotBottomRule (g);
            return true;
        }
        if (function == Function::Library)
        {
            // The programs, four at a time (p.22), the chosen one's curve framed at the
            // right; STORE and RECALL along the bottom.
            if (! has (2))
                return false;
            paintProgramList (g, fields[0], 4, 16, 116, focus == 0, false);
            dotRect (g, 174, 0, 1, 47);
            const auto choice = storeChoice();
            if (choice.isNotEmpty() && flashOn())
                dotLabel (g, choice.substring (0, 11), 172, 53);
            dotKey (g, 59, 34, "STORE", focus == 1);
            dotKey (g, 98, 39, "RECALL", focus == 2);
            // The curve, 20 dots a decade (100 Hz at 187), 0 dB at 24, five rows to 6 dB;
            // filled between the curve and 0 dB (the EQ photo).
            dotFrame (g, 176, 8, 58, 33);
            for (int y : { 14, 19, 29, 34 })
            {
                dotRect (g, 177, y, 2, 1);
                dotRect (g, 231, y, 2, 1);
            }
            dotRect (g, 177, 24, 56, 1);
            for (int x : { 187, 207, 227 })
                dotRect (g, x, 22, 1, 5);
            // The selected strip's EQ (the EQ function's curve).
            const int e = eqStrip;
            auto v = [this] (int n) { return juce::jmax (0, pm.get (n)); };
            struct Band { double f, g, q; int shape; } curve[3];
            for (int b = 0; b < 3; ++b)
            {
                const int fi = v (kEq + 20 * (3 * b) + e), gi = v (kEq + 20 * (3 * b + 1) + e), qi = v (kEq + 20 * (3 * b + 2) + e);
                const float f = b == 2 ? kMid[30 + juce::jmin (fi, 25)] : kMid[juce::jmin (fi, b == 0 ? 30 : 55)];
                const bool shelf = b != 1 && qi == 9;
                curve[b] = { f, (double) (gi - 15), kQ[juce::jmin (qi, 8)], shelf ? (b == 0 ? 1 : 2) : 0 };
            }
            const bool on = v (kEqOn + e) != 0;
            for (int x = 177; x <= 232; ++x)
            {
                const double f = 100.0 * std::pow (10.0, (double) (x - 187) / 20.0);
                double db = 0.0;
                if (on)
                    for (auto& b : curve)
                        if (b.g != 0.0)
                            db += bandDb (f, b.f, b.g, b.q, b.shape);
                const int y = 24 - juce::roundToInt (juce::jlimit (-18.0, 18.0, db) * 15.0 / 18.0);
                dotRect (g, x, juce::jmin (y, 24), 1, std::abs (y - 24) + 1);
            }
            dotBottomRule (g);
            return true;
        }
        if (function == Function::TitleEdit)
        {
            // "Press "ENTER" to store." between its bars (pp.22, 36, 77); the characters around
            // the cursor's in a box, its own inverted in the middle; the number and the name, the
            // cursor's character inverted; an effect's or a processor's type in brackets; CANCEL.
            if (fields.empty())
                return false;
            const int n = (int) fields.size() - 1;
            const juce::String press = "Press \"ENTER\" to store.";
            const int px = 143 - (6 * press.length() - 1) / 2 - 1;
            dotLabel (g, press, px, 0);
            for (int k = 0; k < 3; ++k)
            {
                dotRect (g, px - 12, 1 + 2 * k, 10, 1);
                dotRect (g, px + 6 * press.length(), 1 + 2 * k, 10, 1);
            }
            dotRect (g, 100, 20, 85, 2);
            dotRect (g, 100, 33, 85, 2);
            dotRect (g, 100, 22, 2, 11);
            dotRect (g, 183, 22, 2, 11);
            const int at = juce::isPositiveAndBelow (focus, n) ? fields[(size_t) focus].get() : -1;
            for (int k = 0; k < 13; ++k)
            {
                const int c = at < 0 ? k : at - 6 + k;
                if (c < 0 || c >= kTitleChars.length())
                    continue;
                const auto ch = juce::String::charToString (kTitleChars[c]);
                if (c == at)
                    dotInverse (g, 139, 23, 7, 9, ch, 140, 24);
                else
                    dotLabel (g, ch, 104 + 6 * k, 24);
            }
            // The number before the name: "31. " (the EQ's, p.22), "31." (an effect's, p.36), "01." (a memory's).
            const auto number = nameLibrary >= 0 ? juce::String (nameProgram + 1) + (nameLibrary == ProMix::Eq ? ". " : ".")
                                                 : juce::String (titleMemory).paddedLeft ('0', 2) + ".";
            dotLabel (g, number, 110 - 6 * number.length(), 40);
            for (int k = 0; k < n; ++k)
            {
                const auto ch = fields[(size_t) k].text();
                const int x = 110 + 6 * k;
                if (focus == k)
                    dotInverse (g, x - 1, 39, 7, 9, ch, x, 40);
                else
                    dotLabel (g, ch, x, 40);
            }
            if (nameLibrary == ProMix::Effects || nameLibrary == ProMix::Dynamics)
            {
                // Thirteen wide in its brackets, as pp.36 and 77 picture both.
                const auto type = pm.programType (nameLibrary, nameTarget);
                if (type.isNotEmpty())
                    dotLabel (g, "(" + type.paddedRight (' ', 13).substring (0, 13) + ")", 98, 48);
            }
            dotKey (g, 198, 33, "CANCEL", focus == n);
            return true;
        }
        if (function == Function::MemoryStore || function == Function::MemoryRecall)
        {
            // "Press "RECALL" to recall." between three bars each side (pp.63-65); the memories
            // five at a time, going round, the chosen one in the middle row (inverted under the
            // cursor), the current one's "." an "="; PROTECT over them when the chosen one's
            // group is protected.
            if (! has (0))
                return false;
            const bool store = function == Function::MemoryStore;
            const juce::String press = store ? "Press \"STORE\" to store." : "Press \"RECALL\" to recall.";
            const int x = 143 - (6 * press.length() - 1) / 2 - 1;
            dotLabel (g, press, x, 0);
            for (int k = 0; k < 3; ++k)
            {
                dotRect (g, x - 12, 1 + 2 * k, 10, 1);
                dotRect (g, x + 6 * press.length(), 1 + 2 * k, 10, 1);
            }
            dotRect (g, 138, 16, 1, 48);
            const auto& list = fields[0];
            const int count = 51, current = list.get(), chosen = list.pending >= 0 ? list.pending : juce::jmax (0, current);
            const bool flashing = isFlashing (list);
            for (int k = 0; k < 5; ++k)
            {
                const int m = (chosen - 2 + k + count) % count, y = 24 + 8 * k;
                auto text = list.item ? list.item (m) : juce::String();
                if (m == current)
                    text = text.replaceSection (2, 1, "=");
                text = text.substring (0, 12);
                const bool sel = k == 2 && (! flashing || flashOn());
                if (sel && focus == 0)
                    dotInverse (g, 58, y - 1, 76, 9, text, 62, y);
                else
                {
                    if (sel)
                        dotFrame (g, 58, y - 1, 76, 9);
                    dotLabel (g, text, 62, y);
                }
            }
            if (chosen > 0 && isProtected && isProtected (chosen <= 25 ? 0 : 1))
            {
                dotRect (g, 70, 16, 53, 7);
                g.setColour (kLcd);
                dotSmall (g, "PROTECT", 76, 17);
                g.setColour (kPixel);
            }
            return true;
        }
        if (function == Function::Group)
        {
            // The channels' numbers across the top (p.56), the groups A-D down the left, the
            // shown group's row inverted with its letter in brackets; a disc where a channel is
            // in a group, a dot where not. BAL ADJ at the right; SEL = GROUP under the rule.
            if (! has (18))
                return false;
            const auto colX = [] (int m) { return m < 16 ? 82 + 6 * (m % 4) + 30 * (m / 4) : 202; };
            dotLabel (g, "GRP", 56, 0);
            dotBitmap (g, kStampMeterNums, 80, 0);
            dotBitmap (g, kStampGroupSt, 200, 0);
            if (focus >= 2 && focus < 19)
            {
                // The cursor's channel: its number inverted.
                const int cx = colX (focus - 2);
                dotRect (g, cx - 3, 0, 7, 7);
                juce::Path clip;
                clip.addRectangle ((float) (cx - 3) / dotsPerX, 0.0f, 7.0f / dotsPerX, 7.0f / dotsPerY);
                g.saveState();
                g.reduceClipRegion (clip);
                g.setColour (kLcd);
                dotBitmap (g, kStampMeterNums, 80, 0);
                dotBitmap (g, kStampGroupSt, 200, 0);
                g.restoreState();
                g.setColour (kPixel);
            }
            const int shown = juce::jlimit (0, 3, pm.get (kGroupSelect));
            for (int grp = 0; grp < 4; ++grp)
            {
                const int y = 8 + 8 * grp;
                const bool inverted = grp == shown;
                g.setColour (kPixel);
                if (inverted)
                    dotRect (g, 56, y - 1, 150, 9);
                g.setColour (inverted ? kLcd : kPixel);
                const auto letter = juce::String::charToString ((juce::juce_wchar) ('A' + grp));
                dotLabel (g, inverted ? "[" + letter + "]" : letter, inverted ? 56 : 62, y);
                for (int m = 0; m < 17; ++m)
                {
                    const int cx = colX (m);
                    if (pm.get (kGroup + m) == grp + 1)
                    {
                        dotRect (g, cx - 1, y + 1, 3, 1);
                        dotRect (g, cx - 2, y + 2, 5, 3);
                        dotRect (g, cx - 1, y + 5, 3, 1);
                    }
                    else
                        dotRect (g, cx, y + 3, 1, 1);
                }
                g.setColour (kPixel);
            }
            dotRect (g, 208, 7, 1, 40);
            dotBitmap (g, kStampBalOval, 214, 8);
            dotSmall (g, "BAL", 212, 16);
            dotSmall (g, "ADJ:", 212, 22);
            if (focus == 1)
            {
                dotRect (g, 210, 28, 24, 13);
                g.setColour (kLcd);
            }
            dotTitle (g, fields[1].text(), 212, 30);
            g.setColour (kPixel);
            dotBottomRule (g);
            dotBitmap (g, kStampSelKey, 86, 51);
            dotLabel (g, "SEL = GROUP", 104, 53);
            const auto letter = juce::String::charToString ((juce::juce_wchar) ('A' + shown));
            if (focus == 0)
                dotInverse (g, 175, 52, 7, 9, letter, 176, 53);
            else
                dotLabel (g, letter, 176, 53);
            return true;
        }
        if (function == Function::Pair)
        {
            // The eight pairs' boxes in two rows (p.58), their channels at the ends, the stereo
            // mark between them when paired, the cursor's inverted; under them the cursor's pair
            // and its setting, inverted (another one chosen flashing until ENTER).
            if (! has (7))
                return false;
            for (int p = 0; p < 8; ++p)
            {
                const int x = 61 + 42 * (p % 4), y = p < 4 ? 6 : 22;
                const bool focused = focus == p;
                g.setColour (kPixel);
                if (focused)
                    dotRect (g, x, y, 37, 11);
                else
                    dotFrame (g, x, y, 37, 11);
                g.setColour (focused ? kLcd : kPixel);
                const auto odd = juce::String (2 * p + 1), even = juce::String (2 * p + 2);
                dotLabel (g, odd, odd.length() == 1 ? x + 4 : x + 1, y + 2);
                if (even.length() == 1)
                    dotLabel (g, even, x + 28, y + 2);
                else
                {
                    dotLabel (g, even.substring (0, 1), x + 25, y + 2); // two digits five apart (the picture)
                    dotLabel (g, even.substring (1), x + 30, y + 2);
                }
                if (pm.get (kPairFlag + p) == 1)
                    dotBitmap (g, kStampPaired, x + 14, y + 3);
                g.setColour (kPixel);
            }
            if (juce::isPositiveAndBelow (focus, 8))
            {
                const auto& f = fields[(size_t) focus];
                const auto name = "CH" + juce::String (2 * focus + 1) + "-" + juce::String (2 * focus + 2);
                dotLabel (g, name, 122 - 6 * name.length(), 48);
                dotLabel (g, ":", 134, 48);
                const auto value = f.pending >= 0 && f.textOf ? f.textOf (f.pending) : f.text();
                const int w = juce::jmax (55, 6 * value.length() + 7);
                if (! isFlashing (f) || flashOn())
                    dotInverse (g, 139, 47, w, 9, value, 140, 48);
                else
                    dotLabel (g, value, 140, 48);
            }
            return true;
        }
        if (function == Function::Meter && page == 1)
        {
            // ST IN's, the returns' and SEND3's and SEND4's meters (p.19), the link back to the
            // channels' at the left; PEAK HOLD under the rule as on the first page.
            if (! has (0))
                return false;
            sheet (59, 3);
            dotSendName (g, "CH16", 59, 16);
            dotBitmap (g, kStampScale, 80, 1);
            const int ticks[] = { 100, 106, 130, 136, 160, 166, 184, 202 };
            for (int r = 0; r < 5; ++r)
            {
                dotRect (g, 97, 7 + 8 * r, 122, 1);
                for (int x : ticks)
                    dotRect (g, x, 6 + 8 * r, 1, 1);
            }
            // The inputs post GAIN, the returns post effect, SEND3 and SEND4 post fader (p.19).
            const auto& aux = ctx.engine.getAux();
            const auto& buses = ctx.engine.getBuses();
            const auto pick = [] (const MixerEngine::StripList& l, int k) -> Strip* { return juce::isPositiveAndBelow (k, (int) l.size()) ? l[(size_t) k].get() : nullptr; };
            for (int i = 0; i < 8; ++i)
            {
                const int level = i < 6 ? lit (pick (aux, i / 2), i % 2, MeterPoint::Input) : lit (pick (buses, i - 4), 0, MeterPoint::Output);
                peaks[(size_t) i] = peakHold() ? juce::jmax (peaks[(size_t) i], level) : 0;
                dotBands (g, ticks[i] - 2, 39, 4, level);
                if (peakHold() && peaks[(size_t) i] > level)
                    dotFrame (g, ticks[i] - 2, 33 - 8 * (peaks[(size_t) i] - 1), 4, 4);
            }
            dotSendName (g, "ST", 94, 40);
            dotSendName (g, "IN", 105, 40);
            dotSendName (g, "RTN1", 124, 40);
            dotSendName (g, "RTN2", 154, 40);
            dotSendName (g, "S3", 180, 40);
            dotSendName (g, "S4", 198, 40);
            dotBottomRule (g);
            dotLabel (g, "PEAK HOLD:", 104, 53);
            const auto value = fields[0].text();
            dotInverse (g, 164, 51, 21, 11, value, 164 + (22 - 6 * value.length()) / 2, 53);
            return true;
        }
        if (function == Function::Phase)
        {
            // Each input's phase in a ring, N or R in it, its number under it (p.20); a pair's
            // two in one ring; the cursor's inverted. The link to PAN at the left; the legend under the rule.
            if (! has (16))
                return false;
            sheet (56, 3);
            dotSendName (g, "PAN", 57, 16);
            const auto ring = [&g] (int x, int y, int w, bool filled)
            {
                static const int inset[] = { 5, 3, 2, 1, 1, 0, 0, 0, 0, 1, 1, 2, 3, 5 };
                for (int r = 0; r < 14; ++r)
                {
                    const int a = x + inset[r], b = x + w - 1 - inset[r];
                    if (filled || r == 0 || r == 13)
                        dotRect (g, a, y + r, b - a + 1, 1);
                    else if (r == 1 || r == 12)
                    {
                        dotRect (g, a, y + r, 2, 1);
                        dotRect (g, b - 1, y + r, 2, 1);
                    }
                    else
                    {
                        dotRect (g, a, y + r, 1, 1);
                        dotRect (g, b, y + r, 1, 1);
                    }
                }
            };
            const auto stin = [&g] (int x, int y)
            {
                for (int r = 13; r < 20; ++r)
                    for (int c = 0; kStampStin[r][c] != 0; ++c)
                        if (kStampStin[r][c] == '#')
                            dotRect (g, x + c, y + r - 13, 1, 1);
            };
            for (int i = 0; i < 17; ++i)
            {
                const auto& f = fields[(size_t) i];
                const int left = i < 16 ? 74 + 18 * (i % 8) : 218, top = i < 8 ? 1 : 25;
                const bool pair = i < 16 && pm.get (kPairFlag + i / 2) == 1;
                if (! pair || i % 2 == 0)
                {
                    const bool focused = focus == i || (pair && focus == i + 1);
                    const int w = pair ? 32 : 14;
                    g.setColour (kPixel);
                    ring (left, top, w, focused);
                    g.setColour (focused ? kLcd : kPixel);
                    if (f.get() != 0)
                        dotBitmap (g, kStampPhaseR, left + (w - 6) / 2, top + 3);
                    else
                        dotBitmap (g, kStampPhaseN, left + (w - 6) / 2, top + 3);
                    g.setColour (kPixel);
                }
                if (i == 16)
                {
                    if (focus == 16)
                    {
                        dotRect (g, 215, 39, 20, 9);
                        g.setColour (kLcd);
                    }
                    stin (217, 40);
                    g.setColour (kPixel);
                    continue;
                }
                const auto label = juce::String (i + 1);
                const int x = left + (label.length() == 1 ? 5 : 1), y = top + 15;
                if (focus == i)
                    dotInverse (g, x - 3, y - 1, 6 * label.length() + 5, 9, label, x, y);
                else
                    dotLabel (g, label, x, y);
            }
            dotRect (g, 56, 47, 179, 1);
            dotLabel (g, "N=Normal Phase", 105, 48);
            dotLabel (g, "R=Reverse Phase", 105, 56);
            return true;
        }
        return false;
    }

    void Display::paintPage (juce::Graphics& g)
    {
        paintLeftColumn (g);
        const bool exact = paintExactPage (g) || paintGuidePage (g);

        const auto area = pageArea();
        // The link to METER's or PAN's other page: a page with an arrow, its name under it.
        auto paintLink = [&g, this] (const juce::String& name)
        {
            auto r = pageLink();
            const auto top = r.removeFromTop (r.getHeight() * 0.62f);
            const float side = juce::jmin (top.getHeight() - 2.0f, top.getWidth() - 2.0f, 38.0f);
            const auto icon = top.withSizeKeepingCentre (side * 0.92f, side);
            g.setColour (kPixel);
            // A sheet with its corner turned, and an arrow on it (the photos).
            {
                const float fold = side * 0.26f;
                juce::Path sheet;
                sheet.startNewSubPath (icon.getX(), icon.getY());
                sheet.lineTo (icon.getRight(), icon.getY());
                sheet.lineTo (icon.getRight(), icon.getBottom() - fold);
                sheet.lineTo (icon.getRight() - fold, icon.getBottom());
                sheet.lineTo (icon.getX(), icon.getBottom());
                sheet.closeSubPath();
                g.strokePath (sheet, juce::PathStrokeType (1.8f));
            }
            juce::Path arrow;
            const auto c = icon.getCentre();
            const float s = icon.getWidth() * 0.3f;
            arrow.addArrow ({ c.x - s, c.y, c.x + s, c.y }, s * 0.8f, s * 1.3f, s * 1.0f);
            g.fillPath (arrow);
            g.setFont (lcdFont (type::kValue, true));
            dotText (g, name, r, juce::Justification::centred);
        };
        // METER's scale, as the LCD prints it: CLIP, +12, +6, 0, -40 at their segments.
        // Five rows evenly (the METER and COMP photos), each with a ruled line under it.
        auto paintScale = [&g] (juce::Rectangle<float> col, juce::Rectangle<float> lines)
        {
            const float rowH = col.getHeight() / 5.0f, dy = 1.0f / dotsPerY;
            g.setColour (kPixel);
            for (int r = 0; r < 5; ++r)
            {
                const auto row = col.withY (col.getY() + rowH * (float) r).withHeight (rowH);
                // The scale's own six-row figures, right-aligned, over the rule.
                const int ruleY = juce::roundToInt ((row.getBottom() - dy) * dotsPerY), right = juce::roundToInt (col.getRight() * dotsPerX);
                for (int k = 0; k < 6; ++k)
                    for (int c = 0; kStampScale[8 * r + k][c] != 0; ++c)
                        if (kStampScale[8 * r + k][c] == '#')
                            dotRect (g, right - 16 + c, ruleY - 6 + k, 1, 1);
                const float y = (float) juce::roundToInt ((row.getBottom() - dy) * dotsPerY) / dotsPerY;
                g.fillRect (lines.getX(), y, lines.getWidth(), dy);
            }
        };
        // The meter at the right of a page (COMP's, a SEND's): where the COMP photo has it.
        const auto rightMeter = [&area] { return juce::Rectangle<float> (area.getX() + area.getWidth() * 0.725f, area.getY(), area.getWidth() * 0.275f, area.getHeight() * 0.72f); };
        if (! exact) switch (function)
        {
            case Function::Comp:
            {
                if (page != 0)
                {
                    // EDIT (p.76): the program's name over a rule; the gain curve
                    // beside the list; a rule over ON/OFF and PATCH.
                    const int prog = juce::jmax (0, pm.get (kCompType + processor));
                    paintEditHeader (g, area, juce::String (prog + 1) + "." + pm.programName (ProMix::Dynamics, prog), 0.71f);
                    g.fillRect (area.getX(), area.getY() + area.getHeight() * 0.79f, area.getWidth(), 1.5f);
                    g.setFont (lcdFont (type::kValue + 1.0f, true));
                    dotText (g, "PATCH:" + pm.text (kCompPatch + processor),
                                juce::Rectangle<float> (area.getX() + area.getWidth() * 0.34f, area.getY() + area.getHeight() * 0.8f, area.getWidth() * 0.4f,
                                                        area.getHeight() * 0.2f),
                                juce::Justification::centredLeft);
                    paintGainCurve (g, juce::Rectangle<float> (area.getX() + area.getWidth() * 0.5f, area.getY() + area.getHeight() * 0.2f,
                                                               area.getWidth() * 0.21f, area.getHeight() * 0.56f));
                }
                else
                {
                    // COMP and the processor's number, big and inverted; the rules under the setup and the list.
                    auto num = juce::Rectangle<float> (area.getX(), area.getY(), area.getWidth() * 0.18f, area.getHeight() * 0.34f).reduced (4.0f, 2.0f);
                    g.setColour (kPixel);
                    g.setFont (lcdFont (type::kValue + 3.0f));
                    dotText (g, "COMP", num.removeFromTop (num.getHeight() * 0.36f), juce::Justification::centred);
                    const auto box = num.withSizeKeepingCentre (juce::jmin (num.getWidth(), num.getHeight() * 0.95f), num.getHeight() * 0.95f);
                    g.fillRect (box);
                    g.setColour (kLcd);
                    g.setFont (lcdFont (box.getHeight() * 0.9f, true));
                    dotText (g, juce::String (processor + 1), box, juce::Justification::centred);
                    g.setColour (kPixel);
                    g.fillRect (area.getX() - 8.0f, area.getY() + area.getHeight() * 0.354f, area.getWidth() * 0.72f, 1.5f);
                    g.fillRect (area.getX() - 8.0f, area.getY() + area.getHeight() * 0.727f, area.getWidth() + 8.0f, 1.5f);
                }
                // At the right, the processor's gain reduction (top down, p.72) and
                // its output level, on what it's patched to.
                const int patch = pm.get (kCompPatch + processor);
                auto& e = ctx.engine;
                auto pick = [] (const MixerEngine::StripList& l, int k) -> Strip* { return juce::isPositiveAndBelow (k, (int) l.size()) ? l[(size_t) k].get() : nullptr; };
                Strip* st = patch >= 1 && patch <= 16 ? pick (e.getChannels(), patch - 1) : patch == 17 ? pick (e.getBuses(), 2)
                          : patch == 18 ? pick (e.getBuses(), 3) : patch == 19 ? pick (e.getMains(), 0) : nullptr;
                const float gr = st != nullptr ? std::abs (st->meters.dynReductionDb.load()) : 0.0f;
                const float out = juce::Decibels::gainToDecibels (st != nullptr ? ctx.meters.get (st, MeterPoint::Output, 0) : 0.0f, -100.0f);
                auto m = rightMeter();
                g.setColour (kPixel);
                g.fillRect (m.getX() - 4.0f, m.getY(), 1.5f, m.getHeight());
                auto labels = m.removeFromBottom (24.0f);
                auto bars = m.withTrimmedLeft (m.getWidth() * 0.56f).reduced (2.0f, 2.0f);
                paintScale (m.withWidth (m.getWidth() * 0.52f).withTrimmedTop (2.0f).withTrimmedBottom (2.0f), bars);
                g.setColour (kPixel);
                g.setFont (lcdFont (type::kLabel, true));
                dotText (g, "GR OUT", labels.withTrimmedLeft (m.getWidth() * 0.18f), juce::Justification::centred);
                auto grBar = bars.removeFromLeft (bars.getWidth() / 2.0f).reduced (bars.getWidth() * 0.15f, 0.0f);
                auto outBar = bars.reduced (bars.getWidth() * 0.15f, 0.0f);
                g.fillRect (grBar.withHeight (grBar.getHeight() * juce::jlimit (0.0f, 1.0f, gr / 30.0f)));
                // OUT on the scale's rows (0 at -20 dBFS: METER's).
                g.fillRect (outBar.withTop (outBar.getBottom() - outBar.getHeight() * (float) meterBands (out) / 5.0f));
                if (focus >= 0 && focus < (int) fields.size())
                {
                    // STORE's choice, waiting for ENTER.
                    const auto& f = fields[(size_t) focus];
                    if (f.style == Field::Style::Button && f.textOf && f.pending >= 0 && flashOn()) // flashing until ENTER
                    {
                        g.setFont (lcdFont (type::kLabel, true));
                        dotText (g, "> " + f.textOf (f.pending),
                                          juce::Rectangle<float> (area.getX() + area.getWidth() * 0.7f, area.getY() + area.getHeight() * 0.8f, area.getWidth() * 0.3f,
                                                                  area.getHeight() * 0.2f).toNearestInt(),
                                          juce::Justification::centredRight, 2, 0.6f);
                    }
                }
                break;
            }
            case Function::Pan:
                if (page == 0)
                {
                    paintLink ("STIN");
                    // The rule; under it the selected channel's pan as a slider.
                    g.setColour (kPixel);
                    g.fillRect (area.getX(), area.getY() + area.getHeight() * 0.7f, area.getWidth(), 1.5f);
                    g.fillRect (area.getX() + area.getWidth() * 0.594f, area.getY() + area.getHeight() * 0.72f, 1.5f, area.getHeight() * 0.28f);
                    if (eqStrip < 16)
                    {
                        auto row = juce::Rectangle<float> (area.getX(), area.getY() + area.getHeight() * 0.74f, area.getWidth() * 0.585f, area.getHeight() * 0.24f);
                        g.setFont (lcdFont (type::kValue + 2.0f, true));
                        dotText (g, juce::String (eqStrip + 1), row.removeFromLeft (30.0f), juce::Justification::centredLeft);
                        auto value = row.removeFromRight (60.0f).reduced (2.0f, 3.0f);
                        g.fillRect (value);
                        g.setColour (kLcd);
                        dotText (g, pm.text (kChPan + eqStrip), value.withTrimmedLeft (5.0f), juce::Justification::centredLeft);
                        g.setColour (kPixel);
                        auto bar = row.reduced (6.0f, row.getHeight() * 0.3f);
                        g.drawRect (bar, 1.5f);
                        const int steps = juce::jmax (2, pm.steps (kChPan + eqStrip));
                        const float x = bar.getX() + bar.getWidth() * (float) juce::jmax (0, pm.get (kChPan + eqStrip)) / (float) (steps - 1);
                        g.fillRect (x - 2.0f, bar.getY() - 4.0f, 4.0f, bar.getHeight() + 8.0f);
                    }
                }
                else
                {
                    // The knobs' names over them; the rule; under it the selected strip's pans.
                    g.setColour (kPixel);
                    g.setFont (lcdFont (type::kValue + 1.0f, true));
                    const std::pair<float, const char*> heads[] = { { 0.0f, "ST IN" }, { 0.2f, "RTN1" }, { 0.4f, "RTN2" }, { 0.6f, "STOUT" }, { 0.81f, "S3-4" } };
                    for (auto [x, text] : heads)
                        if (x < 0.75f || pm.get (kSend34Flag) == 1)
                            dotText (g, text, juce::Rectangle<float> (area.getX() + area.getWidth() * x, area.getY(), area.getWidth() * (x < 0.75f ? 0.21f : 0.16f), area.getHeight() * 0.16f),
                                     juce::Justification::centred);
                    g.fillRect (area.getX(), area.getY() + area.getHeight() * 0.7f, area.getWidth(), 1.5f);
                    if (eqStrip >= 16 && selSend < 0)
                    {
                        const char* names[] = { "ST IN", "RTN1", "RTN2", "ST OUT" };
                        juce::String line = names[juce::jlimit (0, 3, eqStrip - 16)];
                        if (eqStrip < 19)
                            line << "  L:" << pm.text (60 + 2 * (eqStrip - 16)) << "  R:" << pm.text (61 + 2 * (eqStrip - 16));
                        else
                            line << "  BAL:" << pm.text (67);
                        g.setFont (lcdFont (type::kValue + 2.0f, true));
                        dotText (g, line, juce::Rectangle<float> (area.getX(), area.getY() + area.getHeight() * 0.74f, area.getWidth(), area.getHeight() * 0.24f),
                                 juce::Justification::centredLeft);
                    }
                }
                break;
            case Function::Send1:
            case Function::Send2:
                if (page != 0)
                {
                    // EFFECT EDIT (p.35): the program's name over a rule, "(FADER = SEND1)"
                    // under the list.
                    const int prog = juce::jmax (0, pm.get (kFxType + (function == Function::Send1 ? 0 : 1)));
                    paintEditHeader (g, area, juce::String (prog + 1) + "." + pm.programName (ProMix::Effects, prog), 0.71f);
                    g.setFont (lcdFont (type::kValue + 1.0f, true));
                    dotText (g, function == Function::Send1 ? "(FADER = SEND1)" : "(FADER = SEND2)",
                                juce::Rectangle<float> (area.getX(), area.getY() + area.getHeight() * 0.78f, area.getWidth() * 0.71f, area.getHeight() * 0.2f),
                                juce::Justification::centred);
                }
                if (page == 0)
                {
                    // "(FADER = SEND1)" under the list, the rules; STORE's choice waiting for ENTER.
                    g.setColour (kPixel);
                    g.fillRect (area.getX(), area.getY() + area.getHeight() * 0.62f, area.getWidth() * 0.71f, 1.5f);
                    g.fillRect (area.getX(), area.getY() + area.getHeight() * 0.77f, area.getWidth(), 1.5f);
                    g.setFont (lcdFont (type::kValue + 1.0f, true));
                    dotText (g, function == Function::Send1 ? "(FADER = SEND1)" : "(FADER = SEND2)",
                                juce::Rectangle<float> (area.getX(), area.getY() + area.getHeight() * 0.62f, area.getWidth() * 0.71f, area.getHeight() * 0.15f),
                                juce::Justification::centred);
                    if (juce::isPositiveAndBelow (focus, (int) fields.size()))
                    {
                        const auto& f = fields[(size_t) focus];
                        if (f.style == Field::Style::Button && f.textOf && f.pending >= 0 && flashOn()) // flashing until ENTER
                            dotText (g, "> " + f.textOf (f.pending),
                                              juce::Rectangle<float> (area.getX(), area.getY() + area.getHeight() * 0.62f, area.getWidth() * 0.71f, area.getHeight() * 0.15f).toNearestInt(),
                                              juce::Justification::centredRight, 1, 0.6f);
                    }
                }
                {
                    // The effect's return at the right (pp.32, 35): the CLIP ... -40
                    // scale, the L and R meters on its segments, "RTN1 L R" under them.
                    const auto& aux = ctx.engine.getAux();
                    const int fx = function == Function::Send1 ? 1 : 2;
                    auto* rtn = fx < (int) aux.size() ? aux[(size_t) fx].get() : nullptr;
                    auto m = rightMeter();
                    g.setColour (kPixel);
                    g.fillRect (m.getX() - 4.0f, m.getY(), 1.5f, m.getHeight());
                    auto labels = m.removeFromBottom (18.0f);
                    auto bars = m.withTrimmedLeft (m.getWidth() * 0.56f).reduced (2.0f, 2.0f);
                    paintScale (m.withWidth (m.getWidth() * 0.52f).withTrimmedTop (2.0f).withTrimmedBottom (2.0f), bars);
                    g.setColour (kPixel);
                    g.setFont (lcdFont (type::kLabel, true));
                    dotText (g, fx == 1 ? "RTN1 L R" : "RTN2 L R", labels, juce::Justification::centredRight);
                    // On the scale's rows (0 at -20 dBFS: METER's).
                    for (int ch = 0; ch < 2; ++ch)
                    {
                        auto col = bars.withWidth (bars.getWidth() / 2.0f).withX (bars.getX() + bars.getWidth() / 2.0f * (float) ch).reduced (bars.getWidth() * 0.08f, 0.0f);
                        const float db = juce::Decibels::gainToDecibels (rtn != nullptr ? ctx.meters.get (rtn, MeterPoint::Output, ch) : 0.0f, -100.0f);
                        g.fillRect (col.withTop (col.getBottom() - col.getHeight() * (float) meterBands (db) / 5.0f));
                    }
                }
                break;
            case Function::Send3:
            case Function::Send4:
            {
                // "(FADER = SEND3)" over a rule (p.45); the send's level at the right
                // on the CLIP ... -40 scale, its name under it (both, as a stereo pair).
                const bool stereo = pm.get (kSend34Flag) == 1;
                const int send = function == Function::Send3 ? 2 : 3;
                g.setColour (kPixel);
                g.setFont (lcdFont (type::kValue + 1.0f, true));
                dotText (g, stereo ? "(FADER = SEND3-4)" : function == Function::Send3 ? "(FADER = SEND3)" : "(FADER = SEND4)",
                            juce::Rectangle<float> (area.getX(), area.getY() + area.getHeight() * 0.62f, area.getWidth() * 0.71f, area.getHeight() * 0.15f),
                            juce::Justification::centred);
                g.fillRect (area.getX(), area.getY() + area.getHeight() * 0.77f, area.getWidth(), 1.5f);
                auto m = rightMeter();
                g.fillRect (m.getX() - 4.0f, m.getY(), 1.5f, m.getHeight());
                auto labels = m.removeFromBottom (18.0f);
                auto bars = m.withTrimmedLeft (m.getWidth() * 0.56f).reduced (2.0f, 2.0f);
                paintScale (m.withWidth (m.getWidth() * 0.52f).withTrimmedTop (2.0f).withTrimmedBottom (2.0f), bars);
                g.setColour (kPixel);
                g.setFont (lcdFont (type::kLabel, true));
                dotText (g, stereo ? "SEND3-4" : send == 2 ? "SEND3" : "SEND4", labels, juce::Justification::centredRight);
                const auto& buses = ctx.engine.getBuses();
                auto* bus = juce::isPositiveAndBelow (stereo ? 2 : send, (int) buses.size()) ? buses[(size_t) (stereo ? 2 : send)].get() : nullptr;
                const int sides = stereo ? 2 : 1;
                for (int ch = 0; ch < sides; ++ch)
                {
                    auto col = bars.withWidth (bars.getWidth() / (float) sides).withX (bars.getX() + bars.getWidth() / (float) sides * (float) ch)
                                   .reduced (bars.getWidth() * 0.08f, 0.0f);
                    const float db = juce::Decibels::gainToDecibels (bus != nullptr ? ctx.meters.get (bus, MeterPoint::Output, ch) : 0.0f, -100.0f);
                    g.fillRect (col.withTop (col.getBottom() - col.getHeight() * (float) meterBands (db) / 5.0f));
                }
                break;
            }
            case Function::Meter:
            {
                // The scale at the left, the meters, the other page's link; PEAK HOLD under them.
                // Laid out from the METER photo.
                const float a = area.getY(), h = area.getHeight();
                const juce::Rectangle<float> scale (area.getX(), a, area.getWidth() * 0.17f, h * 0.595f);
                const juce::Rectangle<float> bars (area.getX() + area.getWidth() * 0.181f, a, area.getWidth() * 0.65f, h * 0.70f);
                paintScale (scale, bars.withHeight (h * 0.595f));
                paintMeters (g, bars);
                paintLink (page == 0 ? "STIN" : "CH");
                g.setColour (kPixel);
                g.fillRect (area.getX() - 8.0f, a + h * 0.727f, area.getWidth() + 8.0f, 1.5f);
                break;
            }
            case Function::EqLow:
            case Function::EqMid:
            case Function::EqHigh:
            {
                paintEqCurve (g, area.withHeight (area.getHeight() * 0.46f));
                // The table as the EQ photo has it: LOW, MID, HIGH heading their columns,
                // G, F, Q boxed down the left of the rows under the heading.
                const float headY = area.getY() + area.getHeight() * 0.479f, gridY = area.getY() + area.getHeight() * 0.6f;
                const float rowH = area.getHeight() * 0.118f, bottom = gridY + 3.0f * rowH;
                const float colX = area.getX() + area.getWidth() * 0.232f, colW = area.getWidth() * 0.2365f;
                const float nameX = area.getX() + area.getWidth() * 0.158f, nameW = colX - nameX;
                g.setColour (kPixel);
                g.drawRect (juce::Rectangle<float> (colX, headY, colW * 3.0f, bottom - headY), 1.5f);
                g.fillRect (colX, gridY - 1.0f, colW * 3.0f, 1.5f);
                g.setFont (lcdFont (type::kValue + 1.0f, true));
                const char* bands[] = { "LOW", "MID", "HIGH" };
                for (int band = 0; band < 3; ++band)
                {
                    const float x = colX + colW * (float) band;
                    dotText (g, bands[band], juce::Rectangle<float> (x, headY, colW, gridY - headY), juce::Justification::centred);
                    g.fillRect (x, headY, 1.0f, bottom - headY);
                }
                const char* rows[] = { "G", "F", "Q" };
                for (int r = 0; r < 3; ++r)
                {
                    const auto cell = juce::Rectangle<float> (nameX, gridY + rowH * (float) r, nameW, rowH);
                    g.drawRect (cell, 1.2f);
                    dotText (g, rows[r], cell, juce::Justification::centred);
                }
                break;
            }
            case Function::Library:
                // The curve at the right, framed; the rule over STORE and RECALL.
                paintEqCurve (g, juce::Rectangle<float> (area.getX() + area.getWidth() * 0.66f, area.getY(), area.getWidth() * 0.34f, area.getHeight() * 0.74f));
                g.setColour (kPixel);
                g.drawRect (juce::Rectangle<float> (area.getX() + area.getWidth() * 0.66f, area.getY(), area.getWidth() * 0.34f, area.getHeight() * 0.74f), 1.5f);
                g.fillRect (area.getX(), area.getY() + area.getHeight() * 0.77f, area.getWidth(), 1.5f);
                break;
            case Function::Utility:
            case Function::Midi:
            {
                // The page's name over its hatched bar (pp.81-91).
                const juce::String name = page == 0 ? juce::String (function == Function::Utility ? "UTILITY" : "MIDI") : juce::String (function == Function::Utility ? kUtilityItems[juce::jlimit (0, (int) std::size (kUtilityItems) - 1, page - 1)] : kMidiItems[juce::jlimit (0, 5, page - 1)]);
                g.setColour (kPixel);
                dotHatchTitle (g, name);
                g.setFont (lcdFont (type::kValue + 2.0f, false));
                if (function == Function::Utility && page == 1)
                {
                    // ASSIGN over its three; the meters of SEND3, SEND4 and ST OUT.
                    dotText (g, "ASSIGN", juce::Rectangle<float> (area.getX(), area.getY() + area.getHeight() * 0.17f, area.getWidth() * 0.3f, area.getHeight() * 0.12f),
                                juce::Justification::centredLeft);
                    // Clear of the fader at its left and of EXIT at its right.
                    auto m = juce::Rectangle<float> (area.getX() + area.getWidth() * 0.56f, area.getY() + area.getHeight() * 0.2f, area.getWidth() * 0.26f, area.getHeight() * 0.74f);
                    auto labels = m.removeFromBottom (18.0f);
                    auto scale = m.removeFromLeft (m.getWidth() * 0.36f);
                    paintScale (scale, m);
                    auto& e = ctx.engine;
                    const auto& buses = e.getBuses();
                    const auto& mains = e.getMains();
                    Strip* strips[] = { buses.size() > 2 ? buses[2].get() : nullptr, buses.size() > 3 ? buses[3].get() : nullptr,
                                        mains.empty() ? nullptr : mains[0].get(), mains.empty() ? nullptr : mains[0].get() };
                    const float bw = m.getWidth() / 4.0f;
                    for (int k = 0; k < 4; ++k)
                    {
                        const float db = juce::Decibels::gainToDecibels (strips[k] != nullptr ? ctx.meters.get (strips[k], MeterPoint::Output, k == 3 ? 1 : 0) : 0.0f, -100.0f);
                        auto bar = juce::Rectangle<float> (m.getX() + bw * (float) k, m.getY(), bw, m.getHeight()).reduced (bw * 0.2f, 0.0f);
                        g.setColour (kPixel);
                        g.fillRect (bar.withTop (bar.getBottom() - bar.getHeight() * (float) meterBands (db) / 5.0f));
                    }
                    g.setFont (lcdFont (type::kValue + 1.0f, true));
                    dotText (g, "34", labels.withWidth (bw * 2.0f).withX (m.getX()), juce::Justification::centred);
                    dotText (g, "ST", labels.withWidth (bw * 2.0f).withX (m.getX() + bw * 2.0f), juce::Justification::centred);
                }
                if (midiPage() == 0 && fields.size() > 3)
                {
                    // The table's heads and its kinds, ruled.
                    const char* heads[] = { "TX", "RX", "OMNI", "ECHO" };
                    const char* kinds[] = { "PROGRAM", "CONTROL", "BULK" };
                    g.setFont (lcdFont (type::kValue + 1.0f, true));
                    for (int s = 0; s < 4; ++s)
                    {
                        const auto r = juce::Rectangle<float> (area.getX() + area.getWidth() * (0.22f + 0.15f * (float) s), area.getY() + area.getHeight() * 0.31f,
                                                               area.getWidth() * 0.15f, area.getHeight() * 0.11f);
                        g.drawRect (r, 1.0f);
                        dotText (g, heads[s], r, juce::Justification::centred);
                    }
                    for (int k = 0; k < 3; ++k)
                    {
                        const auto r = juce::Rectangle<float> (area.getX() + area.getWidth() * 0.02f, area.getY() + area.getHeight() * (0.43f + 0.14f * (float) k),
                                                               area.getWidth() * 0.19f, area.getHeight() * 0.12f);
                        g.drawRect (r, 1.5f);
                        dotText (g, kinds[k], r, juce::Justification::centred);
                    }
                    g.drawRect (juce::Rectangle<float> (area.getX() + area.getWidth() * 0.22f, area.getY() + area.getHeight() * 0.42f, area.getWidth() * 0.6f, area.getHeight() * 0.42f), 1.5f);
                }
                if (midiPage() == 1)
                {
                    // SCENE's first and last memories: "01-50".
                    g.setFont (lcdFont (type::kValue + 2.0f, false));
                    dotText (g, "-", juce::Rectangle<float> (area.getX() + area.getWidth() * 0.625f, area.getY() + area.getHeight() * 0.285f, area.getWidth() * 0.035f,
                                                             area.getHeight() * 0.135f), juce::Justification::centred);
                    // The status line, in brackets: the data going out (p.85).
                    const auto status = juce::Rectangle<float> (area.getX(), area.getY() + area.getHeight() * 0.835f, area.getWidth() * 0.83f, area.getHeight() * 0.135f);
                    dotText (g, "[", status, juce::Justification::centredLeft);
                    dotText (g, "]", status, juce::Justification::centredRight);
                    auto* midi = dynamic_cast<ProMixMidi*> (ctx.consoleMidi);
                    if (bulkRunning && midi != nullptr)
                        dotText (g, midi->getBulkSending(), status.reduced (12.0f, 0.0f), juce::Justification::centredLeft);
                }
                if (function == Function::Utility && page == (int) std::size (kUtilityItems) && confirmText.isEmpty())
                {
                    // INITIALIZE: what it does (p.92).
                    g.setFont (lcdFont (type::kValue + 2.0f, false));
                    auto lines = juce::Rectangle<float> (area.getX(), area.getY() + area.getHeight() * 0.22f, area.getWidth(), area.getHeight() * 0.54f);
                    const float lineH = lines.getHeight() / 3.0f;
                    for (auto* text : { "Clears memories 01-50,", "user programs, tables;", "Edit Buffer: scene 00." })
                        dotText (g, text, lines.removeFromTop (lineH), juce::Justification::centred);
                }
                if (midiPage() == 2 && confirmText.isEmpty())
                {
                    // PGM | MEM heads over the table's frame.
                    g.setFont (lcdFont (type::kValue + 1.0f, true));
                    for (int c = 0; c < 3; ++c)
                        dotText (g, "PGM | MEM", juce::Rectangle<float> (area.getX() + area.getWidth() * (0.04f + 0.25f * (float) c), area.getY() + area.getHeight() * 0.38f,
                                                                         area.getWidth() * 0.24f, area.getHeight() * 0.11f), juce::Justification::centredLeft);
                    g.drawRect (juce::Rectangle<float> (area.getX() + area.getWidth() * 0.02f, area.getY() + area.getHeight() * 0.49f, area.getWidth() * 0.79f, area.getHeight() * 0.5f), 1.5f);
                }
                if (midiPage() == 3 && confirmText.isEmpty())
                {
                    // NO. NAME BANK NO. over the table's frame.
                    g.setFont (lcdFont (type::kValue + 1.0f, true));
                    const std::pair<float, const char*> heads[] = { { 0.0f, "NO." }, { 0.14f, "NAME" }, { 0.54f, "BANK" }, { 0.68f, "NO." } };
                    for (auto [x, text] : heads)
                        dotText (g, text, juce::Rectangle<float> (area.getX() + area.getWidth() * x, area.getY() + area.getHeight() * 0.18f, area.getWidth() * 0.15f,
                                                                  area.getHeight() * 0.11f), juce::Justification::centred);
                    g.drawRect (juce::Rectangle<float> (area.getX(), area.getY() + area.getHeight() * 0.29f, area.getWidth() * 0.83f, area.getHeight() * 0.45f), 1.5f); // MODE under it
                }
                break;
            }
            case Function::Group:
            {
                g.setColour (kPixel);
                g.setFont (lcdFont (type::kValue + 1.0f, true));
                dotText (g, "GRP", juce::Rectangle<float> (area.getX(), area.getY(), area.getWidth() * 0.08f, area.getHeight() * 0.16f), juce::Justification::centredLeft);
                paintGroups (g, juce::Rectangle<float> (area.getX(), area.getY() + area.getHeight() * 0.17f, area.getWidth() * 0.78f, area.getHeight() * 0.62f));
                g.fillRect (area.getX(), area.getY() + area.getHeight() * 0.81f, area.getWidth(), 1.5f);
                g.fillRect (area.getX() + area.getWidth() * 0.79f, area.getY(), 1.5f, area.getHeight() * 0.81f);
                break;
            }
            case Function::Pair:
                if (juce::isPositiveAndBelow (focus, (int) fields.size()))
                {
                    // "CH1-2 :MONO x 2", the setting inverted; another option chosen
                    // flashes until ENTER (p.58).
                    const auto& f = fields[(size_t) focus];
                    const auto value = f.pending >= 0 && f.textOf ? f.textOf (f.pending) : f.text();
                    auto line = juce::Rectangle<float> (area.getX() + area.getWidth() * 0.2f, area.getY() + area.getHeight() * 0.7f, area.getWidth() * 0.7f, area.getHeight() * 0.24f);
                    g.setColour (kPixel);
                    g.setFont (lcdFont (type::kValue + 4.0f, false));
                    const auto name = "CH" + juce::String (2 * f.index + 1) + "-" + juce::String (2 * f.index + 2) + "  :";
                    dotText (g, name, line.removeFromLeft (line.getWidth() * 0.4f), juce::Justification::centredRight);
                    auto v = line.withWidth (dotWidth (g.getCurrentFont(), value) + 14.0f);
                    if (! isFlashing (f) || flashOn())
                    {
                        g.fillRect (v);
                        g.setColour (kLcd);
                    }
                    dotText (g, value, v, juce::Justification::centred);
                }
                break;
            case Function::Phase:
            {
                paintLink ("PAN");
                g.setColour (kPixel);
                g.fillRect (area.getX(), area.getY() + area.getHeight() * 0.78f, area.getWidth(), 1.5f);
                g.setFont (lcdFont (type::kValue + 2.0f, false));
                auto legend = juce::Rectangle<float> (area.getX(), area.getY() + area.getHeight() * 0.79f, area.getWidth(), area.getHeight() * 0.21f);
                dotText (g, "N=Normal Phase", legend.removeFromTop (legend.getHeight() * 0.5f), juce::Justification::centred);
                dotText (g, "R=Reverse Phase", legend, juce::Justification::centred);
                break;
            }
            case Function::Cue:
            {
                if (selSend >= 0)
                {
                    paintCueSend (g);
                    break;
                }
                const int e = eqStrip;
                const bool input = e <= 16, stOut = e == 19;
                g.setColour (kPixel);
                g.setFont (lcdFont (type::kValue, true));
                // PHASE and PAN (BAL on ST OUT) as headings over their icons; an
                // input's PRE / POST over its sends.
                if (input)
                    dotText (g, "PHASE", juce::Rectangle<float> (area.getX() + area.getWidth() * 0.11f, area.getY(), area.getWidth() * 0.1f, 14.0f), juce::Justification::centred);
                dotText (g, stOut ? "BAL" : "PAN", juce::Rectangle<float> (area.getX() + area.getWidth() * 0.22f, area.getY(), area.getWidth() * 0.1f, 14.0f),
                            juce::Justification::centred);
                if (input)
                    for (int k = 0; k < 4; ++k)
                    {
                        g.setFont (lcdFont (type::kCaption, true)); // the 3 x 5: four PRE side by side
                        dotText (g, pm.text (kSendPre + k), juce::Rectangle<float> (area.getX() + area.getWidth() * (0.08f + 0.07f * (float) k), area.getY() + area.getHeight() * 0.3f,
                                                                                   area.getWidth() * 0.07f, area.getHeight() * 0.12f), juce::Justification::centred);
                        g.setFont (lcdFont (type::kValue, true));
                    }
                // COMPn:ON under CUE: when a processor is patched to the strip.
                const int patchOf = e < 16 ? (pm.get (kPairFlag + e / 2) == 1 ? e & ~1 : e) + 1 : stOut ? 19 : -1; // a pair's is its odd channel's
                int patched = -1;
                for (int k = 0; k < 3; ++k)
                    if (patchOf > 0 && pm.get (kCompPatch + k) == patchOf)
                        patched = k;
                if (patched >= 0)
                    dotText (g, "COMP" + juce::String (patched + 1) + ":" + pm.text (kCompOn + patched),
                                juce::Rectangle<float> (area.getX() + area.getWidth() * 0.36f, area.getY() + area.getHeight() * 0.15f, area.getWidth() * 0.4f, area.getHeight() * 0.14f),
                                juce::Justification::centredLeft);
                g.fillRect (area.getX(), area.getY() + area.getHeight() * 0.29f, area.getWidth() * 0.82f, 1.5f);
                g.fillRect (area.getX() + area.getWidth() * 0.345f, area.getY() + area.getHeight() * 0.3f, 1.5f, area.getHeight() * 0.7f);
                g.fillRect (area.getX() + area.getWidth() * 0.82f, area.getY(), 1.5f, area.getHeight());
                const auto curve = juce::Rectangle<float> (area.getX() + area.getWidth() * 0.36f, area.getY() + area.getHeight() * 0.32f, area.getWidth() * 0.44f, area.getHeight() * 0.5f);
                if (pm.get (kCueMode) == 0)
                {
                    // MIX: [SEL] puts channels in the CUE (p.50).
                    g.setColour (kPixel);
                    g.drawRect (curve.reduced (2.0f, 6.0f), 1.5f);
                    g.setFont (lcdFont (type::kValue + 2.0f, false));
                    auto lines = curve.reduced (6.0f, 10.0f);
                    const float lineH = lines.getHeight() / 3.0f;
                    for (auto* text : { "Select a", "channel", "to CUE" })
                        dotText (g, text, lines.removeFromTop (lineH), juce::Justification::centred);
                }
                else if (e < 20)
                    paintEqCurve (g, curve);
                // The meters at the right: the strip's (ST IN's and ST OUT's two), a
                // patched processor's GR beside them; the strip's name under them.
                auto& eng = ctx.engine;
                auto pick = [] (const MixerEngine::StripList& l, int k) -> Strip* { return juce::isPositiveAndBelow (k, (int) l.size()) ? l[(size_t) k].get() : nullptr; };
                // A pair's two channels (p.52: "Meters for selected pair").
                const bool pairCh = e < 16 && pm.get (kPairFlag + e / 2) == 1;
                Strip* st = e < 16 ? pick (eng.getChannels(), pairCh ? (e & ~1) : e) : e <= 18 ? pick (eng.getAux(), e - 16) : pick (eng.getMains(), 0);
                Strip* partner = pairCh ? pick (eng.getChannels(), e | 1) : nullptr;
                const int sides = e == 16 || stOut || pairCh ? 2 : 1;
                auto m = juce::Rectangle<float> (area.getX() + area.getWidth() * 0.84f, area.getY(), area.getWidth() * 0.16f, area.getHeight() * 0.8f);
                auto caption = m.removeFromBottom (16.0f);
                auto bars = m.withTrimmedLeft (m.getWidth() * 0.5f).reduced (2.0f, 4.0f);
                paintScale (m.withWidth (m.getWidth() * 0.48f).withTrimmedTop (4.0f).withTrimmedBottom (4.0f), bars);
                const int cols = sides + (patched >= 0 ? 1 : 0);
                g.setColour (kPixel);
                for (int c = 0; c < cols; ++c)
                {
                    auto col = bars.withWidth (bars.getWidth() / (float) cols).withX (bars.getX() + bars.getWidth() / (float) cols * (float) c).reduced (1.5f, 0.0f);
                    if (patched >= 0 && c == 0)
                    {
                        // GR, from the top (p.72).
                        const float gr = st != nullptr ? std::abs (st->meters.dynReductionDb.load()) : 0.0f;
                        g.fillRect (col.withHeight (col.getHeight() * juce::jlimit (0.0f, 1.0f, gr / 30.0f)));
                        continue;
                    }
                    const int ch = c - (patched >= 0 ? 1 : 0);
                    Strip* metered = pairCh && ch == 1 ? partner : st;
                    const float db = juce::Decibels::gainToDecibels (metered != nullptr ? ctx.meters.get (metered, input ? MeterPoint::Input : MeterPoint::Output, pairCh ? 0 : ch) : 0.0f,
                                                                     -100.0f);
                    g.fillRect (col.withTop (col.getBottom() - col.getHeight() * (float) meterBands (db) / 5.0f));
                }
                const juce::String name = pairCh ? juce::String ((e & ~1) + 1) + juce::String ((e | 1) + 1)
                                          : e < 16 ? juce::String (e + 1) : e == 16 ? juce::String ("STIN") : e <= 18 ? "RTN" + juce::String (e - 16) : juce::String ("L R");
                g.setFont (lcdFont (type::kLabel, true));
                dotText (g, (patched >= 0 ? "GR" + juce::String (patched + 1) + " " : juce::String()) + name, caption, juce::Justification::centredRight);
                break;
            }
            case Function::MemoryStore:
            case Function::MemoryRecall:
            case Function::TitleEdit:
            {
                // The "Press RECALL to recall." line (pp.63-65, 22), its three bars both sides.
                auto press = [&g] (juce::Rectangle<float> r, const juce::String& text)
                {
                    g.setColour (kPixel);
                    g.setFont (lcdFont (type::kValue + 2.0f, true));
                    const float w = dotWidth (g.getCurrentFont(), text) + 12.0f;
                    dotText (g, text, r.withSizeKeepingCentre (w, r.getHeight()), juce::Justification::centred);
                    for (const float x : { r.getCentreX() - w * 0.5f - 14.0f, r.getCentreX() + w * 0.5f + 2.0f })
                        for (int k = 0; k < 3; ++k)
                            g.fillRect (x, r.getCentreY() - 5.0f + 4.0f * (float) k, 12.0f, 1.5f);
                };
                const bool title = function == Function::TitleEdit;
                const auto top = area.withHeight (area.getHeight() * 0.18f);
                if (! title)
                {
                    const bool store = function == Function::MemoryStore;
                    press (top, store ? "Press \"STORE\" to store." : "Press \"RECALL\" to recall.");
                    // The list's rule at its right; PROTECT over it when the chosen memory's group is protected.
                    g.fillRect (area.getX() + area.getWidth() * 0.48f, area.getY() + area.getHeight() * 0.22f, 1.5f, area.getHeight() * 0.78f);
                    const int m = chosenMemory ? chosenMemory() : 0;
                    if (m > 0 && isProtected && isProtected (m <= 25 ? 0 : 1))
                    {
                        auto badge = juce::Rectangle<float> (area.getX() + area.getWidth() * 0.06f, area.getY() + area.getHeight() * 0.19f, area.getWidth() * 0.22f, 15.0f);
                        g.fillRect (badge);
                        g.setColour (kLcd);
                        g.setFont (lcdFont (type::kCaption, true));
                        dotText (g, "PROTECT", badge, juce::Justification::centred);
                    }
                    break;
                }
                press (top, "Press \"ENTER\" to store.");
                // The characters around the cursor's, scrolling in a box (its own inverted).
                const int at = juce::isPositiveAndBelow (focus, (int) fields.size()) && fields[(size_t) focus].label.isEmpty() ? fields[(size_t) focus].get() : -1;
                auto strip = juce::Rectangle<float> (area.getX() + area.getWidth() * 0.3f, area.getY() + area.getHeight() * 0.24f, area.getWidth() * 0.46f, area.getHeight() * 0.2f);
                g.setColour (kPixel);
                g.drawRect (strip, 1.5f);
                const int span = 15;
                const float cw = strip.getWidth() / (float) span;
                g.setFont (lcdFont (type::kValue + 2.0f, true));
                for (int k = 0; k < span; ++k)
                {
                    const int c = at < 0 ? k : at - span / 2 + k;
                    if (c < 0 || c >= kTitleChars.length())
                        continue;
                    auto cell = juce::Rectangle<float> (strip.getX() + cw * (float) k, strip.getY(), cw, strip.getHeight()).reduced (0.0f, 3.0f);
                    g.setColour (kPixel);
                    if (c == at)
                        g.fillRect (cell);
                    g.setColour (c == at ? kLcd : kPixel);
                    dotText (g, juce::String::charToString (kTitleChars[c]), cell, juce::Justification::centred);
                }
                // The number before the name: "31. " (a program), "01." (a memory).
                g.setColour (kPixel);
                const auto number = nameLibrary >= 0 ? juce::String (nameProgram + 1) + ". " : juce::String (titleMemory).paddedLeft ('0', 2) + ".";
                dotText (g, number, juce::Rectangle<float> (area.getX(), area.getY() + area.getHeight() * 0.5f, area.getWidth() * 0.3f - 2.0f, area.getHeight() * 0.2f),
                            juce::Justification::centredRight);
                if (nameLibrary == ProMix::Effects || nameLibrary == ProMix::Dynamics)
                {
                    // The program's type in brackets under its name (pp.36, 77): the
                    // dynamics' padded to fifteen as p.77 prints it, an effect's to thirteen.
                    const auto type = pm.programType (nameLibrary, nameTarget);
                    if (type.isNotEmpty())
                    {
                        const float w = 0.026f * area.getWidth();
                        g.setFont (lcdFont (type::kValue + 1.0f, true));
                        dotText (g, "(" + type.paddedRight (' ', nameLibrary == ProMix::Dynamics ? 15 : 13) + ")",
                                 juce::Rectangle<float> (area.getX() + area.getWidth() * 0.3f - w, area.getY() + area.getHeight() * 0.7f, area.getWidth() * 0.46f, area.getHeight() * 0.15f),
                                 juce::Justification::centredLeft);
                    }
                }
                break;
            }
            default:
                break;
        }
        for (size_t i = 0; ! exact && i < fields.size(); ++i)
            if (! boxOf (fields[i]).isEmpty())
                paintField (g, fields[i], (int) i == focus);
        // Down the right edge, at the legends: what the RTN / SEND strip is, a block with an
        // arrow cut out of it; a small cross at the other three (every photo).
        if (rtnSendShown)
        {
            const int shownRow = juce::jlimit (0, 3, rtnSendShown());
            const bool pairShown = shownRow == 2 && pm.get (kSend34Flag) == 1; // SEND3-4: SEND3 and SEND4 together
            g.setColour (kPixel);
            for (int k = 0; k < 4; ++k)
            {
                const int cy = 7 + 16 * k;
                if (k == shownRow || (pairShown && k == 3))
                {
                    dotRect (g, 235, cy - 7, 5, 15);
                    g.setColour (kLcd);
                    for (int d = -3; d <= 3; ++d)
                        dotRect (g, d == 0 ? 235 : 236, cy + d, 4 - std::abs (d), 1);
                    g.setColour (kPixel);
                }
                else
                {
                    dotRect (g, 236, cy, 3, 1); // under the block's middle column (the METER photo)
                    dotRect (g, 237, cy - 1, 1, 3);
                }
            }
        }
        // A box over the page, framed twice, its lines centred: "Are you sure?" over
        // its NO and YES; a message (the console's, pp.100-103) for a while.
        const auto box = [&g, &area] (const juce::String& text, float y, float h)
        {
            juce::StringArray lines;
            lines.addLines (text);
            g.setFont (lcdFont (type::kValue + 2.0f, false));
            float w = 0.0f;
            for (auto& l : lines)
                w = juce::jmax (w, dotWidth (g.getCurrentFont(), l));
            auto r = juce::Rectangle<float> (area.getX(), area.getY() + area.getHeight() * y, area.getWidth(), area.getHeight() * h)
                         .withSizeKeepingCentre (juce::jmin (area.getWidth(), w + 24.0f), area.getHeight() * h);
            g.setColour (kLcd);
            g.fillRect (r.expanded (2.0f));
            g.setColour (kPixel);
            g.drawRect (r, 2.0f);
            g.drawRect (r.reduced (4.0f), 1.0f);
            const float lineH = (r.getHeight() - 10.0f) / (float) juce::jmax (1, lines.size());
            auto text2 = r.reduced (6.0f, 5.0f);
            for (auto& l : lines)
                dotText (g, l, text2.removeFromTop (lineH), juce::Justification::centred);
        };
        if (confirmText.isNotEmpty())
        {
            box (confirmText, 0.22f, 0.3f);
            for (const auto& f : fields)
                paintField (g, f, &f == &fields[(size_t) juce::jlimit (0, (int) fields.size() - 1, focus)]);
        }
        if (const auto m = getMessage(); m.isNotEmpty())
            box (m, 0.2f, 0.18f + 0.16f * (float) juce::StringArray::fromLines (m).size());
    }

    void Display::mouseDown (const juce::MouseEvent& e)
    {
        dragY = (float) e.y;
        enterArmed = false;
        const juce::Point<float> at (e.position.x * kLayoutW / (float) juce::jmax (1, getWidth()), e.position.y * kLayoutH / (float) juce::jmax (1, getHeight()));
        for (size_t i = 0; i < fields.size(); ++i)
            if (boxOf (fields[i]).contains (at))
            {
                focus = (int) i;
                repaint();
                return;
            }
        if (function == Function::Meter || (function == Function::Pan && (page == 1 || pageLink().contains (at))))
            setPage (page == 0 ? 1 : 0);
        // SEND3-4's link to its pans (p.46).
        else if ((function == Function::Send3 || function == Function::Send4) && pm.get (kSend34Flag) == 1 && page == 0
                 && juce::Rectangle<float> (157.0f / dotsPerX, 16.0f / dotsPerY, 16.0f / dotsPerX, 20.0f / dotsPerY).contains (at))
            setPage (1);
    }

    void Display::mouseDrag (const juce::MouseEvent& e)
    {
        const float per = 12.0f;
        const int d = juce::roundToInt ((dragY - (float) e.y) / per);
        if (d != 0)
        {
            turn (d);
            dragY -= (float) d * per;
        }
    }

    void Display::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
    {
        turn (w.deltaY > 0 ? 1 : -1);
    }
} // namespace promix

//==============================================================================
ProMixSurface::ProMixSurface (UiContext& c)
    : ctx (c), theme (Theme::dark()), pm (c.engine.getProMix()), universalKey ("UNIVERSAL MIXER", theme.accent, theme), display (c, theme)
{
    using promix::Function;
    for (int i = 0; i < kNumFaders; ++i)
    {
        faders[(size_t) i] = std::make_unique<promix::Fader> (ctx, theme);
        faders[(size_t) i]->isLocal = [this] { return display.isLocalOff(); };
        if (i < 16)
        {
            faders[(size_t) i]->onLocal = [this, i] (int v) { display.localMoved (i, v); };
            faders[(size_t) i]->getLocal = [this, i] { return pm.localLevel (i); };
        }
        addAndMakeVisible (*faders[(size_t) i]);
        tapes[(size_t) i] = std::make_unique<ConsoleTape> (i + 1);
        tapes[(size_t) i]->setComponentID ("TAPE" + juce::String (i + 1));
        tapes[(size_t) i]->getText = [this, i] { auto* s = stripOf (i); return s != nullptr ? s->getOwnName() : juce::String(); };
        tapes[(size_t) i]->setText = [this, i] (const juce::String& t) { if (auto* s = stripOf (i)) s->setName (t); };
        addAndMakeVisible (*tapes[(size_t) i]);
        auto& sel = selKeys[(size_t) i];
        sel = std::make_unique<ToggleKey> ("SEL", kSelLed, theme);
        sel->labelAbove = true;
        sel->onClick = [this, i] { pressSel (i); };
        sel->isOn = [this, i]
        {
            if (display.getFunction() == Function::Group && i < 17)
            {
                // BAL ADJ: the group's [SEL] keys flash.
                const bool in = pm.get (kGroup + i) == pm.get (kGroupSelect) + 1;
                return in && (! pm.balAdj() || (juce::Time::getMillisecondCounter() / 300) % 2 == 0);
            }
            if (display.getFunction() == Function::Cue && pm.get (kCueMode) == 0)
                return pm.get (cueParam (i)) == 1; // MIX: the channels in the CUE (p.50)
            if (display.getSelSend() >= 0)
                return i == 17 && rtnSend == display.getSelSend();
            if (i < 16)
                return display.getEqStrip() == i;
            return i == 16 ? display.getEqStrip() == 16 : i == 18 ? display.getEqStrip() == 19 : rtnSend < 2 && display.getEqStrip() == 17 + rtnSend;
        };
        addAndMakeVisible (*sel);
        auto& on = onKeys[(size_t) i];
        on = std::make_unique<ToggleKey> ("ON", kOnLed, theme);
        on->labelAbove = true;
        on->onClick = [this, i] { pm.set (onParam (i), pm.get (onParam (i)) == 1 ? 0 : 1); };
        on->isOn = [this, i] { return pm.get (onParam (i)) == 1; };
        addAndMakeVisible (*on);
    }
    const std::pair<const char*, Function> keys[] = { { "METER", Function::Meter },     { "PAN / PHASE", Function::Pan },
                                                      { "COMP", Function::Comp },       { "CUE", Function::Cue },
                                                      { "SEND1", Function::Send1 },     { "SEND2", Function::Send2 },
                                                      { "SEND3", Function::Send3 },     { "SEND4", Function::Send4 },
                                                      { "EQ LOW", Function::EqLow },    { "EQ MID", Function::EqMid },
                                                      { "EQ HIGH", Function::EqHigh },  { "LIBRARY", Function::Library },
                                                      { "GROUP", Function::Group },     { "PAIR", Function::Pair },
                                                      { "UTILITY", Function::Utility }, { "MIDI", Function::Midi } };
    for (auto [name, f] : keys)
    {
        auto key = std::make_unique<ToggleKey> (name, kSelLed, theme);
        // The panel's groups: METER ... CUE orange, SEND1-4 blue, EQ and LIBRARY green, the rest cream.
        const int n = (int) functionKeys.size();
        // Blank keys without LEDs, their names printed over them (SEND 1, 2, 3, 4...).
        static const char* const printed[] = { "METER", "PAN/\xc3\xb8", "COMP", "CUE", "SEND 1", "2", "3", "4",
                                               "EQ LOW", "MID", "HIGH", "LIBRARY", "GROUP", "PAIR", "UTILITY", "MIDI" };
        key->labelAbove = true;
        key->showLed = false;
        key->belowText = juce::String::fromUTF8 (printed[n]);
        key->face = n < 4 ? kOrangeKey : n < 8 ? kBlueKey : n < 12 ? kGreenKey : juce::Colour();
        key->onClick = [this, fn = f] { pressFunction (fn); };
        key->isOn = [this, fn = f]
        {
            const auto now = display.getFunction();
            return now == fn || (fn == Function::Pan && now == Function::Phase);
        };
        addAndMakeVisible (*key);
        functionKeys.emplace_back (f, std::move (key));
    }
    auto utf8 = [] (const char* s) { return juce::String (juce::CharPointer_UTF8 (s)); };
    const std::pair<juce::String, std::function<void()>> panel[] = {
        { "STORE", [this] { pressStore(); } },
        { "RECALL", [this] { pressRecall(); } },
        { "INC +", [this] { setMemory (memory + 1); if (display.getFunction() >= promix::Function::MemoryStore) display.setPage (0); } },
        { "DEC -", [this] { setMemory (memory - 1); if (display.getFunction() >= promix::Function::MemoryStore) display.setPage (0); } },
        { utf8 ("\xe2\x97\x80"), [this] { display.cursor (-1); } },
        { utf8 ("\xe2\x96\xb2"), [this] { display.cursor (-1); } },
        { utf8 ("\xe2\x96\xbc"), [this] { display.cursor (1); } },
        { utf8 ("\xe2\x96\xb6"), [this] { display.cursor (1); } },
        { "ENTER", [this] { display.enter(); } },
    };
    for (auto& [name, action] : panel)
    {
        auto key = std::make_unique<ToggleKey> (name, kSelLed, theme);
        key->onClick = action;
        key->showLed = false;
        // SCENE MEMORY's keys: blank, named over them; ENTER an oval, the cursor keys triangles.
        const int n = (int) panelKeys.size();
        using Shape = ToggleKey::Shape;
        key->labelAbove = n < 4;
        if (n < 4) // SCENE MEMORY's names are printed on their light plates
            key->labelColour = juce::Colour (0xff75787b);
        key->shape = n == 4 ? Shape::Left : n == 5 ? Shape::Up : n == 6 ? Shape::Down : n == 7 ? Shape::Right : n == 8 ? Shape::Oval : Shape::Rect;
        if (n >= 4) // the cursor keys and ENTER are the panel's own grey (the photos)
            key->face = juce::Colour (0xff7d7e80);
        key->setTitle (name);
        addAndMakeVisible (*key);
        panelKeys.push_back (std::move (key));
    }
    // The PARAMETER wheel: an endless rotary; each detent a step.
    wheel = std::make_unique<universal::DataWheel> (6); // a step per 6 pixels: slower than the 02R's
    wheel->onValueChange = [this]
    {
        const double v = wheel->getValue();
        const int d = (int) (v - wheelLast);
        if (d != 0)
        {
            display.turn (d);
            wheelLast = v;
        }
        repaintDesign (wheel->getBounds());
    };
    wheel->setTitle ("PARAMETER");
    addAndMakeVisible (*wheel);

    display.memoryName = [this]
    {
        // The MEMORY area: the title of the scene last recalled (scene 00's InitData).
        const int current = ctx.show.getCurrentSceneIndex();
        auto scene = current >= 0 ? ctx.show.getScene (current) : std::nullopt;
        return current >= 0 && scene.has_value() ? scene->name : juce::String ("InitData");
    };
    display.memoryEdited = [this]
    {
        // EDIT: the Edit Buffer no longer what the last recall or store left.
        const int current = ctx.show.getCurrentSceneIndex();
        auto now = pm.getSceneBytes();
        if (current != recalledIndex)
        {
            recalledIndex = current;
            recalledBytes = std::move (now);
            return false;
        }
        return now != recalledBytes;
    };
    // STORE's and RECALL's lists, TITLE EDIT, MEMORY PROTECT.
    display.memoryTitle = [this] (int m) -> juce::String
    {
        if (m == 0)
            return "InitData";
        auto scene = m - 1 < ctx.show.getNumScenes() ? ctx.show.getScene (m - 1) : std::nullopt;
        return scene.has_value() ? scene->name : juce::String();
    };
    display.chosenMemory = [this] { return memory; };
    display.chooseMemory = [this] (int m) { setMemory (m); };
    display.storeChosen = [this]
    {
        // 00 is read-only; a protected memory refuses STORE (pp.62, 65); the console says so (p.102).
        if (memory < 1)
        {
            display.showMessage ("Scene memory 00\nis read only.");
            return;
        }
        if (isProtected (memory <= 25 ? 0 : 1))
        {
            display.showMessage (memory <= 25 ? "Scene memories 01-25\nare protected." : "Scene memories 26-50\nare protected.");
            return;
        }
        const int index = juce::jmin (memory - 1, ctx.show.getNumScenes());
        store();
        auto scene = ctx.show.getScene (index);
        display.editTitle (index + 1, scene.has_value() ? scene->name : juce::String());
    };
    display.recallChosen = [this] { recall(); };
    display.setMemoryTitle = [this] (int m, const juce::String& title)
    {
        if (juce::isPositiveAndBelow (m - 1, ctx.show.getNumScenes()))
            ctx.show.setSceneName (m - 1, title);
    };
    display.isProtected = [this] (int half) { return isProtected (half); };
    display.setProtected = [this] (int half, bool on)
    {
        pm.setProtected (half, on);
        ProMixMidi::saveBackup (pm, ctx.settings);
    };
    display.rtnSendShown = [this] { return rtnSend; };
    // The user programs and the Setup Memory (MIDI SETUP, the tables, MEMORY CONTROL
    // CHANGE OUT's choices, LOCAL's levels): the console's memory, kept in the app
    // settings, with MIDI running or not.
    ProMixMidi::loadMemory (pm, ctx.settings);
    memory = pm.shownMemory(); // the Backup Memory's
    display.libraryChanged = [this] { ctx.settings.setValue (libraryKey, pm.getLibraryText()); };
    display.initializeAll = [this]
    {
        // Initialization (p.92): the scene memories 01-50 (the show's first fifty
        // scenes) cleared, the user programs, the tables and the Edit Buffer as new;
        // the console then shows memory 01 holding the initial data.
        for (int i = juce::jmin (50, ctx.show.getNumScenes()) - 1; i >= 0; --i)
            ctx.show.removeScene (i);
        pm.initialize();
        ProMixMidi::saveMemory (pm, ctx.settings); // the user programs too
        setMemory (1);
        recalledIndex = -2;
        bindFaders();
    };
    addAndMakeVisible (display);

    universalKey.onClick = [&context = ctx]
    {
        // Switching rebuilds the window's skin: let the click return first.
        juce::MessageManager::callAsync ([&context]
        {
            if (context.setInterface)
                context.setInterface (InterfaceKind::Universal);
        });
    };
    universalKey.setTooltip ("The Universal Mixer");
    addAndMakeVisible (universalKey);
    // The panel's keys are the ProMix's: rubber with an LED.
    for (auto* child : getChildren())
        if (auto* k = dynamic_cast<ToggleKey*> (child); k != nullptr && k != &universalKey)
            k->look = &look();
    refreshAll();
    startTimerHz (30);
}

ProMixSurface::~ProMixSurface()
{
    stopTimer();
    pm.setCueView (-1, 0); // CUE no longer the panel's: the solos are left as they are
}

Strip* ProMixSurface::stripOf (int i) const
{
    auto pick = [] (const MixerEngine::StripList& l, int k) -> Strip* { return juce::isPositiveAndBelow (k, (int) l.size()) ? l[(size_t) k].get() : nullptr; };
    if (i < 16)
        return pick (ctx.engine.getChannels(), i);
    if (i == 16)
        return pick (ctx.engine.getAux(), 0);
    if (i == 17)
        return rtnSend < 2 ? pick (ctx.engine.getAux(), 1 + rtnSend) : pick (ctx.engine.getBuses(), rtnSend);
    return pick (ctx.engine.getMains(), 0);
}

int ProMixSurface::levelParam (int i) const
{
    using promix::Function;
    const auto f = display.getFunction();
    const int send = f == Function::Send1 ? 0 : f == Function::Send2 ? 1 : f == Function::Send3 ? 2 : f == Function::Send4 ? 3 : -1;
    if (send >= 0 && i <= 16)
    {
        // The faders are the inputs' sends (p.25); in SEND3-4 stereo SEND4's are SEND3's.
        const int bus = send == 3 && pm.get (kSend34Flag) == 1 ? 2 : send;
        return kSendLevel + 17 * bus + i;
    }
    if (i < 17)
        return i;
    if (i == 17)
        return 17 + rtnSend; // RTN1, RTN2, SEND3, SEND4 (17-20)
    return 21;
}

int ProMixSurface::onParam (int i) const
{
    return i < 16 ? kChOn + i : i == 16 ? 38 : i == 17 ? 39 + rtnSend : 43;
}

int ProMixSurface::cueParam (int i) const
{
    return kCue + (i < 17 ? i : i == 17 ? 17 + rtnSend : 21);
}

void ProMixSurface::bindFaders()
{
    for (int i = 0; i < kNumFaders; ++i)
        faders[(size_t) i]->setParam (levelParam (i));
}

void ProMixSurface::pressFunction (promix::Function f)
{
    using promix::Function;
    if (f == Function::Comp && display.getFunction() == Function::Comp)
    {
        // COMP pressed again: the next processor (p.72); its EDIT page by the cursor.
        display.setProcessor (display.getProcessor() + 1);
    }
    else
    {
        display.setFunction (f);
    }
    // SEND1-2 put RTN1-2 on the RTN / SEND fader, SEND3-4 their masters (p.33, p.45).
    if (f == Function::Send1 || f == Function::Send2 || f == Function::Send3 || f == Function::Send4)
        rtnSend = f == Function::Send1 ? 0 : f == Function::Send2 ? 1 : f == Function::Send3 || pm.get (kSend34Flag) == 1 ? 2 : 3;
    bindFaders();
}

void ProMixSurface::pressSel (int i)
{
    using promix::Function;
    const auto f = display.getFunction();
    if (display.isLocalOff())
    {
        // LOCAL OFF: CH1-16 [SEL] send program changes (p.86).
        if (i < 16)
            display.localSelected (i);
        return;
    }
    if (f == Function::Group && i < 17)
    {
        // A channel in or out of the group shown (p.56).
        const int g = pm.get (kGroupSelect) + 1, now = pm.get (kGroup + i);
        if (now != 0 && now != g)
            display.showMessage ("Duplicate Grouping!"); // in another group already (p.102)
        else
            pm.set (kGroup + i, now == g ? 0 : g);
        return;
    }
    if (f == Function::Cue && pm.get (kCueMode) == 0)
    {
        // MIX: [SEL] puts a strip in the CUE or takes it out (p.50).
        pm.set (cueParam (i), pm.get (cueParam (i)) == 1 ? 0 : 1);
        return;
    }
    if (i == 17)
    {
        // RTN / SEND SEL: RTN1, RTN2, SEND3, SEND4 in turn; SEND3-4 as one (p.14).
        rtnSend = (rtnSend + 1) % (pm.get (kSend34Flag) == 1 ? 3 : 4);
        bindFaders();
        if (rtnSend < 2)
            display.setEqStrip (17 + rtnSend);
        else
            display.setSelSend (rtnSend);
    }
    else
    {
        display.setEqStrip (i < 16 ? i : i == 16 ? 16 : 19);
    }
    if (auto* s = stripOf (i); s != nullptr && ctx.selectStrip)
        ctx.selectStrip (s);
}

bool ProMixSurface::isProtected (int half) const
{
    return pm.isProtected (half); // the Backup Memory's
}

void ProMixSurface::setMemory (int m)
{
    memory = juce::jlimit (0, 50, m);
    if (pm.shownMemory() != memory)
    {
        pm.setShownMemory (memory);
        ProMixMidi::saveBackup (pm, ctx.settings);
    }
    repaint();
}

void ProMixSurface::pressStore()
{
    if (display.getFunction() == promix::Function::MemoryStore)
        display.enter();
    else
        display.setFunction (promix::Function::MemoryStore);
}

void ProMixSurface::pressRecall()
{
    if (display.getFunction() == promix::Function::MemoryRecall)
        display.enter();
    else
        display.setFunction (promix::Function::MemoryRecall);
}

void ProMixSurface::store()
{
    // The show's scene `memory` (scene 00 is read-only: p.62); a new one appended
    // when the show has fewer.
    if (memory < 1)
        return;
    const int index = memory - 1;
    if (index < ctx.show.getNumScenes())
        ctx.show.storeScene (index);
    else
        ctx.show.addScene ("SCENE " + juce::String (memory).paddedLeft ('0', 2));
    recalledIndex = -2; // EDIT off
    display.refresh();
}

void ProMixSurface::recall()
{
    if (memory == 0)
        pm.recallInitial();
    else if (memory - 1 < ctx.show.getNumScenes())
        ctx.show.recallScene (memory - 1);
    recalledIndex = -2; // EDIT off
    display.refresh();
}

void ProMixSurface::refreshAll()
{
    bindFaders();
    selectionChanged();
    timerCallback(); // the keys lit as they are now, not a tick later
}

void ProMixSurface::selectionChanged()
{
    if (! ctx.getSelectedStrip)
        return;
    auto* s = ctx.getSelectedStrip();
    if (s == nullptr)
        return;
    const int n = s->getNumber() - 1;
    switch (s->getKind())
    {
        case StripKind::Channel: display.setEqStrip (juce::jlimit (0, 15, n)); break;
        case StripKind::Aux: display.setEqStrip (n == 0 ? 16 : juce::jlimit (17, 18, 16 + n)); break;
        case StripKind::Main: display.setEqStrip (19); break;
        case StripKind::Bus:
        case StripKind::Matrix: break;
    }
}

void ProMixSurface::timerCallback()
{
    for (int i = 0; i < kNumFaders; ++i)
    {
        faders[(size_t) i]->refresh();
        tapes[(size_t) i]->refresh();
        selKeys[(size_t) i]->refresh();
        onKeys[(size_t) i]->refresh();
    }
    for (auto& [f, key] : functionKeys)
        key->refresh();
    // A received Backup Memory dump shows its memory.
    if (const int shown = pm.shownMemory(); shown != memory)
    {
        memory = shown;
        repaint();
    }
    // SEND3-4 stereo: RTN / SEND's SEND4 is SEND3-4's (p.14).
    if (rtnSend == 3 && pm.get (kSend34Flag) == 1)
    {
        rtnSend = 2;
        bindFaders();
        if (display.getSelSend() == 3)
            display.setSelSend (2);
    }
    // CUE follows SEL CH and the function shown (pp.50, 56).
    {
        const auto fn = display.getFunction();
        const int view = fn == promix::Function::Cue ? 1 : fn == promix::Function::Group ? 2 : 0, strip = display.cueStrip();
        if (strip != cueShown || view != cueViewShown)
        {
            cueShown = strip;
            cueViewShown = view;
            pm.setCueView (strip, view);
        }
    }
    // The display repaints itself when it changes (the scene number too); the meter, when its LEDs do.
    display.refresh();
    if (const auto lit = meterLit(); lit != shownMeter)
    {
        shownMeter = lit;
        repaintDesign (meterArea());
    }
}

namespace
{
    // The stereo meter's LEDs, top down: CLIP, 15 ... 0 ... -40 (the panel's scale, in dBFS).
    constexpr float kMeterDbfs[] = { -0.1f, -5.0f, -8.0f, -11.0f, -14.0f, -17.0f, -20.0f, -26.0f, -32.0f, -38.0f, -44.0f, -60.0f };
}

std::array<int, 2> ProMixSurface::meterLit() const
{
    std::array<int, 2> lit {};
    auto* st = ctx.engine.getMains().empty() ? nullptr : ctx.engine.getMains()[0].get();
    for (int ch = 0; ch < 2; ++ch)
    {
        const float level = st != nullptr ? juce::Decibels::gainToDecibels (ctx.meters.get (st, MeterPoint::Output, ch), -100.0f) : -100.0f;
        for (const float db : kMeterDbfs)
            lit[(size_t) ch] += level >= db ? 1 : 0;
    }
    return lit;
}

juce::Rectangle<int> ProMixSurface::meterArea() const
{
    return meterRect;
}

juce::Rectangle<int> ProMixSurface::memoryArea() const
{
    // The scene number is on the LCD's MEMORY area.
    return display.getBounds();
}

void ProMixSurface::paint (juce::Graphics& g)
{
    g.fillAll (theme.background);
    g.addTransform (design);
    {
        auto body = designBounds().withTrimmedTop (kTopBar).toFloat();
        // The case's dark ends, then the panel.
        for (auto end : { body.removeFromLeft (14.0f), body.removeFromRight (14.0f) })
        {
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff3a3c40), end.getX(), end.getY(), juce::Colour (0xff25272a), end.getRight(),
                                                     end.getY(), false));
            g.fillRect (end);
        }
        // The owner's console: a flat warm grey, no brushing, sampled from the straight-on photo
        // (daylight: the top of the photo reads brighter than the bottom).
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xffa09f9d), body.getX(), body.getY(), juce::Colour (0xff83827f), body.getX(), body.getBottom(), false));
        g.fillRect (body);
        // Above each fader, a band of fine pale lines printed on the panel.
        g.setColour (juce::Colour (0xffa9adb2).withAlpha (0.8f));
        for (const auto& band : grilles)
            for (int y = band.getY(); y < band.getBottom(); y += 4)
                g.fillRect (juce::Rectangle<float> ((float) band.getX(), (float) y, (float) band.getWidth(), 1.2f));

        // SCENE MEMORY's four keys, each on a light plate.
        for (size_t k = 0; k < 4 && k < panelKeys.size(); ++k)
        {
            const auto plate = panelKeys[k]->getBounds().toFloat().expanded (9.0f, 2.0f);
            g.setColour (juce::Colour (0xffb9bbb7));
            g.fillRoundedRectangle (plate, 2.5f);
            g.setColour (juce::Colours::black.withAlpha (0.3f));
            g.drawRoundedRectangle (plate, 2.5f, 1.0f);
        }

        // The raised plate the LCD's window, the meter and the wheel sit in,
        // its lower right corner cut away.
        {
            const auto window = lcdWindow.toFloat();
            const auto w = wheel->getBounds().toFloat();
            const float x0 = window.getX() - 6.0f, y0 = window.getY() - 12.0f, x1 = w.getRight() + 8.0f, y1 = window.getBottom() + 12.0f;
            juce::Path plate;
            plate.startNewSubPath (x0, y0);
            plate.lineTo (x1, y0);
            plate.lineTo (x1, w.getBottom() - 22.0f);
            plate.lineTo (w.getX() + 18.0f, y1);
            plate.lineTo (x0, y1);
            plate.closeSubPath();
            plate = plate.createPathWithRoundedCorners (10.0f);
            g.setColour (juce::Colours::black.withAlpha (0.35f));
            g.fillPath (plate, juce::AffineTransform::translation (0.0f, 2.0f));
            g.setColour (juce::Colour (0xff918f8d)); // a little darker than the panel (the photo)
            g.fillPath (plate);
            g.setColour (juce::Colours::white.withAlpha (0.12f));
            g.strokePath (plate, juce::PathStrokeType (1.0f));
            // The LCD's window: black, the legends printed in it, in a dark ring.
            g.setColour (juce::Colour (0xff2d2e30));
            g.fillRoundedRectangle (window.expanded (5.0f), 4.0f);
            g.setColour (juce::Colour (0xff17181a));
            g.fillRoundedRectangle (window, 3.0f);
            g.setColour (juce::Colours::black);
            g.drawRoundedRectangle (window, 3.0f, 2.0f);
            // The backlight shows past the dots: 2 dots left, 7 right, about 3 above and below (the photos).
            g.setColour (kDotBack);
            g.fillRect (lcdLit);
        }
        // The PARAMETER wheel, panel grey: a deep knurled rim, a broad dished top and a
        // large finger dimple (the photos).
        {
            const auto w = wheel->getBounds().toFloat();
            const auto c = w.getCentre();
            const float R = w.getWidth() * 0.5f;
            g.setColour (juce::Colour (0xff232425));
            g.fillEllipse (w);
            g.setColour (juce::Colour (0xff4f5052));
            g.fillEllipse (w.reduced (R * 0.03f));
            g.setColour (juce::Colour (0xff8a8b8e));
            for (int k = 0; k < 72; ++k)
            {
                const float a = juce::MathConstants<float>::twoPi * (float) k / 72.0f;
                const juce::Point<float> dir (std::cos (a), std::sin (a));
                g.drawLine (juce::Line<float> (c + dir * (R * 0.8f), c + dir * (R * 0.95f)), 2.4f);
            }
            auto top = w.reduced (R * 0.2f);
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff8f9093), c.x, top.getY(), juce::Colour (0xff6f7073), c.x, top.getBottom(), false));
            g.fillEllipse (top);
            g.setColour (juce::Colours::black.withAlpha (0.35f));
            g.drawEllipse (top, 1.2f);
            const float a = juce::MathConstants<float>::pi * 0.25f + juce::MathConstants<float>::twoPi * (float) std::fmod (wheel->getValue() / 48.0 + 1.0e6, 1.0);
            const auto dimple = juce::Rectangle<float> (R * 0.54f, R * 0.54f).withCentre (c + juce::Point<float> (std::cos (a), std::sin (a)) * (R * 0.42f));
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff4e4f52), c.x, dimple.getY(), juce::Colour (0xff7d7e81), c.x, dimple.getBottom(), false));
            g.fillEllipse (dimple);
            g.setColour (juce::Colours::black.withAlpha (0.35f));
            g.drawEllipse (dimple, 1.2f);
        }
    }
    auto top = designBounds().removeFromTop (kTopBar);
    g.setColour (theme.panel);
    g.fillRect (top);
    g.setColour (theme.text);
    g.setFont (type::font (type::kTitle, true));
    g.drawText ("ProMix 01", top.reduced (sizes::kGapLarge, 0), juce::Justification::centredLeft);
    g.setColour (theme.textDim);
    g.setFont (type::font (type::kCaption));
    g.drawText ("Not affiliated with or endorsed by any console maker; product names are their owners' trademarks.",
                top.reduced (sizes::kGapLarge, 0).withTrimmedLeft (150).withTrimmedRight (200 + windowControls.getWidth()), juce::Justification::centredLeft);

    // SCENE MEMORY over its keys; the PARAMETER wheel's and ENTER's names.
    if (panelKeys.size() > 3)
    {
        const auto scene = panelKeys[0]->getBounds().getUnion (panelKeys[3]->getBounds()).toFloat();
        hw::silk (g, juce::Rectangle<float> (scene.getX(), scene.getY() - 18.0f, scene.getWidth(), 14.0f), "SCENE MEMORY", look(), 10.5f);
        const auto w = wheel->getBounds().toFloat();
        hw::silk (g, w.withY (w.getY() - 30.0f).withHeight (14.0f), "PARAMETER", look(), 11.0f);
        const auto enter = panelKeys[8]->getBounds().toFloat();
        hw::silk (g, enter.withY (enter.getY() - 16.0f).withHeight (14.0f), "ENTER", look(), 11.0f);
    }

    // The legends beside the LCD: FUNCTION, MEMORY, SEL CH; RTN 1 ... SEND 4.
    {
        const auto lcd = display.getBounds().toFloat();
        const char* left[] = { "FUNCTION", "MEMORY", "SEL CH" };
        for (int k = 0; k < 3; ++k)
            hw::silk (g, juce::Rectangle<float> ((float) lcdLit.getX() - 82.0f, lcd.getY() + lcd.getHeight() * promix::Display::kLeftRows[k] - 8.0f, 78.0f, 16.0f), left[k],
                      look(), 12.0f, juce::Justification::centredRight);
        const char* right[] = { "RTN   1", "RTN   2", "SEND 3", "SEND 4" };
        for (int k = 0; k < 4; ++k)
            hw::silk (g, juce::Rectangle<float> ((float) lcdLit.getRight() + 5.0f, lcd.getY() + lcd.getHeight() * promix::Display::kRightRows[k] - 8.0f, 70.0f, 16.0f), right[k],
                      look(), 12.0f, juce::Justification::centredLeft);
    }

    // The analog row along the top, drawn as on the panel (they aren't Sidecar's
    // controls): per channel its 20dB PAD switch, its GAIN knob in its ring of
    // ticks from -16 to -60, the number; CUE/2TR IN, MONITOR OUT and PHONES.
    if (! analogArea.isEmpty())
    {
        const auto row = analogArea.toFloat();
        const auto ticked = [&g] (juce::Point<float> c, float radius, int ticks)
        {
            g.setColour (look().silkDim.withAlpha (0.8f));
            for (int k = 0; k < ticks; ++k)
            {
                const float a = juce::MathConstants<float>::pi * (1.25f - 1.5f * (float) k / (float) (ticks - 1));
                const juce::Point<float> dir (std::cos (a), -std::sin (a));
                g.drawLine (juce::Line<float> (c + dir * (radius + 2.0f), c + dir * (radius + 6.0f)), 1.0f);
            }
        };
        // The PAD switches: wide grey keys, their shadow at the bottom (the photos).
        const auto pad = [&g] (juce::Rectangle<float> r)
        {
            g.setColour (juce::Colours::black.withAlpha (0.55f));
            g.fillRoundedRectangle (r.translated (1.5f, 2.5f), 1.5f);
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xffa19f97), r.getX(), r.getY(), juce::Colour (0xff77766f), r.getX(), r.getBottom(), false));
            g.fillRoundedRectangle (r, 1.5f);
            g.setColour (juce::Colours::black.withAlpha (0.35f));
            g.drawRoundedRectangle (r, 1.5f, 1.0f);
        };
        // A fluted knob, a stripe from its middle to its edge at `t` (MONITOR OUT's, PHONES').
        const auto fluted = [&g] (juce::Point<float> c, float r, juce::Colour cap, juce::Colour stripe, float t)
        {
            g.setColour (juce::Colour (0xff121314));
            g.fillEllipse (juce::Rectangle<float> (2.0f * r + 3.0f, 2.0f * r + 3.0f).withCentre (c));
            g.setGradientFill (juce::ColourGradient (cap.brighter (0.25f), c.x - r, c.y - r, cap.darker (0.35f), c.x + r, c.y + r, false));
            g.fillEllipse (juce::Rectangle<float> (2.0f * r, 2.0f * r).withCentre (c));
            g.setColour (cap.darker (0.7f).withAlpha (0.7f));
            for (int k = 0; k < 12; ++k)
            {
                const float a = juce::MathConstants<float>::twoPi * (float) k / 12.0f;
                const juce::Point<float> dir (std::cos (a), std::sin (a));
                g.drawLine (juce::Line<float> (c + dir * (r * 0.62f), c + dir * (r * 0.98f)), 1.3f);
            }
            const float a = juce::MathConstants<float>::pi * (1.25f - 1.5f * t);
            const juce::Point<float> dir (std::cos (a), -std::sin (a));
            g.setColour (stripe);
            g.drawLine (juce::Line<float> (c + dir * (r * 0.2f), c + dir * (r * 0.98f)), 2.2f);
        };
        for (int i = 0; i < 16; ++i)
        {
            const float cx = (float) faders[(size_t) i]->getBounds().getCentreX();
            const auto sw = juce::Rectangle<float> (38.0f, 15.0f).withCentre ({ cx, row.getY() + 11.0f });
            pad (sw);
            if (i == 0)
                hw::silk (g, sw.withX (sw.getX() - 34.0f).withWidth (30.0f), "PAD", look(), 10.0f, juce::Justification::centredRight);
            hw::silk (g, juce::Rectangle<float> (40.0f, 10.0f).withCentre ({ cx, row.getY() + 25.0f }), "20dB", look(), 8.0f);
            const juce::Point<float> c (cx, row.getY() + 45.0f);
            ticked (c, 10.0f, 11);
            hw::knob (g, juce::Rectangle<float> (20.0f, 20.0f).withCentre (c), 0.5f, look());
            hw::silk (g, juce::Rectangle<float> (20.0f, 9.0f).withCentre ({ cx - 9.0f, row.getY() + 63.0f }), "-16", look(), 7.5f, juce::Justification::centred, true);
            hw::silk (g, juce::Rectangle<float> (20.0f, 9.0f).withCentre ({ cx + 9.0f, row.getY() + 63.0f }), "-60", look(), 7.5f, juce::Justification::centred, true);
            hw::silk (g, juce::Rectangle<float> (40.0f, 11.0f).withCentre ({ cx, row.getY() + 74.0f }), "GAIN", look(), 9.0f);
            hw::silk (g, juce::Rectangle<float> (40.0f, 12.0f).withCentre ({ cx, row.getY() + 88.0f }), juce::String (i + 1), look(), 10.5f);
            g.setColour (look().silk.withAlpha (0.65f));
            g.drawVerticalLine ((int) (cx + (float) faders[0]->getWidth() * 0.5f), row.getY() + 2.0f, row.getBottom() - 4.0f);
        }
        // MONITOR OUT and PHONES over ST IN .. ST OUT, CUE/2TR IN's key centred above them.
        const float lx = (float) faders[16]->getBounds().getCentreX() + 16.0f, rx = lx + 120.0f;
        const float midX = (lx + rx) * 0.5f;
        const auto cue = juce::Rectangle<float> (38.0f, 15.0f).withCentre ({ midX, row.getY() + 11.0f });
        pad (cue);
        {
            // "CUE/" and "2TR IN", each with the switch position that picks it drawn
            // before it: up for CUE, down for 2TR IN (the photo).
            const float y = row.getY() + 30.0f;
            hw::silk (g, juce::Rectangle<float> (40.0f, 10.0f).withCentre ({ midX - 26.0f, row.getY() + 26.0f }), "CUE/", look(), 8.0f, juce::Justification::centredRight);
            hw::silk (g, juce::Rectangle<float> (46.0f, 10.0f).withCentre ({ midX + 34.0f, row.getY() + 26.0f }), "2TR IN", look(), 8.0f, juce::Justification::centredLeft);
            g.setColour (look().silk);
            g.fillRect (juce::Rectangle<float> (midX - 40.0f, y - 8.0f, 6.0f, 8.0f));
            g.fillRect (juce::Rectangle<float> (midX - 42.0f, y, 10.0f, 1.2f));
            g.fillRect (juce::Rectangle<float> (midX + 1.0f, y - 2.5f, 8.0f, 2.5f));
            g.fillRect (juce::Rectangle<float> (midX - 1.0f, y, 12.0f, 1.2f));
        }
        const char* outs[] = { "MONITOR\nOUT", "PHONES" };
        for (int k = 0; k < 2; ++k)
        {
            const juce::Point<float> c (k == 0 ? lx : rx, row.getY() + 45.0f);
            ticked (c, 13.0f, 11);
            fluted (c, 13.0f, k == 0 ? juce::Colour (0xff2c2d2f) : juce::Colour (0xffd8c79a), k == 0 ? juce::Colour (0xffd8cfb0) : juce::Colour (0xff6b655a), 0.6f);
            hw::silk (g, juce::Rectangle<float> (12.0f, 9.0f).withCentre (c + juce::Point<float> (-12.0f, 18.0f)), "0", look(), 7.5f, juce::Justification::centred, true);
            hw::silk (g, juce::Rectangle<float> (14.0f, 9.0f).withCentre (c + juce::Point<float> (13.0f, 18.0f)), "10", look(), 7.5f, juce::Justification::centred, true);
            hw::silk (g, juce::Rectangle<float> (40.0f, 9.0f).withCentre (c + juce::Point<float> (0.0f, 26.0f)), "LEVEL", look(), 7.5f);
            g.setColour (look().silk);
            g.setFont (type::font (9.5f, true));
            g.drawFittedText (outs[k], juce::Rectangle<float> (80.0f, 22.0f).withCentre (c + juce::Point<float> (0.0f, 41.0f)).toNearestInt(),
                              juce::Justification::centredTop, 2);
        }
    }

    // The LCD's contrast knob, its half-moon mark beside it.
    if (! contrastKnob.isEmpty())
    {
        const auto k = contrastKnob.toFloat();
        // A small black knob in a dished recess (the photos).
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff55565a), k.getX(), k.getY(), juce::Colour (0xff8e8f92), k.getX(), k.getBottom(), false));
        g.fillEllipse (k);
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.drawEllipse (k.reduced (0.5f), 1.0f);
        const auto capRect = k.reduced (k.getWidth() * 0.3f).translated (0.0f, -1.5f);
        g.setColour (juce::Colour (0xff111213));
        g.fillEllipse (capRect);
        g.setColour (juce::Colour (0xffe8e8e8));
        g.drawLine (capRect.getCentreX(), capRect.getY() + 1.0f, capRect.getCentreX(), capRect.getCentreY() - 1.0f, 1.4f);
        g.setColour (look().silkDim.withAlpha (0.6f));
        auto mark = juce::Rectangle<float> (9.0f, 9.0f).withCentre ({ k.getRight() + 10.0f, k.getY() + 8.0f });
        g.drawEllipse (mark, 1.0f);
        juce::Path half;
        half.addPieSegment (mark, 0.0f, juce::MathConstants<float>::pi, 0.0f);
        g.fillPath (half);
    }

    // The stereo output's LED meter (pp.2, 4): two columns of 12 round LEDs,
    // CLIP, 15 ... 0 ... -40 printed between them, L and R under them.
    auto m = meterArea().toFloat();
    {
        auto lr = m.removeFromBottom (18.0f);
        const float lx = m.getX() + 7.0f, rx = m.getRight() - 7.0f;
        hw::silk (g, juce::Rectangle<float> (16.0f, 12.0f).withCentre ({ lx, lr.getY() + 11.0f }), "L", look(), 10.0f);
        hw::silk (g, juce::Rectangle<float> (16.0f, 12.0f).withCentre ({ rx, lr.getY() + 11.0f }), "R", look(), 10.0f);
    }
    const char* labels[] = { "CLIP", "15", "12", "9", "6", "3", "0", "-6", "-12", "-18", "-24", "-40" };
    const float segH = m.getHeight() / 12.0f;
    for (int ch = 0; ch < 2; ++ch)
    {
        // Each column in its rounded window.
        const float x = ch == 0 ? m.getX() + 7.0f : m.getRight() - 7.0f;
        // Each in a grey groove in the plate, not a black slot.
        const auto groove = juce::Rectangle<float> (13.0f, m.getHeight() + 4.0f).withCentre ({ x, m.getCentreY() });
        g.setColour (juce::Colour (0xff4a4b4e));
        g.fillRoundedRectangle (groove, 6.5f);
        g.setColour (juce::Colours::black.withAlpha (0.4f));
        g.drawRoundedRectangle (groove, 6.5f, 1.0f);
    }
    for (int s = 0; s < 12; ++s)
    {
        auto row = juce::Rectangle<float> (m.getX(), m.getY() + segH * (float) s, m.getWidth(), segH);
        hw::silk (g, row.reduced (14.0f, 0.0f), labels[s], look(), 8.5f, juce::Justification::centred, true);
        for (int ch = 0; ch < 2; ++ch)
        {
            const float x = ch == 0 ? m.getX() + 7.0f : m.getRight() - 7.0f;
            const auto led = juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ x, row.getCentreY() });
            // CLIP red, 15 ... 3 orange, 0 ... -40 green; dark domes when unlit (the photos).
            const auto colour = s == 0 ? juce::Colour (0xffff4040) : s < 6 ? juce::Colour (0xffe89030) : juce::Colour (0xff30c060);
            g.setColour (s >= 12 - shownMeter[(size_t) ch] ? colour : colour.withBrightness (colour.getBrightness() * 0.45f)); // as the timer read them
            g.fillEllipse (led);
        }
    }

    // The strips' names over the SEL keys, as the panel prints them.
    for (int i = 0; i < kNumFaders; ++i)
    {
        const auto s = selKeys[(size_t) i]->getBounds().toFloat();
        const juce::String name = i < 16 ? juce::String (i + 1) : i == 16 ? juce::String ("ST IN") : i == 17 ? juce::String ("RTN/\nSEND") : juce::String ("ST OUT");
        g.setColour (look().silk);
        // The panel's channel numbers are wide and heavy.
        g.setFont (i < 16 ? type::font (17.0f, true).withHorizontalScale (1.3f) : type::font (12.0f));
        g.drawFittedText (name, s.withY (s.getY() - 30.0f).withHeight (28.0f).toNearestInt(), juce::Justification::centredBottom, 2);
    }

    // The faders' names under them; dividers between the strips.
    for (int i = 0; i < kNumFaders; ++i)
    {
        const auto f = faders[(size_t) i]->getBounds();
        const juce::String name = i < 16 ? juce::String (i + 1) : i == 16 ? juce::String ("ST IN") : i == 17 ? juce::String ("RTN/\nSEND") : juce::String ("ST OUT");
        g.setColour (look().silk);
        g.setFont (type::font (i < 16 ? 14.0f : 12.0f));
        g.drawFittedText (name, f.withY (f.getBottom()).withHeight (24), juce::Justification::centredTop, 2);
        if (i > 0)
        {
            // The divider stops short of the vent's band, then carries on.
            g.setColour (look().silk.withAlpha (0.65f));
            const auto& band = grilles[(size_t) i];
            g.drawVerticalLine (f.getX(), (float) selKeys[(size_t) i]->getY() - 26.0f, (float) band.getY() - 3.0f);
            g.drawVerticalLine (f.getX(), (float) band.getBottom() + 3.0f, (float) f.getBottom() + 20.0f);
        }
    }
}

std::vector<Skin::Part> ProMixSurface::surfaceParts() const
{
    if (maximiser.isOn())
        return {};
    // The LCD, the panel above the strips in two halves, and the strips in three:
    // CH1-8, CH9-16, and ST IN, RTN / SEND and ST OUT.
    std::vector<Part> parts;
    addPart (parts, "SCREEN", { &display });
    const int top = analogArea.getY(), split = selKeys[0]->getY() - 6, bottom = kDesignHeight - split;
    addPart (parts, "LEFT PANEL", { 0, top, kDesignWidth / 2, split - top }, design);
    addPart (parts, "RIGHT PANEL", { kDesignWidth / 2, top, kDesignWidth / 2, split - top }, design);
    const auto between = [this] (int i) { return (faders[(size_t) i - 1]->getRight() + faders[(size_t) i]->getX()) / 2 - 1; };
    addPart (parts, "CH 1-8", { 0, split, between (8), bottom }, design);
    addPart (parts, "CH 9-16", { between (8), split, between (16) - between (8), bottom }, design);
    addPart (parts, "ST IN + OUT", { between (16), split, kDesignWidth - between (16), bottom }, design);
    return parts;
}

void ProMixSurface::resized()
{
    // Laid out at the design size, then scaled to the window.
    {
        const float s = juce::jmin ((float) getWidth() / (float) kDesignWidth, (float) getHeight() / (float) kDesignHeight);
        design = s > 0.0f ? juce::AffineTransform::scale (s).translated (((float) getWidth() - (float) kDesignWidth * s) * 0.5f,
                                                                         ((float) getHeight() - (float) kDesignHeight * s) * 0.5f)
                          : juce::AffineTransform();
        for (auto* c : getChildren())
            c->setTransform (design);
    }
    auto area = designBounds();
    auto top = area.removeFromTop (kTopBar);
    placeWindowControls (top, theme.text);
    universalKey.setBounds (top.removeFromRight (190).reduced (sizes::kGap, 7));

    // The panel as the console has it (User's Guide pp.2-4): the analog row
    // along the top; then the function keys in their block left of the LCD
    // (SCENE MEMORY's STORE, INC, RECALL, DEC with UTILITY, MIDI, GROUP, PAIR;
    // the orange, blue and green rows), the LCD with its legends, its contrast
    // knob over the stereo meter, ENTER, the cursor keys and the PARAMETER wheel
    // at the right; the strips below, the vent over their faders.
    area.removeFromLeft (14);
    area.removeFromRight (14); // the rack ears
    analogArea = area.removeFromTop (100);
    auto upper = area.removeFromTop (292).reduced (28, 8);
    auto block = upper.removeFromLeft (420);
    block.removeFromTop (12);
    const int kw = block.getWidth() / 4, kh = juce::jmin (kKey + 18, block.getHeight() / 5);
    auto cell = [&] (int row, int col) { return juce::Rectangle<int> (block.getX() + col * kw, block.getY() + row * kh, kw, kh).reduced (14, 3); };
    // Rows 1-2: STORE, INC, UTILITY, MIDI / RECALL, DEC, GROUP, PAIR.
    panelKeys[0]->setBounds (cell (0, 0));
    panelKeys[2]->setBounds (cell (0, 1));
    panelKeys[1]->setBounds (cell (1, 0));
    panelKeys[3]->setBounds (cell (1, 1));
    functionKeys[14].second->setBounds (cell (0, 2)); // UTILITY
    functionKeys[15].second->setBounds (cell (0, 3)); // MIDI
    functionKeys[12].second->setBounds (cell (1, 2)); // GROUP
    functionKeys[13].second->setBounds (cell (1, 3)); // PAIR
    for (int k = 0; k < 12; ++k) // METER ... CUE; SEND 1-4; EQ LOW ... LIBRARY
        functionKeys[(size_t) k].second->setBounds (cell (2 + k / 4, k % 4));
    auto right = upper.removeFromRight (300);
    auto meterColumn = upper.removeFromRight (64);
    contrastKnob = meterColumn.removeFromTop (54).withSizeKeepingCentre (38, 38).translated (-6, 0);
    meterRect = meterColumn.reduced (8, 4);
    lcdWindow = upper.withTrimmedLeft (4);
    // 240 x 64 dots at 3 pixels a dot (whole dots), with the backlight's margin (249 x 70 dots), centred in the black window.
    lcdLit = lcdWindow.withSizeKeepingCentre (747, 210);
    display.setBounds (lcdLit.getX() + 6, lcdLit.getY() + 8, 720, 192);
    // ENTER, an oval, beside the PARAMETER wheel; the cursor keys in a diamond under it.
    wheel->setBounds (right.removeFromRight (170).withSizeKeepingCentre (156, 156).withY (right.getY() + 36));
    right.removeFromRight (8);
    panelKeys[8]->setBounds (right.getX() + 26, right.getY() + 30, 80, 38); // ENTER
    const int cx = right.getX() + 8, cy = right.getY() + 104;
    panelKeys[5]->setBounds (cx + 42, cy, 44, 38);                // up
    panelKeys[4]->setBounds (cx, cy + 40, 40, 44);                // left
    panelKeys[7]->setBounds (cx + 88, cy + 40, 40, 44);           // right
    panelKeys[6]->setBounds (cx + 42, cy + 86, 44, 38);           // down

    // The faders: 19 strips, the name and SEL and ON above each, the vent, the
    // fader, its name below.
    auto lower = area.reduced (sizes::kGapLarge, sizes::kGap);
    const int w = juce::jmin (kStripWidth, lower.getWidth() / kNumFaders);
    int x = lower.getX() + (lower.getWidth() - w * kNumFaders) / 2; // nineteen equal strips (the panel photos)
    for (int i = 0; i < kNumFaders; ++i)
    {
        auto col = juce::Rectangle<int> (x, lower.getY() + 26, w, lower.getHeight() - 50); // the name above
        selKeys[(size_t) i]->setBounds (col.removeFromTop (kKey + 13).reduced (13, 0));
        col.removeFromTop (3);
        onKeys[(size_t) i]->setBounds (col.removeFromTop (kKey + 13).reduced (13, 0));
        col.removeFromTop (8);
        grilles[(size_t) i] = col.removeFromTop (50).reduced (4, 0);
        col.removeFromTop (4);
        const auto tapeRow = col.removeFromBottom (28); // Sidecar's tape, under the printed number
        faders[(size_t) i]->setBounds (col);
        tapes[(size_t) i]->setBounds (tapeRow.withTrimmedTop (24).withHeight (26).reduced (2, 0).translated (0, 0));
        x += w;
    }
    maximiser.layout();
}

} // namespace livedaw::ui
