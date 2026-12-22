// SPDX-License-Identifier: GPL-2.0-or-later
// amBX markup player — see ambx_player.h for the format notes.

#include "ambx_player.h"

#include <atomic>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <utility>

namespace AmbxPlayer
{

namespace
{

constexpr double kForever = std::numeric_limits<double>::infinity();
constexpr std::uint16_t kAllCells = 0x1FF;

/* ------------------------------------------------------------------ */
/* Lenient tag tree. The shipped files are XML-like, not XML: text and  */
/* tags mix freely ("<experience>Name<level>…"), some closers are       */
/* missing or out of order, and tag case varies (<amBX>).               */
/* ------------------------------------------------------------------ */

struct Node
{
    std::string tag; /* lower case */
    std::string text; /* direct text, whitespace collapsed */
    std::vector<Node> kids;
};

std::string Lower(std::string s)
{
    for(char& c : s)
        c = (char)std::tolower((unsigned char)c);
    return s;
}

std::string Trim(const std::string& s)
{
    std::size_t a = 0;
    std::size_t b = s.size();
    while(a < b && std::isspace((unsigned char)s[a]))
        ++a;
    while(b > a && std::isspace((unsigned char)s[b - 1]))
        --b;
    return s.substr(a, b - a);
}

void AppendText(std::string& dst, const char* p, std::size_t n)
{
    for(std::size_t i = 0; i < n; ++i)
    {
        const char c = p[i];
        if(std::isspace((unsigned char)c))
        {
            if(!dst.empty() && dst.back() != ' ')
                dst.push_back(' ');
        }
        else
        {
            dst.push_back(c);
        }
    }
}

bool IsKnownTag(const std::string& tag)
{
    static const char* const kTags[] = {"ambx", "pml", "version", "experience", "media", "device", "fragment", "object",
                                        "asset", "effect", "event", "state", "name", "type", "value", "parameter",
                                        "shareable", "level", "exclusive", "importance", "location", "height",
                                        "start_time", "end_time", "duration", "repeat", "count", "gap", "at_gap",
                                        "until", "when", "at_end", "retract", "random", "quality"};
    for(const char* k : kTags)
        if(tag == k)
            return true;
    return false;
}

/** Letters to add, drop or change to turn `a` into `b`. */
std::size_t EditDistance(const std::string& a, const std::string& b)
{
    std::vector<std::size_t> row(b.size() + 1);
    for(std::size_t j = 0; j <= b.size(); ++j)
        row[j] = j;
    for(std::size_t i = 1; i <= a.size(); ++i)
    {
        std::size_t diag = row[0];
        row[0] = i;
        for(std::size_t j = 1; j <= b.size(); ++j)
        {
            const std::size_t up = row[j];
            row[j] = std::min({up + 1, row[j - 1] + 1, diag + (a[i - 1] == b[j - 1] ? 0u : 1u)});
            diag = up;
        }
    }
    return row[b.size()];
}

Node ParseTree(const char* s, std::size_t len)
{
    Node root;
    root.tag = "#root";
    std::vector<Node*> stack{&root};
    std::size_t i = 0;
    /* Skip a UTF-8 BOM. */
    if(len >= 3 && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF)
        i = 3;
    while(i < len)
    {
        const char* lt = (const char*)std::memchr(s + i, '<', len - i);
        const std::size_t text_end = lt ? (std::size_t)(lt - s) : len;
        AppendText(stack.back()->text, s + i, text_end - i);
        if(!lt)
            break;
        i = text_end;
        if(len - i >= 4 && std::strncmp(s + i, "<!--", 4) == 0)
        {
            const char* end = nullptr;
            for(std::size_t j = i + 4; j + 2 < len; ++j)
            {
                if(s[j] == '-' && s[j + 1] == '-' && s[j + 2] == '>')
                {
                    end = s + j + 3;
                    break;
                }
            }
            i = end ? (std::size_t)(end - s) : len;
            continue;
        }
        const char* gt = (const char*)std::memchr(s + i, '>', len - i);
        if(!gt)
            break;
        std::string inner(s + i + 1, gt);
        i = (std::size_t)(gt - s) + 1;
        if(inner.empty() || inner[0] == '?' || inner[0] == '!')
            continue;
        const bool closing = inner[0] == '/';
        bool self_closing = !inner.empty() && inner.back() == '/';
        std::string name = Trim(closing ? inner.substr(1) : (self_closing ? inner.substr(0, inner.size() - 1) : inner));
        const std::size_t sp = name.find_first_of(" \t\r\n");
        if(sp != std::string::npos)
            name.resize(sp); /* attributes are never used by amBX files */
        name = Lower(name);
        if(name.empty())
            continue;
        if(closing)
        {
            /* Pop to the matching open tag; ignore a stray closer. */
            bool matched = false;
            for(std::size_t k = stack.size(); k-- > 1;)
            {
                if(stack[k]->tag == name)
                {
                    stack.resize(k);
                    matched = true;
                    break;
                }
            }
            /* A misspelled closer still closes the innermost tag, or it swallows
             * the rest of the object (Overlord's wind: <start_time>..</starttime>). */
            if(!matched && stack.size() > 1 && name.size() >= 5 && !IsKnownTag(name)
               && EditDistance(name, stack.back()->tag) <= 2)
                stack.pop_back();
            continue;
        }
        /* An <experience> or <media> never sits directly inside another one: a new one
         * means the last was left open (H.A.W.X.'s start-up <retract> list). */
        if(name == "experience" || name == "media")
        {
            for(std::size_t k = stack.size(); k-- > 1;)
            {
                const std::string& open = stack[k]->tag;
                if(open == "experience" || open == "media")
                {
                    stack.resize(k);
                    break;
                }
                if(open == "retract" || open == "ambx")
                    break;
            }
        }
        stack.back()->text.push_back(' ');
        stack.back()->kids.push_back(Node{name, {}, {}});
        if(!self_closing)
            stack.push_back(&stack.back()->kids.back());
    }
    return root;
}

const Node* Child(const Node& n, const char* tag)
{
    for(const Node& k : n.kids)
        if(k.tag == tag)
            return &k;
    return nullptr;
}

std::string ChildText(const Node& n, const char* tag)
{
    const Node* c = Child(n, tag);
    return c ? Trim(c->text) : std::string();
}

/** Text of every <tag> child, joined: Jericho's intro lists one <location> per place. */
std::string ChildTextAll(const Node& n, const char* tag)
{
    std::string all;
    for(const Node& k : n.kids)
        if(k.tag == tag)
            all += Trim(k.text) + " ";
    return Trim(all);
}

/** Name is either a <name> child or the element's own leading text. */
std::string NameOf(const Node& n)
{
    std::string name = ChildText(n, "name");
    if(name.empty())
        name = Trim(n.text);
    return name;
}

std::vector<std::string> Words(const std::string& s)
{
    std::vector<std::string> out;
    std::string cur;
    for(char c : s)
    {
        if(std::isspace((unsigned char)c) || c == ',')
        {
            if(!cur.empty())
                out.push_back(cur), cur.clear();
        }
        else
        {
            cur.push_back(c);
        }
    }
    if(!cur.empty())
        out.push_back(cur);
    return out;
}

/** "now" → 0, "forever" → inf, "+hh:mm:ss.cc" / "mm:ss.cc" / "ss.cc" → seconds. */
bool ParseTime(const std::string& raw, double* out)
{
    std::string t = Lower(Trim(raw));
    if(t.empty())
        return false;
    if(t == "now")
    {
        *out = 0.0;
        return true;
    }
    if(t == "forever" || t == "never")
    {
        *out = kForever;
        return true;
    }
    if(t[0] == '+')
        t.erase(0, 1);
    double total = 0.0;
    std::size_t pos = 0;
    while(true)
    {
        const std::size_t colon = t.find(':', pos);
        const std::string part = t.substr(pos, colon == std::string::npos ? std::string::npos : colon - pos);
        char* end = nullptr;
        const double v = std::strtod(part.c_str(), &end);
        if(end == part.c_str())
            return false;
        total = total * 60.0 + v;
        if(colon == std::string::npos)
            break;
        pos = colon + 1;
    }
    *out = total;
    return true;
}

/** As ParseTime, also "random A B" (anywhere between) and "normal_random A B" (mostly
 *  near the middle). The pick depends only on `seed`, so replaying the same markup
 *  into a new player gives the same times (see Player::CarryStateFrom). */
bool ParseTimeOrRandom(const std::string& raw, std::uint64_t seed, double* out)
{
    const std::vector<std::string> w = Words(Lower(raw));
    const bool bell = !w.empty() && w[0] == "normal_random";
    if(w.empty() || (!bell && w[0] != "random"))
        return ParseTime(raw, out);
    double a = 0.0;
    double b = 0.0;
    if(w.size() < 2 || !ParseTime(w[1], &a) || !std::isfinite(a))
        return false;
    if(w.size() < 3 || !ParseTime(w[2], &b) || !std::isfinite(b))
        b = a;
    const int rolls = bell ? 3 : 1;
    double u = 0.0;
    for(int i = 0; i < rolls; ++i)
    {
        std::uint64_t x = (seed += 0x9E3779B97F4A7C15ull); /* splitmix64 */
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
        u += (double)((x ^ (x >> 31)) >> 11) / 9007199254740992.0;
    }
    *out = a + (b - a) * (u / rolls);
    return true;
}

/** Philips' engine ranks equal-importance objects by how they name their
 * location (measured against amBX_Service): one or two compass names beat
 * "everywhere", which beats three or more names, and fewer names beat more.
 * Spread is that order: 2 per compass name, 5 for everywhere/anywhere. */
constexpr std::uint8_t kSpreadEverywhere = 5;

std::uint16_t ParseLocations(const std::string& text, bool* any, std::uint8_t* spread = nullptr)
{
    *any = false;
    std::uint16_t mask = 0;
    bool everywhere = false;
    for(const std::string& w : Words(Lower(text)))
    {
        *any = true;
        if(w == "everywhere" || w == "anywhere" || w == "all" || w == "any")
        {
            mask |= kAllCells;
            everywhere = true;
        }
        else if(w == "nw")
            mask |= 1u << NW;
        else if(w == "n")
            mask |= 1u << N;
        else if(w == "ne")
            mask |= 1u << NE;
        else if(w == "w")
            mask |= 1u << W;
        else if(w == "c" || w == "centre" || w == "center")
            mask |= 1u << C;
        else if(w == "e")
            mask |= 1u << E;
        else if(w == "sw")
            mask |= 1u << SW;
        else if(w == "s")
            mask |= 1u << S;
        else if(w == "se")
            mask |= 1u << SE;
    }
    if(spread)
    {
        int names = 0;
        for(int c = 0; c < kCompassCells; ++c)
            names += (mask >> c) & 1u;
        *spread = everywhere || !names ? kSpreadEverywhere : (std::uint8_t)(names * 2);
    }
    return mask;
}

/** amBX heights -> layer bits (top 1, middle 2, bottom 4). `any` set when a word was seen. */
std::uint8_t ParseHeights(const std::string& text, bool* any)
{
    *any = false;
    std::uint8_t mask = 0;
    for(const std::string& w : Words(Lower(text)))
    {
        if(w == "top" || w == "high" || w == "upper")
            mask |= 1u;
        else if(w == "middle" || w == "mid" || w == "centre" || w == "center")
            mask |= 2u;
        else if(w == "bottom" || w == "low" || w == "lower" || w == "floor")
            mask |= 4u;
        else if(w == "every_height" || w == "any_height" || w == "everywhere" || w == "all")
            mask |= kAllLayers;
        else
            continue;
        *any = true;
    }
    return mask;
}

/** Heights of the <location>s (nested <height>, Philips' form) or a sibling <height>. */
std::uint8_t ParseHeightsOf(const Node& n, bool* any)
{
    *any = false;
    std::string text;
    for(const Node& loc : n.kids)
        if(loc.tag == "location")
            if(const Node* h = Child(loc, "height"))
                text += h->text + " ";
    if(text.empty())
        if(const Node* h = Child(n, "height"))
            text = h->text;
    return text.empty() ? 0 : ParseHeights(text, any);
}

std::atomic<std::uint8_t> g_default_layers{kAllLayers};

/* Lowest first: background, low, normal, high, urgent (the amBX engine's order). */
constexpr int kLevelBackground = 0;
constexpr int kLevelLow = 1;
constexpr int kLevelNormal = 2;
constexpr int kLevelHigh = 3;
constexpr int kLevelUrgent = 4;

int LevelRank(const std::string& raw)
{
    const std::string s = Lower(Trim(raw));
    if(s == "background")
        return kLevelBackground;
    if(s == "low")
        return kLevelLow;
    if(s == "high")
        return kLevelHigh;
    if(s == "urgent" || s == "critical")
        return kLevelUrgent;
    return kLevelNormal; /* normal / missing */
}

int ImportanceRank(const std::string& raw)
{
    const std::string s = Lower(Trim(raw));
    if(s == "min")
        return 0;
    if(s == "very_low")
        return 1;
    if(s == "low")
        return 2;
    if(s == "high")
        return 4;
    if(s == "very_high")
        return 5;
    if(s == "max")
        return 6;
    return 3; /* medium / normal / missing */
}

int Rank(int level, int importance)
{
    return level * 8 + importance;
}

/* ------------------------------------------------------------------ */
/* Scene                                                                */
/* ------------------------------------------------------------------ */

struct StateDef
{
    enum Kind
    {
        Light,
        Fan,
        RumbleKind,
        Fade,
        RumbleSoftIn, /* rumble rises over `fade` seconds */
        RumbleSoftOut /* rumble falls over the last `fade` seconds */
    } kind = Light;
    Rgb rgb;
    float fan = 0.f;
    Rumble rumble;
    double fade = 0.0;
    std::string media;    /* lower-case owner media name */
    std::string fragment; /* lower-case owner fragment name */
    std::uint64_t stale = 0; /* withdrawn at this touch serial; 0 = live */
};

struct RetractTarget
{
    std::string name;     /* lower case */
    std::string fragment; /* lower case, empty = whole thing */
};

struct RetractCmd
{
    std::vector<RetractTarget> experiences;
    std::vector<RetractTarget> media;
};

/* A <when> condition in postfix order: "not scope and before T" -> scope Not T And. */
struct CondOp
{
    enum Kind
    {
        After,
        Before,
        Event,
        Not,
        And,
        Or,
        Xor
    } kind = Event;
    double time = 0.0;
    std::string event; /* lower case */
};

struct When
{
    std::vector<CondOp> cond; /* empty = always */
    std::uint16_t loc = 0;
    std::uint8_t spread = kSpreadEverywhere;
    bool has_loc = false;
    std::uint8_t layers = 0;
    bool has_height = false;
    std::vector<std::string> states; /* lower case */
};

struct Object
{
    std::string name;
    std::vector<std::string> states; /* lower case */
    std::uint16_t loc = kAllCells;
    std::uint8_t spread = kSpreadEverywhere;
    bool has_loc = false;
    std::uint8_t layers = 0; /* 0 = none named: use the default heights */
    bool has_height = false;
    double start = 0.0;   /* absolute scene time */
    double length = kForever; /* one play */
    double gap = 0.0;
    double plays = 1.0;   /* inf = repeat until retracted */
    int importance = 3;
    std::vector<When> whens;
    std::vector<RetractCmd> at_end;
    bool finished = false;
    std::uint64_t seq = 0;
    std::uint64_t msg = 0; /* which Submit defined it */

