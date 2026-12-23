#pragma once

// Rewords a few handheld-specific control messages in memory when the game
// unpacks its message archives; the game data on disk stays untouched. Every
// replacement is the exact same UTF-16 code-unit length as the text it
// replaces, so no message moves and no MSBT offset table changes.

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string_view>

namespace StarboardTitle {

struct AlbwTextReplacement {
    std::u16string_view Find;
    std::u16string_view Replace;
};

// Dynamic flag synced from Starboard's live Button Mapping: true when 3DS L/R
// (Boots/Shield) are bound to Switch ZL/ZR and map zoom is on L/R (the default
// ALBW Switch layout), false when the player binds Boots/Shield back to L/R.
inline std::atomic<bool>& AlbwTriggersAsShouldersTextFlag() noexcept {
    static std::atomic<bool> flag{true};
    return flag;
}

inline constexpr std::array<AlbwTextReplacement, 41U> kAlbwCommonTextReplacements{{
    // English: Getting the lamp.
    {u"Equip it\non the Touch Screen.", u"Equip it\nfrom the Items menu."},
    // English: The Maiamai Map icon on the map page.
    {u"Go on\u2014tap the ", u"Go on\u2014try the "},
    {u"icon on\nyour Touch Screen!", u"icon on\nthe Map menu page!"},
    // English: Entering a file name.
    {u"Type on the Touch Screen.", u"Type with the keys shown."},
    // English: Pause menu button prompt.
    {u"opened by pressing\nSTART.", u"opened with the +\nbutton."},
    // English: Octoball Derby stance control.
    {u"Move the Circle Pad up", u"Move the Left Stick up"},
    // English: Ravio's Quick Equip tutorial lines.
    {u"Press your equipped items to use", u"Press + to open your menu or use"},
    {u"using the Items button.", u"using the + Items menu."},
    {u"taking a\nlook at the lower screen?", u"pressing +\nto open the Items menu?"},
    // German
    {u"Verwende den Touchscreen.", u"Gib mit der Tastatur ein."},
    {u"R\u00FCste sie auf dem unteren\nBildschirm aus.", u"R\u00FCste sie einfach im\nItem-Men\u00FC mit + aus."},
    {u"Verwende das Schiebepad", u"Bewege den linken Stick"},
    {u"ihr Touchscreen-Emblem!", u"im Men\u00FC (-) ihr Emblem!"},
    // French
    {u"pause avec START", u"pause avec [ + ]"},
    {u"depuis l'\u00E9cran tactile.", u"via le menu Objets (+)."},
    {u"Regarde l'\u00E9cran tactile, tu veux ?", u"Ouvre le menu Objets (+), tu veux?"},
    {u"Regarde l'\u00E9cran tactile, tu veux?", u"Vois le menu Objets (+), tu veux?"},
    {u"avec\nle pad circulaire !", u"avec\nle stick de gauche!"},
    {u"avec\nle pad circulaire!", u"avec\nle stick de gauche"},
    {u"sur l'\u00E9cran tactile !", u"sur la page Carte (-)"},
    {u"sur l'\u00E9cran tactile!", u"sur la page Carte(-)"},
    {u"Tapez un nom sur l'\u00E9cran.", u"Tapez un nom au clavier !"},
    // Spanish
    {u"pulsa el bot\u00F3n START.", u"pulsa el bot\u00F3n [ + ]."},
    {u"oprime el bot\u00F3n START.", u"oprime el bot\u00F3n [ + ]."},
    {u"Utiliza la pantalla t\u00E1ctil", u"Usa el men\u00FA de Objetos (+)"},
    {u"Escribe en la pantalla t\u00E1ctil.", u"Escribe con el teclado virtual"},
    {u"con el bot\u00F3n deslizante!", u"con la palanca izquierda"},
    {u"la pantalla t\u00E1ctil, porfa!", u"el men\u00FA de Mapa (-), porfa"},
    {u"la pantalla t\u00E1ctil, por favor!", u"el men\u00FA de Mapa (-), por favor"},
    {u"a la pantalla t\u00E1ctil?", u"al men\u00FA de Objetos +?"},
    // Italian
    {u"\u0003\u0002\u000ASTART", u"\u0003\u0002\u000A[ + ]"},
    {u"Usa il touch screen per", u"Usa il menu Oggetti per"},
    {u"Digita sul touch screen.", u"Usa la tastiera a video."},
    {u"il pad scorrevole!", u"lo stick sinistro!"},
    {u"shul touch screen!", u"shul menu Mappa(-)"},
    {u"al touch screen?", u"al menu Oggetti?"},
    // Japanese
    {u"START\u30DC\u30BF\u30F3\u30E1\u30CB\u30E5\u30FC", u"[ + ]\u30DC\u30BF\u30F3\u30E1\u30CB\u30E5\u30FC"},
    {u"\u30BF\u30C3\u30C1\u3067\u5165\u529B\u3057\u3066\u304F\u3060\u3055\u3044", u"\u30DC\u30BF\u30F3\u3067\u5165\u529B\u3057\u3066\u304F\u3060\u3055\u3044"},
    {u"\u30B9\u30E9\u30A4\u30C9\u30D1\u30C3\u30C9\u3067", u"\u5DE6\u306E\u30B9\u30C6\u30A3\u30C3\u30AF\u3067"},
    {u"\u3053\u306E\u30DC\u30BF\u30F3\u3092\u30BF\u30C3\u30C1\u3059\u308B\u3068", u"\u3053\u306E\u30DC\u30BF\u30F3\u3092\u304A\u3057\u3066\u307F\u308B\u3068"},
    {u"\u30BF\u30C3\u30C1\u3057\u3066\u30D7\u30EA\u30FC\u30BA\uFF01", u"\u304A\u3057\u3066\u307F\u3066\u30D7\u30EA\u30FC\u30BA\uFF01"},
}};

// Trigger-shoulder replacements (default Switch layout: ZL=Boots, ZR=Shield,
// L=Map Out, R=Map In). Every replacement matches the source length identically.
inline constexpr std::array<AlbwTextReplacement, 66U> kAlbwTriggerShoulderReplacements{{
    // English: Sahasrahla's map zoom tip (3DS + / - icons -> Switch R / L).
    {u"by using\n\uE045 and \uE046.", u"by using\nR and L."},
    // English: Milk Bar customer's map zoom line.
    {u"going all \uE045\uE046\uE045\uE046 with 'em.", u"zooming in with R and L."},
    // English: Pegasus Boots tutorials & item-get text (3DS L -> Switch ZL).
    {u"Press \uE004 for a", u"Hold ZL for a"},
    {u"press \uE004.", u"hold ZL."},
    // English: Shield tutorials, shop tip, and Gear text (3DS R -> Switch ZR).
    {u"Just press \uE005 to hold it", u"Just hold ZR to keep it"},
    {u"Press and\nhold \uE005 to raise it.", u"Hold down\nZR to raise shield."},
    {u"Hold it up with \uE005.", u"Hold ZR to use it."},
    {u"Raise it with \uE005", u"Hold ZR anytime"},
    {u"Raise it with\n\uE005 to block flames", u"Hold ZR anytime\nto block flames"},
    // English: Save-file delete confirmation prompt (X + 3DS L + 3DS R -> X + ZL & ZR).
    {u"Hold X, L and R Buttons", u"Hold X, ZL & ZR Buttons"},
    // German
    {u"\uE045 vergr\u00F6\u00DFern und mit \uE046", u"R vergr\u00F6\u00DFern und mit L"},
    {u"Dr\u00FCck mal \uE045\uE046\uE045\uE046", u"Dr\u00FCck mal R/L!"},
    {u"Du musst \uE004 kurz gedr\u00FCckt halten,", u"Du h\u00E4ltst ZL kurz fest gedr\u00FCckt,"},
    {u"Halte kurz \uE004\ngedr\u00FCckt,", u"Halte nur ZL\ngedr\u00FCckt,"},
    {u"Halte \uE004 gedr\u00FCckt,", u"Halte ZL gedr\u00FCckt"},
    {u"ihn mit \uE005 vor dich", u"ihn per ZR vor dir"},
    {u"Wehre mit \uE005", u"Wehr per ZR"},
    {u"Wehre mit\n\uE005 Feuer", u"Wehr per\nZR Feuer"},
    {u"mit \uE005 vor dich!", u"per ZR vor dir!"},
    // French
    {u"avec \uE045 et d\u00E9zoomer\navec \uE046", u"avec R et d\u00E9zoomer\navec L"},
    {u"\uE045, \uE046, \uE045, \uE046...", u"R, L, R, L..."},
    {u"maintenir \uE004 enfonc\u00E9", u"tenir ZL enfonc\u00E9 l\u00E0"},
    {u"Appuyez sur \uE004 pour courir.", u"Maintenez ZL pour courir !"},
    {u"Maintenez \uE004 bri\u00E8vement", u"Tenez ZL un court laps"},
    {u"Maintenez \uE004 enfonc\u00E9", u"Appuyez fort sur ZL"},
    {u"en le levant avec \uE005 !", u"en le levant par ZR !"},
    {u"en le levant avec \uE005!", u"en le levant par ZR!"},
    {u"Levez-le avec \uE005.", u"Levez-le par ZR."},
    {u"Brandissez-le avec \uE005.", u"Brandissez-le par ZR."},
    {u"Utilisez-le avec \uE005.", u"Utilisez-le par ZR."},
    {u"boutons X, L et R (3 s)", u"boutons X, ZL & ZR (3s)"},
    // Spanish
    {u"con \uE045 y quitarla con \uE046", u"con R y quitarla con L"},
    {u"si \uE045, que si \uE046,\nque si \uE045, que si \uE046", u"si R, que si L,\nque si R, que si L"},
    {u"Primero \uE045, luego \uE046, y \uE045, y \uE046", u"Primero R, luego L, y R, y L"},
    {u"pulsado \uE004 durante", u"pulsado ZL un par"},
    {u"mantienes oprimido \uE004", u"mantienes pulsado ZL"},
    {u"Mant\u00E9n pulsado \uE004 para salir", u"Mant\u00E9n ZL apretado al salir"},
    {u"Mant\u00E9n oprimido \uE004 para", u"Mant\u00E9n pulsado ZL para"},
    {u"\u00A1Pulsa \uE004 y sal corriendo!", u"Mant\u00E9n ZL y sal corriendo"},
    {u"\u00A1Oprime \uE004 y sal corriendo!", u"Oprime ZL y sal corriendo!"},
    {u"protegerte pulsando \uE005!", u"cubrirte usando el ZR!"},
    {u"protegerte\noprimiendo \uE005!", u"protegerte\nusando el ZR!"},
    {u"\u00C1lzalo pulsando \uE005.", u"Usando ZR lo alzas"},
    {u"\u00C1lzalo oprimiendo \uE005.", u"\u00C1lzalo usando el ZR."},
    {u"C\u00FAbrete pulsando \uE005.", u"Prot\u00E9gete usando ZR"},
    {u"C\u00FAbrete oprimiendo \uE005.", u"C\u00FAbrete usando el ZR."},
    {u"alzas con \uE005.", u"alzas con ZR"},
    {u"\u00C1lzalo con \uE005 para", u"Alza con ZR y as\u00ED"},
    {u"\u00C1lzalo con \uE005\npara rechazar", u"\u00C1lzalo con ZR\npara impedir"},
    {u"Mant\u00E9n \uE002, \uE004 y \uE005", u"Pulsa X, ZL, ZR"},
    // Italian
    {u"con \uE045 puoi ingrandire\ne con \uE046", u"con R puoi ingrandire\ne con L"},
    {u"usare \uE045 e \uE046, \uE045 e \uE046", u"usare R e L, R e L"},
    {u"Premendo \uE004 per un", u"Tenendo ZL per un"},
    {u"Premi \uE004 per un po", u"Tieni ZL per poco"},
    {u"Con \uE004 adesso puoi", u"Premi ZL ora puoi"},
    {u"Con \uE005 lo imbracci", u"Usa ZR e imbracci"},
    {u"Equipaggialo premendo \uE005.", u"Indossalo premendo il ZR"},
    {u"Con \uE005 puoi", u"Usa ZR per"},
    {u"Premendo \uE005 puoi parare", u"Premi ZR e puoi parare"},
    {u"Imbraccialo con \uE005.", u"Imbraccialo con ZR"},
    {u"Premi \uE002, \uE004 e \uE005 per\n3 secondi", u"Usa X, ZL e ZR\nper 3 secondi"},
    // Japanese
    {u"\u3001\uE045\u3067", u"\u3001R\u3067"},
    {u"\u62E1\u5927\uE046\u3067", u"\u62E1\u5927L\u3067"},
    {u"\uE045\uE046\uE045\uE046\u2026\u2026", u"R\u3068L\u3067\u2026\u2026"},
    {u"\uE004\u3092\u3057\u3070\u3089\u304F", u"ZL\u3092\u3057\u3070\u3057"},
    {u"\uE004\u3067\u30C0\u30C3\u30B7\u30E5", u"ZL\u30C0\u30C3\u30B7\u30E5"},
}};

// Classic shoulder replacements when the player rebinds 3DS L/R back to L/R
// and map zoom to ZR/ZL in Button Mapping.
inline constexpr std::array<AlbwTextReplacement, 13U> kAlbwClassicShoulderReplacements{{
    {u"by using\n\uE045 and \uE046.", u"by using\nZR & ZL."},
    {u"going all \uE045\uE046\uE045\uE046", u"using ZR or ZL"},
    {u"\uE045 vergr\u00F6\u00DFern und mit \uE046", u"ZR vergr\u00F6\u00DFern & mit ZL"},
    {u"Dr\u00FCck mal \uE045\uE046\uE045\uE046", u"Dr\u00FCck ZR & ZL!"},
    {u"avec \uE045 et d\u00E9zoomer\navec \uE046", u"par ZR et d\u00E9zoomer\npar ZL"},
    {u"\uE045, \uE046, \uE045, \uE046...", u"ZR, ZL, ZR..."},
    {u"con \uE045 y quitarla con \uE046", u"con ZR y quitar con ZL"},
    {u"si \uE045, que si \uE046,\nque si \uE045, que si \uE046", u"si ZR, que si ZL,\nque ZR, y que ZL"},
    {u"Primero \uE045, luego \uE046, y \uE045, y \uE046", u"Con ZR, luego ZL, y ZR y ZL!"},
    {u"con \uE045 puoi ingrandire\ne con \uE046", u"con ZR puoi ingrandire\ncon ZL"},
    {u"usare \uE045 e \uE046, \uE045 e \uE046", u"usare ZR/ZL, ZR/ZL"},
    // Japanese
    {u"\u3001\uE045\u3067", u"ZR\u3067"},
    {u"\uE045\uE046\uE045\uE046\u2026\u2026", u"ZR\u3068ZL\u2026"},
}};

// Backwards-compatible alias for unit tests inspecting common replacements.
inline constexpr const auto& kAlbwTextReplacements = kAlbwCommonTextReplacements;

template <size_t N>
[[nodiscard]] constexpr bool AlbwReplacementTableKeepsLength(
    const std::array<AlbwTextReplacement, N>& table) noexcept {
    for (const AlbwTextReplacement& entry : table) {
        if (entry.Find.size() < 2U || entry.Find.size() > 64U || entry.Find.size() != entry.Replace.size()) {
            return false;
        }
    }
    return true;
}

static_assert(AlbwReplacementTableKeepsLength(kAlbwCommonTextReplacements),
              "Every common replacement must match the source UTF-16 length");
static_assert(AlbwReplacementTableKeepsLength(kAlbwTriggerShoulderReplacements),
              "Every trigger-shoulder replacement must match the source UTF-16 length");
static_assert(AlbwReplacementTableKeepsLength(kAlbwClassicShoulderReplacements),
              "Every classic-shoulder replacement must match the source UTF-16 length");

inline constexpr size_t kAlbwTextReplacementMaxUnits = 64U;

// Fast O(1) header check returning the scan start offset (or data.size() when
// not a message archive) so large 3D/model/layout archives (2+ MiB) skip the
// UTF-16 message scan without touching their payload bytes. Every language
// message archive is either a raw MsgStdBn/MsgFlwBn file or a SARC archive
// whose first file begins with "MsgStdBn" or "MsgFlwBn".
[[nodiscard]] inline size_t AlbwMessageScanStartOffset(std::span<const uint8_t> data) noexcept {
    const auto isMsgMagic = [](std::span<const uint8_t> s) noexcept -> bool {
        return s.size() >= 8U && s[0] == 'M' && s[1] == 's' && s[2] == 'g' && s[6] == 'B' && s[7] == 'n' &&
               ((s[3] == 'S' && s[4] == 't' && s[5] == 'd') || (s[3] == 'F' && s[4] == 'l' && s[5] == 'w'));
    };
    if (isMsgMagic(data)) {
        return 8U;
    }
    if (data.size() < 20U || data[0] != 'S' || data[1] != 'A' || data[2] != 'R' || data[3] != 'C') {
        return data.size();
    }
    const uint16_t bom = static_cast<uint16_t>(data[6]) | (static_cast<uint16_t>(data[7]) << 8U);
    uint32_t dataOffset = 0U;
    if (bom == 0xFEFFU) {
        dataOffset = static_cast<uint32_t>(data[12]) | (static_cast<uint32_t>(data[13]) << 8U) |
                     (static_cast<uint32_t>(data[14]) << 16U) | (static_cast<uint32_t>(data[15]) << 24U);
    } else if (bom == 0xFFFEU) {
        dataOffset = (static_cast<uint32_t>(data[12]) << 24U) | (static_cast<uint32_t>(data[13]) << 16U) |
                     (static_cast<uint32_t>(data[14]) << 8U) | static_cast<uint32_t>(data[15]);
    } else {
        return data.size();
    }
    if (dataOffset >= data.size() || data.size() - dataOffset < 8U) {
        return data.size();
    }
    return isMsgMagic(data.subspan(dataOffset)) ? static_cast<size_t>(dataOffset) : data.size();
}

[[nodiscard]] inline bool AlbwIsMessageArchive(std::span<const uint8_t> data) noexcept {
    return AlbwMessageScanStartOffset(data) < data.size();
}

namespace detail {

inline constexpr size_t kAlbwTextMaxEntries = 128U;
inline constexpr size_t kAlbwTextBloomWords = 64U; // 4096-bit L1-resident bloom filter
inline constexpr size_t kAlbwTextBuckets = 512U;

struct AlbwCompiledTextRule {
    uint32_t FirstFour = 0U;
    uint16_t ByteLen = 0U;
    int16_t Next = -1;
    std::array<uint8_t, kAlbwTextReplacementMaxUnits * 2U> FindBytes{};
    std::array<uint8_t, kAlbwTextReplacementMaxUnits * 2U> ReplaceBytes{};
};

struct AlbwCompiledTextIndex {
    std::array<uint64_t, kAlbwTextBloomWords> Bloom{};
    std::array<int16_t, kAlbwTextBuckets> Head{};
    std::array<AlbwCompiledTextRule, kAlbwTextMaxEntries> Rules{};
    size_t Count = 0U;