    double EndTime() const
    {
        if(!std::isfinite(length) || !std::isfinite(plays))
            return kForever;
        return start + plays * (length + gap) - gap;
    }
};

/* A named condition other scripts can ask about: Doom 3 sends "scope" while the
 * player looks through one, and its guns then skip their muzzle light. */
struct NamedEvent
{
    std::string name; /* lower case */
    double start = 0.0; /* absolute scene time */
    double end = kForever;
};

/* Level and exclusive belong to the fragments sent with them: HH keeps every
 * fragment in one experience ("BiAHH"), each sent with its own level, and
 * Philips keeps them apart (a menu click sent as urgent does not lift the
 * death menu's background). */
struct Fragment
{
    std::string name; /* lower case */
    int level = kLevelNormal;
    bool exclusive = false;
    std::vector<Object> objects;
    std::vector<NamedEvent> events;
    std::vector<RetractCmd> at_end; /* run once every object has finished */
};

struct Experience
{
    std::string name; /* lower case */
    std::vector<Fragment> fragments;
};

struct CellFade
{
    Rgb from;
    Rgb target;
    double t0 = 0.0;
    double dur = 0.0;
    bool has_target = false; /* a winner exists (or we are fading out) */
    bool fading_out = false;
    std::uint64_t winner = 0;
    int rank = 0;
    double last_fade = 0.0;
    std::uint64_t key = 0; /* changes with every new fade */
};

constexpr int kFadingOutRank = -1000000;
constexpr std::uint64_t kEmptyLocSig = 1469598103934665603ull; /* no object on a location */

/* One order for withdrawals and location changes across every player (the
 * scene and each movie): Philips runs them all in one engine. */
std::uint64_t NextTouch()
{
    static std::atomic<std::uint64_t> s_touch{0};
    return ++s_touch;
}

std::uint64_t NextFadeKey()
{
    static std::atomic<std::uint64_t> next{1};
    return next++;
}

Rgb Lerp(const Rgb& a, const Rgb& b, float t)
{
    return Rgb{a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}

bool SameRgb(const Rgb& a, const Rgb& b)
{
    return std::fabs(a.r - b.r) < 1e-4f && std::fabs(a.g - b.g) < 1e-4f && std::fabs(a.b - b.b) < 1e-4f;
}

} // namespace

/* ------------------------------------------------------------------ */

void Frame::Clear()
{
    *this = Frame{};
}

void MergeFrame(Frame& base, const Frame& top)
{
    for(int i = 0; i < kLightCells; ++i)
    {
        if(top.light_set[i] && (!base.light_set[i] || top.light_rank[i] >= base.light_rank[i]))
        {
            base.light[i] = top.light[i];
            base.light_set[i] = true;
            base.light_rank[i] = top.light_rank[i];
            base.light_target[i] = top.light_target[i];
            base.light_fade[i] = top.light_fade[i];
            base.light_key[i] = top.light_key[i];
        }
    }
    for(int i = 0; i < kCompassCells; ++i)
    {
        if(top.fan_set[i])
        {
            base.fan[i] = std::max(base.fan_set[i] ? base.fan[i] : 0.f, top.fan[i]);
            base.fan_set[i] = true;
        }
        if(top.rumble_set[i] && (!base.rumble_set[i] || top.rumble[i].intensity >= base.rumble[i].intensity))
        {
            base.rumble[i] = top.rumble[i];
            base.rumble_set[i] = true;
        }
    }
}

int DirectLightRank()
{
    return Rank(kLevelNormal, 3);
}

bool LooksLikeMarkup(const void* data, std::size_t len)
{
    const unsigned char* p = (const unsigned char*)data;
    std::size_t i = 0;
    if(len >= 3 && p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF)
        i = 3;
    while(i < len && std::isspace(p[i]))
        ++i;
    /* One Jericho stop script has lost its first '<' ("ambx> <version>..."). */
    if(i + 5 <= len && p[i + 4] == '>' && std::tolower(p[i]) == 'a' && std::tolower(p[i + 1]) == 'm'
       && std::tolower(p[i + 2]) == 'b' && std::tolower(p[i + 3]) == 'x')
        return true;
    if(i + 5 > len || p[i] != '<')
        return false;
    char tag[5];
    for(int k = 0; k < 4; ++k)
        tag[k] = (char)std::tolower(p[i + 1 + k]);
    tag[4] = 0;
    return std::strcmp(tag, "ambx") == 0 || p[i + 1] == '?';
}

static std::atomic<double> g_quick_below{0.0};
static std::atomic<double> g_quick_cap{0.0};

void SetDefaultLayers(std::uint8_t layers)
{
    g_default_layers.store((std::uint8_t)((layers & kAllLayers) ? (layers & kAllLayers) : kAllLayers));
}

void SetQuickFades(double below, double cap)
{
    g_quick_below.store(below > 0.0 && std::isfinite(below) ? below : 0.0);
    g_quick_cap.store(cap > 0.0 && std::isfinite(cap) ? cap : 0.0);
}

static double QuickFade(double fade)
{
    const double below = g_quick_below.load(std::memory_order_relaxed);
    if(below > 0.0 && fade < below)
        return std::min(fade, g_quick_cap.load(std::memory_order_relaxed));
    return fade;
}

struct Player::Impl
{
    std::map<std::string, StateDef> states; /* lower-case label → def */
    /* Withdrawn media. Philips does not update a device when media is
     * withdrawn: the device keeps its value until something at its location
     * changes (an object starts or ends there, or a <when> moves on or off it).
     * HH withdraws its live fan values at a loading screen; the fans keep
     * blowing until the loading lights reach them. */
    std::map<std::string, StateDef> stale_states;
    std::uint64_t touched[kCompassCells] = {}; /* serial of the last change per location */
    std::uint64_t loc_sig[kCompassCells] = {kEmptyLocSig, kEmptyLocSig, kEmptyLocSig, kEmptyLocSig, kEmptyLocSig,
                                             kEmptyLocSig, kEmptyLocSig, kEmptyLocSig, kEmptyLocSig};
    std::vector<Experience> experiences;
    CellFade light[kLightCells];
    /* Object (seq) holding each cell: Philips never hands a held cell to a
     * newcomer of the same rank, however narrow it is. 0 = free. */
    std::uint64_t light_holder[kLightCells] = {};
    std::uint64_t fan_holder[kCompassCells] = {};
    std::uint64_t rumble_holder[kCompassCells] = {};
    const Player* fallback = nullptr;
    std::uint64_t next_seq = 1;
    std::uint64_t msg_no = 0;
    double last_now = 0.0;

    const StateDef* FindState(const std::string& label) const
    {
        auto it = states.find(label);
        if(it != states.end())
            return &it->second;
        if(fallback && fallback->impl_.get() != this)
            if(const StateDef* d = fallback->impl_->FindState(label))
                return d;
        auto st = stale_states.find(label);
        return st != stale_states.end() ? &st->second : nullptr;
    }

    Experience* FindExperience(const std::string& name)
    {
        for(Experience& e : experiences)
            if(e.name == name)
                return &e;
        return nullptr;
    }

    /* keep_stale: a <retract>. Lights keep the value until their location
     * changes (games rely on it to avoid a dark flash between scenes); a
     * redefinition replaces the values outright. A retracted fan or rumble
     * stops at once, unlike Philips: Doom 3 / Quake 4 stop their looping
     * rumbles only by retracting the media, under an experience that stays up
     * forever, so a kept rumble or fan never ends. */
    void RemoveMedia(const std::string& name, const std::string& fragment, bool keep_stale = false)
    {
        const std::uint64_t serial = NextTouch();
        for(auto it = states.begin(); it != states.end();)
        {
            if(it->second.media == name && (fragment.empty() || it->second.fragment == fragment))
            {
                if(keep_stale && it->second.kind != StateDef::RumbleKind && it->second.kind != StateDef::Fan)
                {
                    StateDef d = it->second;
                    d.stale = serial;
                    stale_states[it->first] = d;
                }
                it = states.erase(it);
            }
            else
                ++it;
        }
    }