    [[nodiscard]] static constexpr uint32_t HashPrefix(uint32_t firstFour) noexcept {
        return (firstFour * 2654435761U) >> 20U; // 12-bit hash in [0, 4095]
    }

    void Reset() noexcept {
        Bloom.fill(0U);
        Head.fill(-1);
        Count = 0U;
    }

    void AddTable(std::span<const AlbwTextReplacement> table) noexcept {
        for (const AlbwTextReplacement& entry : table) {
            if (Count >= kAlbwTextMaxEntries || entry.Find.size() < 2U ||
                entry.Find.size() > kAlbwTextReplacementMaxUnits ||
                entry.Find.size() != entry.Replace.size()) {
                continue;
            }
            const int16_t idx = static_cast<int16_t>(Count++);
            AlbwCompiledTextRule& rule = Rules[static_cast<size_t>(idx)];
            rule.ByteLen = static_cast<uint16_t>(entry.Find.size() * 2U);
            for (size_t i = 0U; i < entry.Find.size(); ++i) {
                const uint16_t fu = static_cast<uint16_t>(entry.Find[i]);
                const uint16_t ru = static_cast<uint16_t>(entry.Replace[i]);
                rule.FindBytes[i * 2U] = static_cast<uint8_t>(fu & 0xFFU);
                rule.FindBytes[i * 2U + 1U] = static_cast<uint8_t>(fu >> 8U);
                rule.ReplaceBytes[i * 2U] = static_cast<uint8_t>(ru & 0xFFU);
                rule.ReplaceBytes[i * 2U + 1U] = static_cast<uint8_t>(ru >> 8U);
            }
            std::memcpy(&rule.FirstFour, rule.FindBytes.data(), sizeof(rule.FirstFour));
            const uint32_t h = HashPrefix(rule.FirstFour);
            Bloom[h >> 6U] |= (uint64_t{1U} << (h & 63U));
            const size_t bucket = h & (kAlbwTextBuckets - 1U);
            // Append at tail to preserve table priority order.
            rule.Next = -1;
            if (Head[bucket] < 0) {
                Head[bucket] = idx;
            } else {
                int16_t cur = Head[bucket];
                while (Rules[static_cast<size_t>(cur)].Next >= 0) {
                    cur = Rules[static_cast<size_t>(cur)].Next;
                }
                Rules[static_cast<size_t>(cur)].Next = idx;
            }
        }
    }