    void RemoveExperience(const std::string& name, const std::string& fragment)
    {
        for(auto it = experiences.begin(); it != experiences.end(); ++it)
        {
            if(it->name != name)
                continue;
            if(fragment.empty())
            {
                experiences.erase(it);
                return;
            }
            auto& frags = it->fragments;
            frags.erase(std::remove_if(frags.begin(), frags.end(), [&](const Fragment& f) { return f.name == fragment; }),
                        frags.end());
            if(frags.empty())
                experiences.erase(it);
            return;
        }
    }

    void ApplyRetract(const RetractCmd& cmd)
    {
        for(const RetractTarget& t : cmd.experiences)
            RemoveExperience(t.name, t.fragment);
        for(const RetractTarget& t : cmd.media)
            RemoveMedia(t.name, t.fragment, true);
    }

    static RetractCmd ParseRetract(const Node& n)
    {
        RetractCmd cmd;
        for(const Node& k : n.kids)
        {
            if(k.tag != "experience" && k.tag != "media")
                continue;
            RetractTarget t;
            t.name = Lower(NameOf(k));
            for(const Node& f : k.kids)
            {
                if(f.tag != "fragment")
                    continue;
                /* One <fragment> may list several names (HH: all 26 live-colour fragments). */
                for(const std::string& name : Words(Lower(NameOf(f))))
                {
                    RetractTarget tf = t;
                    tf.fragment = name;
                    (k.tag == "experience" ? cmd.experiences : cmd.media).push_back(tf);
                }
            }
            if(!Child(k, "fragment"))
                (k.tag == "experience" ? cmd.experiences : cmd.media).push_back(t);
        }
        return cmd;
    }

    void DefineMedia(const Node& n, SubmitResult& res)
    {
        const std::string media = Lower(NameOf(n));
        res.media.push_back(media);
        for(const Node& frag : n.kids)
        {
            if(frag.tag != "fragment")
                continue;
            const std::string fname = Lower(NameOf(frag));
            RemoveMedia(media, fname);
            for(const Node& item : frag.kids)
            {
                if(item.tag != "asset" && item.tag != "effect")
                    continue;
                StateDef def;
                def.media = media;
                def.fragment = fname;
                const std::string type = Lower(ChildText(item, "type"));
                const std::string value = ChildText(item, "value");
                if(item.tag == "effect")
                {
                    /* <parameter> is the time. amBX_loop needs nothing: a rumble
                     * already runs for as long as its object. */
                    const std::string effect = Lower(value);
                    if(effect == "ambx_fade")
                        def.kind = StateDef::Fade;
                    else if(effect == "ambx_soft_in")
                        def.kind = StateDef::RumbleSoftIn;
                    else if(effect == "ambx_soft_out")
                        def.kind = StateDef::RumbleSoftOut;
                    else
                        continue;
                    if(!ParseTime(ChildText(item, "parameter"), &def.fade) || !std::isfinite(def.fade))
                        def.fade = 0.0;
                }
                else if(type == "ambx_rgb_light" || type == "ambx_light")
                {
                    const std::vector<std::string> w = Words(value);
                    def.kind = StateDef::Light;
                    def.rgb.r = w.size() > 0 ? std::clamp((float)std::atof(w[0].c_str()) / 100.f, 0.f, 1.f) : 0.f;
                    def.rgb.g = w.size() > 1 ? std::clamp((float)std::atof(w[1].c_str()) / 100.f, 0.f, 1.f) : 0.f;
                    def.rgb.b = w.size() > 2 ? std::clamp((float)std::atof(w[2].c_str()) / 100.f, 0.f, 1.f) : 0.f;
                }
                else if(type == "ambx_fan")
                {
                    def.kind = StateDef::Fan;
                    def.fan = std::clamp((float)std::atof(value.c_str()) / 100.f, 0.f, 1.f);
                }
                else if(type == "ambx_rumbler" || type == "ambx_rumble")
                {
                    /* "waveform intensity(0-100) speed loop" */
                    const std::vector<std::string> w = Words(value);
                    def.kind = StateDef::RumbleKind;
                    def.rumble.waveform = w.size() > 0 ? w[0] : std::string();
                    def.rumble.intensity = w.size() > 1 ? std::clamp((float)std::atof(w[1].c_str()) / 100.f, 0.f, 1.f) : 1.f;
                    def.rumble.speed = w.size() > 2 ? (float)std::atof(w[2].c_str()) : 1.f;
                }
                else
                {
                    continue; /* amBX_G_Force etc.: nothing to drive */
                }
                std::vector<std::string> labels;
                for(const Node& st : item.kids)
                    if(st.tag == "state")
                        for(const std::string& w : Words(st.text))
                            labels.push_back(Lower(w));
                const std::string own = Lower(NameOf(item));
                if(!own.empty())
                    labels.push_back(own);
                for(const std::string& l : labels)
                {
                    states[l] = def;
                    stale_states.erase(l);
                    ++res.states;
                }
            }
        }
    }

    static void CollectStates(const Node& n, std::vector<std::string>& out)
    {
        for(const Node& k : n.kids)
            if(k.tag == "state")
                for(const std::string& w : Words(k.text))
                    out.push_back(Lower(w));
    }

    /** NOT binds tightest, then AND, then OR / XOR. Two terms with nothing between
     *  them count as AND. THEN ends the condition. */
    static std::vector<CondOp> ParseCondition(const std::vector<std::string>& words)
    {
        std::vector<CondOp> out;
        std::vector<CondOp::Kind> ops;
        const auto power = [](CondOp::Kind k) { return k == CondOp::Not ? 3 : k == CondOp::And ? 2 : 1; };
        const auto push_op = [&](CondOp::Kind k) {
            while(!ops.empty() && k != CondOp::Not && power(ops.back()) >= power(k))
            {
                out.push_back(CondOp{ops.back(), 0.0, {}});
                ops.pop_back();
            }
            ops.push_back(k);
        };
        bool have_term = false;
        const auto push_term = [&](CondOp term) {
            out.push_back(std::move(term));
            have_term = true;
        };
        for(std::size_t i = 0; i < words.size() && words[i] != "then"; ++i)
        {
            const std::string& w = words[i];
            if(w == "and" || w == "or" || w == "xor")
            {
                if(have_term)
                    push_op(w == "and" ? CondOp::And : w == "or" ? CondOp::Or : CondOp::Xor);
                have_term = false;
                continue;
            }
            double time = 0.0;
            const bool timed = w == "after" || w == "before";
            if(timed && (i + 1 >= words.size() || !ParseTime(words[i + 1], &time)))
                continue;
            if(!timed && (w == "when" || w == "in" || w == "now" || ParseTime(w, &time)))
                continue;
            if(have_term)
            {
                push_op(CondOp::And);
                have_term = false;
            }
            if(w == "not")
                push_op(CondOp::Not);
            else if(timed)
            {
                push_term(CondOp{w == "after" ? CondOp::After : CondOp::Before, time, {}});
                ++i;
            }
            else
                push_term(CondOp{CondOp::Event, 0.0, w});
        }
        while(!ops.empty())
        {
            out.push_back(CondOp{ops.back(), 0.0, {}});
            ops.pop_back();
        }
        return out;
    }

    bool EventActive(const std::string& name, double now) const
    {
        for(const Experience& e : experiences)
            for(const Fragment& f : e.fragments)
                for(const NamedEvent& ev : f.events)
                    if(ev.name == name && now >= ev.start && now < ev.end)
                        return true;
        return false;
    }

    /** `local` = seconds into the current play, `now` = scene time (events). */
    bool Holds(const When& w, double local, double now) const
    {
        std::vector<char> st;
        const auto pop = [&st]() {
            const bool v = st.empty() || st.back() != 0; /* a missing term counts as true */
            if(!st.empty())
                st.pop_back();
            return v;
        };
        for(const CondOp& c : w.cond)
        {
            bool v = true;
            switch(c.kind)
            {
            case CondOp::After: v = local >= c.time; break;
            case CondOp::Before: v = local < c.time; break;
            case CondOp::Event: v = EventActive(c.event, now); break;
            case CondOp::Not: v = !pop(); break;
            default:
            {
                const bool b = pop();
                const bool a = pop();
                v = c.kind == CondOp::And ? (a && b) : c.kind == CondOp::Or ? (a || b) : (a != b);
            }
            }
            st.push_back(v ? 1 : 0);
        }
        return pop();
    }

    static When ParseWhen(const Node& n)
    {
        When w;
        w.cond = ParseCondition(Words(Lower(n.text)));
        w.loc = ParseLocations(ChildTextAll(n, "location"), &w.has_loc, &w.spread);
        w.layers = ParseHeightsOf(n, &w.has_height);
        CollectStates(n, w.states);
        return w;
    }

    void ParseObject(const Node& n, double now, Fragment& frag, SubmitResult& res)
    {
        Object o;
        o.name = NameOf(n);
        o.seq = next_seq++;
        o.msg = msg_no;
        CollectStates(n, o.states);
        o.loc = ParseLocations(ChildTextAll(n, "location"), &o.has_loc, &o.spread);
        if(!o.has_loc)
        {
            o.loc = kAllCells;
            o.spread = kSpreadEverywhere;
        }
        o.layers = ParseHeightsOf(n, &o.has_height);
        o.importance = ImportanceRank(ChildText(n, "importance"));

        double start = 0.0;
        const std::uint64_t seed = o.seq * 4;
        ParseTimeOrRandom(ChildText(n, "start_time"), seed, &start);
        if(!std::isfinite(start))
            start = 0.0;
        double end = kForever;
        double dur = kForever;
        const bool has_end = ParseTimeOrRandom(ChildText(n, "end_time"), seed + 1, &end);
        const bool has_dur = ParseTimeOrRandom(ChildText(n, "duration"), seed + 2, &dur);
        o.start = now + start;
        if(has_dur)
            o.length = dur;
        else if(has_end)
            o.length = std::isfinite(end) ? std::max(0.0, end - start) : kForever;

        for(const Node& k : n.kids)
        {
            if(k.tag == "when")
                o.whens.push_back(ParseWhen(k));
            else if(k.tag == "repeat")
            {
                /* <repeat><count>N<gap>t</gap></count></repeat>; N = plays, 0 = until retracted. */
                const Node* count = Child(k, "count");
                const std::string ctext = count ? Trim(count->text) : Trim(k.text);
                const int c = std::atoi(ctext.c_str());
                o.plays = c <= 0 ? kForever : (double)c;
                double gap = 0.0;
                const Node* g = count ? Child(*count, "gap") : Child(k, "gap");
                if(g && ParseTimeOrRandom(g->text, seed + 3, &gap) && std::isfinite(gap))
                    o.gap = gap;
            }
            else if(k.tag == "at_end")
            {
                for(const Node& r : k.kids)
                    if(r.tag == "retract")
                        o.at_end.push_back(ParseRetract(r));
            }
            else if(k.tag == "object")
            {
                /* Nested objects occur (3 in Hell's Highway): treat as siblings. */
                ParseObject(k, now, frag, res);
            }
        }
        frag.objects.push_back(std::move(o));
        ++res.objects;
    }