    [[nodiscard]] bool Apply(std::span<uint8_t> data, size_t startOffset) const noexcept {
        if (data.size() < startOffset + 4U) {
            return false;
        }
        bool changed = false;
        uint8_t* const ptr = data.data();
        const size_t size = data.size();
        const size_t limit = size - 4U;
        for (size_t at = startOffset; at <= limit;) {
            uint32_t firstFour = 0U;
            std::memcpy(&firstFour, ptr + at, sizeof(firstFour));
            const uint32_t h = HashPrefix(firstFour);
            if ((Bloom[h >> 6U] & (uint64_t{1U} << (h & 63U))) == 0U) {
                at += 2U;
                continue;
            }
            bool matched = false;
            for (int16_t idx = Head[h & (kAlbwTextBuckets - 1U)]; idx >= 0;) {
                const AlbwCompiledTextRule& rule = Rules[static_cast<size_t>(idx)];
                idx = rule.Next;
                if (rule.FirstFour != firstFour || rule.ByteLen > size - at) {
                    continue;
                }
                if (std::memcmp(ptr + at, rule.FindBytes.data(), rule.ByteLen) == 0) {
                    std::memcpy(ptr + at, rule.ReplaceBytes.data(), rule.ByteLen);
                    changed = true;
                    at += rule.ByteLen;
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                at += 2U;
            }
        }
        return changed;
    }
};

[[nodiscard]] inline const AlbwCompiledTextIndex& AlbwTextIndexForLayout(bool triggersAsShoulders) noexcept {
    static const AlbwCompiledTextIndex kTriggerIndex = []() noexcept {
        AlbwCompiledTextIndex idx{};
        idx.Reset();
        idx.AddTable(kAlbwCommonTextReplacements);
        idx.AddTable(kAlbwTriggerShoulderReplacements);
        return idx;
    }();
    static const AlbwCompiledTextIndex kClassicIndex = []() noexcept {
        AlbwCompiledTextIndex idx{};
        idx.Reset();
        idx.AddTable(kAlbwCommonTextReplacements);
        idx.AddTable(kAlbwClassicShoulderReplacements);
        return idx;
    }();
    return triggersAsShoulders ? kTriggerIndex : kClassicIndex;
}

} // namespace detail

// Rewords the messages in one unpacked archive in a single pass. Returns whether any changed.
inline bool AlbwPatchMessageText(std::span<uint8_t> data) noexcept {
    const size_t startOffset = AlbwMessageScanStartOffset(data);
    if (startOffset >= data.size()) {
        return false;
    }
    const bool triggersAsShoulders = AlbwTriggersAsShouldersTextFlag().load(std::memory_order_relaxed);
    return detail::AlbwTextIndexForLayout(triggersAsShoulders).Apply(data, startOffset);
}

} // namespace StarboardTitle