    static void ParseEvent(const Node& n, double now, Fragment& frag)
    {
        NamedEvent ev;
        ev.name = Lower(NameOf(n));
        if(ev.name.empty())
            return;
        double t = 0.0;
        ev.start = now;
        if(ParseTime(ChildText(n, "start_time"), &t) && std::isfinite(t))
            ev.start = now + t;
        if(ParseTime(ChildText(n, "duration"), &t))
            ev.end = ev.start + t;
        else if(ParseTime(ChildText(n, "end_time"), &t))
            ev.end = now + t;
        frag.events.push_back(std::move(ev));
    }

    void DefineExperience(const Node& n, double now, SubmitResult& res)
    {
        const std::string name = Lower(NameOf(n));
        Experience* e = FindExperience(name);
        if(!e)
        {
            experiences.push_back(Experience{});
            e = &experiences.back();
            e->name = name;
        }
        res.experiences.push_back(name);
        int level = kLevelNormal;
        bool exclusive = false;
        if(const Node* lv = Child(n, "level"))
            level = LevelRank(lv->text);
        if(const Node* ex = Child(n, "exclusive"))
            exclusive = Lower(Trim(ex->text)) == "yes";
        for(const Node& fn : n.kids)
        {
            if(fn.tag != "fragment")
                continue;
            Fragment frag;
            frag.name = Lower(NameOf(fn));
            frag.level = level;
            frag.exclusive = exclusive;
            for(const Node& on : fn.kids)
            {
                if(on.tag == "object")
                    ParseObject(on, now, frag, res);
                else if(on.tag == "event")
                    ParseEvent(on, now, frag);
                else if(on.tag == "at_end")
                {
                    for(const Node& r : on.kids)
                        if(r.tag == "retract")
                            frag.at_end.push_back(ParseRetract(r));
                }
            }
            auto& frags = e->fragments;
            frags.erase(std::remove_if(frags.begin(), frags.end(), [&](const Fragment& f) { return f.name == frag.name; }),
                        frags.end());
            frags.push_back(std::move(frag));
        }
    }

    void ProcessCommands(const Node& parent, double now, SubmitResult& res)
    {
        for(const Node& k : parent.kids)
        {
            /* Jericho's "stop the fan" wraps its <retract> in a bare <fragment>. */
            if(k.tag == "ambx" || k.tag == "fragment")
                ProcessCommands(k, now, res);
            else if(k.tag == "retract")
            {
                ApplyRetract(ParseRetract(k));
                ++res.retracts;
            }
            else if(k.tag == "media")
                DefineMedia(k, res);
            else if(k.tag == "experience")
                DefineExperience(k, now, res);
        }
    }

    /** Run at_end for objects whose last play is over; drop them. */
    void Expire(double now)
    {
        std::vector<RetractCmd> pending;
        for(Experience& e : experiences)
            for(Fragment& f : e.fragments)
            {
                bool all_done = !f.objects.empty();
                for(Object& o : f.objects)
                {
                    if(!o.finished && now >= o.EndTime())
                    {
                        o.finished = true;
                        for(const RetractCmd& c : o.at_end)
                            pending.push_back(c);
                    }
                    all_done = all_done && o.finished;
                }
                if(all_done)
                    pending.insert(pending.end(), f.at_end.begin(), f.at_end.end());
            }
        for(const RetractCmd& c : pending)
            ApplyRetract(c);
        for(Experience& e : experiences)
            for(Fragment& f : e.fragments)
                f.objects.erase(std::remove_if(f.objects.begin(), f.objects.end(), [](const Object& o) { return o.finished; }),
                                f.objects.end());
    }

    struct Resolved
    {
        bool active = false;
        std::uint16_t loc = 0;
        std::uint8_t spread = kSpreadEverywhere;
        std::uint8_t layers = 0; /* 0 = default heights */
        const StateDef* light = nullptr;
        const StateDef* fan = nullptr;
        const StateDef* rumble = nullptr;
        double fade = 0.0;
        double soft_in = 0.0;
        double soft_out = 0.0;
        float rumble_gain = 1.f;
        std::uint32_t state_whens = 0; /* holding <when>s that set states */
    };

    void ApplyStates(const std::vector<std::string>& labels, Resolved& r) const
    {
        for(const std::string& l : labels)
        {
            const StateDef* d = FindState(l);
            if(!d)
                continue;
            switch(d->kind)
            {
            case StateDef::Light: r.light = d; break;
            case StateDef::Fan: r.fan = d; break;
            case StateDef::RumbleKind: r.rumble = d; break;
            case StateDef::Fade: r.fade = QuickFade(d->fade); break;
            case StateDef::RumbleSoftIn: r.soft_in = d->fade; break;
            case StateDef::RumbleSoftOut: r.soft_out = d->fade; break;
            }
        }
    }

    Resolved Resolve(const Object& o, double now) const
    {
        Resolved r;
        if(now < o.start || now >= o.EndTime())
            return r;
        double local = now - o.start;
        if(std::isfinite(o.length))
        {
            const double period = o.length + o.gap;
            if(o.plays > 1.0 && period > 0.0)
                local = std::fmod(local, period);
            if(local >= o.length)
                return r; /* in the gap between repeats */
        }
        r.loc = o.loc;
        r.spread = o.spread;
        r.layers = o.has_height ? o.layers : 0;
        ApplyStates(o.states, r);
        /* Every <when> that holds adds its locations (Philips: HH's loading
         * screen has open-ended "after N then" whens, and its lights pile up
         * until all nine are lit). The object's own location stays too: the
         * amBX logo sting's sunburst keeps nw lit after its whens add n w, c.
         * An object with no location of its own takes the whens' locations
         * instead (HH's fire flashes light only N), and with none holding it
         * lights nothing (Operation Flashpoint's two located-less white flashes
         * leave every light to the objects under them). */
        bool when_loc = o.has_loc;
        std::uint32_t wi = 0;
        for(const When& w : o.whens)
        {
            ++wi;
            if(!Holds(w, local, now))
                continue;
            if(!w.states.empty())
                r.state_whens |= 1u << (wi % 32);
            if(w.has_loc)
            {
                if(!when_loc)
                {
                    r.loc = w.loc;
                    r.spread = w.spread;
                    when_loc = true;
                }
                else if(w.loc & ~r.loc)
                {
                    r.loc |= w.loc;
                    r.spread = std::max(r.spread, w.spread) == kSpreadEverywhere
                                   ? kSpreadEverywhere
                                   : (std::uint8_t)std::min(254, r.spread + w.spread);
                }
            }
            if(w.has_height)
                r.layers = w.layers;
            ApplyStates(w.states, r);
        }
        if(!when_loc)
            r.loc = 0;
        if(r.soft_in > 0.0)
            r.rumble_gain *= (float)std::clamp(local / r.soft_in, 0.0, 1.0);
        if(r.soft_out > 0.0 && std::isfinite(o.length))
            r.rumble_gain *= (float)std::clamp((o.length - local) / r.soft_out, 0.0, 1.0);
        r.active = r.loc != 0 && (r.light || r.fan || r.rumble);
        return r;
    }
};

Player::Player() : impl_(std::make_unique<Impl>()) {}
Player::~Player() = default;

SubmitResult Player::Submit(const char* text, std::size_t len, double now)
{
    SubmitResult res;
    if(!text || !len)
    {
        res.error = "empty document";
        return res;
    }
    ++impl_->msg_no;
    const Node root = ParseTree(text, len);
    impl_->ProcessCommands(root, now, res);
    res.ok = res.objects > 0 || res.states > 0 || res.retracts > 0;
    if(!res.ok)
        res.error = "no amBX commands found";
    return res;
}

void Player::Retract(const std::vector<std::string>& experiences, const std::vector<std::string>& media)
{
    RetractCmd cmd;
    for(const std::string& e : experiences)
        cmd.experiences.push_back(RetractTarget{Lower(e), {}});
    for(const std::string& m : media)
        cmd.media.push_back(RetractTarget{Lower(m), {}});
    impl_->ApplyRetract(cmd);
}

void Player::Render(double now, Frame& out)
{
    Render(now, now, out);
}

void Player::Render(double now, double fade_now, Frame& out)
{
    Impl& s = *impl_;
    out.Clear();
    s.Expire(now);
    s.last_now = now;

    /* An exclusive fragment, while live, silences only the next level down
     * that holds any fragment (pending ones too). Philips: HH's exclusive
     * urgent hit flash stops the low live fans unless a high reload fragment
     * is waiting to start, in which case the fans keep blowing. */
    unsigned levels_present = 0, exclusive_live = 0;
    std::vector<std::vector<Impl::Resolved>> resolved(s.experiences.size());
    for(std::size_t ei = 0; ei < s.experiences.size(); ++ei)
    {
        const Experience& e = s.experiences[ei];
        for(const Fragment& f : e.fragments)
        {
            if(!f.objects.empty())
                levels_present |= 1u << f.level;
            for(const Object& o : f.objects)
            {
                resolved[ei].push_back(s.Resolve(o, now));
                if(f.exclusive && resolved[ei].back().active)
                    exclusive_live |= 1u << f.level;
            }
        }
    }
    unsigned muted_levels = 0;
    for(int x = 0; x < 8; ++x)
        if(exclusive_live & (1u << x))
            for(int below = x - 1; below >= 0; --below)
                if(levels_present & (1u << below))
                {
                    muted_levels |= 1u << below;
                    break;
                }
    /* Background must not show through where low has been silenced. */
    if(muted_levels & (1u << kLevelLow))
        muted_levels |= 1u << kLevelBackground;

    /* A location is touched when an object comes onto it or leaves it (start,
     * end, or a <when> moving it on or off). A <when> change that keeps the
     * location covered does not count (Philips' HH loading screen kept NE E SE
     * on withdrawn fan values until the screen ended; we only keep withdrawn
     * light values, see RemoveMedia). A <when> that changes
     * the object's states does count, location kept or not (Supreme Commander's
     * menu movie: its 1 s fade <when> handing over to the 3 s one clears the
     * game's withdrawn black everywhere; paused before that, Philips stays
     * dark). Withdrawn (stale) values stop counting on a touched location. */
    {
        std::uint64_t sig[kCompassCells];
        for(int c = 0; c < kCompassCells; ++c)
            sig[c] = kEmptyLocSig;
        for(std::size_t ei = 0; ei < s.experiences.size(); ++ei)
        {
            std::size_t ri = 0;
            for(const Fragment& f : s.experiences[ei].fragments)
                for(const Object& o : f.objects)
                {
                    const Impl::Resolved& r = resolved[ei][ri++];
                    if(!r.loc)
                        continue;
                    const std::uint64_t mix = (o.seq * 0x9E3779B97F4A7C15ull) ^ ((std::uint64_t)r.state_whens * 0xC2B2AE3D27D4EB4Full);
                    for(int c = 0; c < kCompassCells; ++c)
                        if(r.loc & (1u << c))
                            sig[c] = (sig[c] ^ mix) * 1099511628211ull;
                }
        }
        for(int c = 0; c < kCompassCells; ++c)
            if(sig[c] != s.loc_sig[c])
            {
                s.loc_sig[c] = sig[c];
                s.touched[c] = NextTouch();
            }
    }
    auto live_at = [&s](const StateDef* d, int c) { return d && (!d->stale || s.touched[c] < d->stale); };

    struct Best
    {
        int rank = -1;
        std::uint8_t spread = 0xFF;
        std::uint64_t seq = 0;
        std::uint64_t msg = 0;
        const Impl::Resolved* r = nullptr;
    };
    /* Per cell: the best contender, and the current holder if still live. */
    struct Pick
    {
        Best best;
        Best held;
    };
    const std::uint8_t default_layers = g_default_layers.load(std::memory_order_relaxed);
    Pick light_pick[kLightCells];
    Pick fan_pick[kCompassCells];
    Pick rumble_pick[kCompassCells];
    /* Philips' order: higher rank, then narrower location, then the object
     * from the older message (probes: of two equal objects sent a second
     * apart, the first wins, also when a higher one hands the cell back).
     * Within one message Philips' order changes from run to run (heap order,
     * probe with 12 named pairs); the later-declared object stands in. */
    auto consider = [](Pick& p, std::uint64_t holder, int rank, const Impl::Resolved* r, const Object& o) {
        const Best cand{rank, r->spread, o.seq, o.msg, r};
        if(o.seq == holder)
            p.held = cand;
        Best& b = p.best;
        const bool before = o.msg != b.msg ? o.msg < b.msg : o.seq > b.seq;
        if(rank > b.rank || (rank == b.rank && (cand.spread < b.spread || (cand.spread == b.spread && (!b.r || before)))))
            b = cand;
    };
    /* The holder keeps its cell unless something of higher rank arrives, or,
     * at the same rank, an everywhere object arrives while the holder names
     * three or more locations (probes: everywhere takes s from "sw se s",
     * "w sw se s" and "e w sw se s", not from "se s"; nothing narrower ever
     * takes a held cell. Operation Flashpoint's white flash relies on it). */
    auto settle = [](Pick* picks, std::uint64_t* holders, int n, Best* out) {
        for(int i = 0; i < n; ++i)
        {
            const Best& h = picks[i].held;
            const Best& b = picks[i].best;
            const bool keep = h.r && (h.rank > b.rank || (h.rank == b.rank && !(b.spread == kSpreadEverywhere &&
                                                                                 h.spread > kSpreadEverywhere)));
            out[i] = keep ? h : b;
            holders[i] = out[i].r ? out[i].seq : 0;
        }
    };

    for(std::size_t ei = 0; ei < s.experiences.size(); ++ei)
    {
        const Experience& e = s.experiences[ei];
        std::size_t ri = 0;
        for(const Fragment& f : e.fragments)
            for(const Object& o : f.objects)
            {
                const Impl::Resolved& r = resolved[ei][ri++];
                if(!r.active)
                    continue;
                const bool light_ok = !(muted_levels & (1u << f.level)), fan_ok = light_ok,
                           rumble_ok = light_ok;
                const int rank = Rank(f.level, o.importance);
                const std::uint8_t layers = r.layers ? r.layers : default_layers;
                for(int c = 0; c < kCompassCells; ++c)
                {
                    if(!(r.loc & (1u << c)))
                        continue;
                    if(light_ok && live_at(r.light, c))
                        for(int l = 0; l < kHeightLayers; ++l)
                            if(layers & (1u << l))
                                consider(light_pick[LightCell(l, c)], s.light_holder[LightCell(l, c)], rank, &r, o);
                    if(fan_ok && live_at(r.fan, c))
                        consider(fan_pick[c], s.fan_holder[c], rank, &r, o);
                    if(rumble_ok && live_at(r.rumble, c))
                        consider(rumble_pick[c], s.rumble_holder[c], rank, &r, o);
                }
            }
    }
    Best light[kLightCells];
    Best fan[kCompassCells];
    Best rumble[kCompassCells];
    settle(light_pick, s.light_holder, kLightCells, light);
    settle(fan_pick, s.fan_holder, kCompassCells, fan);
    settle(rumble_pick, s.rumble_holder, kCompassCells, rumble);

    for(int c = 0; c < kLightCells; ++c)
    {
        CellFade& cf = s.light[c];
        const double prev_t = cf.dur > 0.0 ? std::clamp((fade_now - cf.t0) / cf.dur, 0.0, 1.0) : 1.0;
        const Rgb shown = cf.has_target ? Lerp(cf.from, cf.target, (float)prev_t) : Rgb{};
        if(light[c].r)
        {
            const Impl::Resolved& r = *light[c].r;
            const Rgb target = r.light->rgb;
            if(!cf.has_target || cf.fading_out || cf.winner != light[c].seq || !SameRgb(target, cf.target))
            {
                /* Philips fades to the new winner at the winner's own fade, also
                 * when dropping back to a weaker object (HH death menu: 4 s). */
                cf.from = shown;
                cf.target = target;
                cf.t0 = fade_now;
                cf.dur = r.fade;
                cf.key = NextFadeKey();
            }
            cf.has_target = true;
            cf.fading_out = false;
            cf.winner = light[c].seq;
            cf.rank = light[c].rank;
            cf.last_fade = r.fade;
        }
        else if(cf.has_target && !cf.fading_out)
        {
            /* Nothing drives this cell any more: Philips switches it off at once
             * (TOCA 3's logo lights go dark the moment their object ends or is
             * retracted; fading out at the last fade speed scored lower in
             * every regression case). */
            cf.from = shown;
            cf.target = Rgb{};
            cf.t0 = fade_now;
            cf.dur = 0.0;
            cf.fading_out = true;
            cf.key = NextFadeKey();
        }
        const double t = cf.dur > 0.0 ? std::clamp((fade_now - cf.t0) / cf.dur, 0.0, 1.0) : 1.0;
        if(cf.fading_out && t >= 1.0)
            cf.has_target = false;
        if(cf.has_target)
        {
            out.light[c] = Lerp(cf.from, cf.target, (float)t);
            out.light_set[c] = true;
            /* A light fading out after its object ended gives way to anything
             * still lit in another source (Philips: HH's realtime lights take
             * over at once when the loading screen ends). */
            out.light_rank[c] = cf.fading_out ? kFadingOutRank : cf.rank;
            out.light_target[c] = cf.target;
            out.light_fade[c] = (float)cf.dur;
            out.light_key[c] = cf.key;
        }
    }
    for(int c = 0; c < kCompassCells; ++c)
    {
        if(fan[c].r)
        {
            out.fan[c] = fan[c].r->fan->fan;
            out.fan_set[c] = true;
        }
        if(rumble[c].r)
        {
            out.rumble[c] = rumble[c].r->rumble->rumble;
            out.rumble[c].intensity *= rumble[c].r->rumble_gain;
            out.rumble_set[c] = true;
        }
    }
}

std::uint64_t Player::TouchedAt(int compass_cell) const
{
    return compass_cell >= 0 && compass_cell < kCompassCells ? impl_->touched[compass_cell] : 0;
}

void Player::Touch(int compass_cell, std::uint64_t serial)
{
    if(compass_cell >= 0 && compass_cell < kCompassCells)
        impl_->touched[compass_cell] = std::max(impl_->touched[compass_cell], serial);
}

void Player::Clear()
{
    const Player* fb = impl_->fallback;
    impl_ = std::make_unique<Impl>();
    impl_->fallback = fb;
}

void Player::SetFallbackMedia(const Player* other)
{
    impl_->fallback = other;
}

void Player::CarryStateFrom(const Player& other, double shift)
{
    Impl& s = *impl_;
    const Impl& o = *other.impl_;
    for(int i = 0; i < kLightCells; ++i)
    {
        s.light[i] = o.light[i];
        s.light[i].t0 += shift;
        s.light_holder[i] = o.light_holder[i];
    }
    for(int c = 0; c < kCompassCells; ++c)
    {
        s.fan_holder[c] = o.fan_holder[c];
        s.rumble_holder[c] = o.rumble_holder[c];
        /* Same markup, same object numbers: coverage that is unchanged at the
         * new time is not a touch. */
        s.loc_sig[c] = o.loc_sig[c];
        s.touched[c] = o.touched[c];
    }
    s.stale_states = o.stale_states;
}

bool Player::Empty() const
{
    for(const Experience& e : impl_->experiences)
        for(const Fragment& f : e.fragments)
            if(!f.objects.empty())
                return false;
    for(const CellFade& c : impl_->light)
        if(c.has_target)
            return false;
    return true;
}

std::size_t Player::ActiveObjectCount() const
{
    std::size_t n = 0;
    for(const Experience& e : impl_->experiences)
        for(const Fragment& f : e.fragments)
            n += f.objects.size();
    return n;
}

} // namespace AmbxPlayer
