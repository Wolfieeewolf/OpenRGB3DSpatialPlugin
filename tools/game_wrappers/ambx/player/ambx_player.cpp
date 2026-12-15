// SPDX-License-Identifier: GPL-2.0-only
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
            for(std::size_t k = stack.size(); k-- > 1;)
            {
                if(stack[k]->tag == name)
                {
                    stack.resize(k);
                    break;
                }
            }
            continue;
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

/** Heights of a <location> (nested <height>, Philips' form) or a sibling <height>. */
std::uint8_t ParseHeightsOf(const Node& n, bool* any)
{
    *any = false;
    std::string text;
    if(const Node* loc = Child(n, "location"))
        if(const Node* h = Child(*loc, "height"))
            text = h->text;
    if(text.empty())
        if(const Node* h = Child(n, "height"))
            text = h->text;
    return text.empty() ? 0 : ParseHeights(text, any);
}

std::atomic<std::uint8_t> g_default_layers{kAllLayers};

int LevelRank(const std::string& raw)
{
    const std::string s = Lower(Trim(raw));
    if(s == "low" || s == "background")
        return 0;
    if(s == "high")
        return 2;
    if(s == "urgent" || s == "critical")
        return 3;
    return 1; /* normal / missing */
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
        Fade
    } kind = Light;
    Rgb rgb;
    float fan = 0.f;
    Rumble rumble;
    double fade = 0.0;
    std::string media;    /* lower-case owner media name */
    std::string fragment; /* lower-case owner fragment name */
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

struct When
{
    double after = -kForever;
    double before = kForever;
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

    double EndTime() const
    {
        if(!std::isfinite(length) || !std::isfinite(plays))
            return kForever;
        return start + plays * (length + gap) - gap;
    }
};

struct Fragment
{
    std::string name; /* lower case */
    std::vector<Object> objects;
};

struct Experience
{
    std::string name; /* lower case */
    int level = 1;
    bool exclusive = false;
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
};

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
    return Rank(1, 3);
}

bool LooksLikeMarkup(const void* data, std::size_t len)
{
    const unsigned char* p = (const unsigned char*)data;
    std::size_t i = 0;
    if(len >= 3 && p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF)
        i = 3;
    while(i < len && std::isspace(p[i]))
        ++i;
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
    std::vector<Experience> experiences;
    CellFade light[kLightCells];
    /* Object (seq) holding each cell: Philips never hands a held cell to a
     * newcomer of the same rank, however narrow it is. 0 = free. */
    std::uint64_t light_holder[kLightCells] = {};
    std::uint64_t fan_holder[kCompassCells] = {};
    std::uint64_t rumble_holder[kCompassCells] = {};
    const Player* fallback = nullptr;
    std::uint64_t next_seq = 1;
    double last_now = 0.0;

    const StateDef* FindState(const std::string& label) const
    {
        auto it = states.find(label);
        if(it != states.end())
            return &it->second;
        if(fallback && fallback->impl_.get() != this)
            return fallback->impl_->FindState(label);
        return nullptr;
    }

    Experience* FindExperience(const std::string& name)
    {
        for(Experience& e : experiences)
            if(e.name == name)
                return &e;
        return nullptr;
    }

    void RemoveMedia(const std::string& name, const std::string& fragment)
    {
        for(auto it = states.begin(); it != states.end();)
        {
            if(it->second.media == name && (fragment.empty() || it->second.fragment == fragment))
                it = states.erase(it);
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
            RemoveMedia(t.name, t.fragment);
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
                RetractTarget tf = t;
                tf.fragment = Lower(NameOf(f));
                (k.tag == "experience" ? cmd.experiences : cmd.media).push_back(tf);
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
                    /* Only amBX_fade is used in the wild: <parameter> is the fade time. */
                    if(Lower(value) != "ambx_fade")
                        continue;
                    def.kind = StateDef::Fade;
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

    static When ParseWhen(const Node& n)
    {
        When w;
        const std::vector<std::string> words = Words(Lower(n.text));
        for(std::size_t i = 0; i + 1 < words.size(); ++i)
        {
            double t = 0.0;
            if(words[i] == "after" && ParseTime(words[i + 1], &t))
                w.after = t;
            else if(words[i] == "before" && ParseTime(words[i + 1], &t))
                w.before = t;
        }
        w.loc = ParseLocations(ChildText(n, "location"), &w.has_loc, &w.spread);
        w.layers = ParseHeightsOf(n, &w.has_height);
        CollectStates(n, w.states);
        return w;
    }

    void ParseObject(const Node& n, double now, Fragment& frag, SubmitResult& res)
    {
        Object o;
        o.name = NameOf(n);
        o.seq = next_seq++;
        CollectStates(n, o.states);
        o.loc = ParseLocations(ChildText(n, "location"), &o.has_loc, &o.spread);
        if(!o.has_loc)
        {
            o.loc = kAllCells;
            o.spread = kSpreadEverywhere;
        }
        o.layers = ParseHeightsOf(n, &o.has_height);
        o.importance = ImportanceRank(ChildText(n, "importance"));

        double start = 0.0;
        ParseTime(ChildText(n, "start_time"), &start);
        if(!std::isfinite(start))
            start = 0.0;
        double end = kForever;
        double dur = kForever;
        const bool has_end = ParseTime(ChildText(n, "end_time"), &end);
        const bool has_dur = ParseTime(ChildText(n, "duration"), &dur);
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
                if(g && ParseTime(g->text, &gap) && std::isfinite(gap))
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
        if(const Node* lv = Child(n, "level"))
            e->level = LevelRank(lv->text);
        if(const Node* ex = Child(n, "exclusive"))
            e->exclusive = Lower(Trim(ex->text)) == "yes";
        for(const Node& fn : n.kids)
        {
            if(fn.tag != "fragment")
                continue;
            Fragment frag;
            frag.name = Lower(NameOf(fn));
            for(const Node& on : fn.kids)
                if(on.tag == "object")
                    ParseObject(on, now, frag, res);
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
            if(k.tag == "ambx")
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
                for(Object& o : f.objects)
                    if(!o.finished && now >= o.EndTime())
                    {
                        o.finished = true;
                        for(const RetractCmd& c : o.at_end)
                            pending.push_back(c);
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
        for(const When& w : o.whens)
        {
            if(local < w.after || local >= w.before)
                continue;
            if(w.has_loc)
            {
                r.loc = w.loc;
                r.spread = w.spread;
            }
            if(w.has_height)
                r.layers = w.layers;
            ApplyStates(w.states, r);
        }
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

    /* Exclusive experiences silence lower levels while they have anything live. */
    int exclusive_floor = -1;
    std::vector<std::vector<Impl::Resolved>> resolved(s.experiences.size());
    for(std::size_t ei = 0; ei < s.experiences.size(); ++ei)
    {
        const Experience& e = s.experiences[ei];
        bool live = false;
        for(const Fragment& f : e.fragments)
            for(const Object& o : f.objects)
            {
                resolved[ei].push_back(s.Resolve(o, now));
                live = live || resolved[ei].back().active;
            }
        if(live && e.exclusive)
            exclusive_floor = std::max(exclusive_floor, e.level);
    }

    struct Best
    {
        int rank = -1;
        std::uint8_t spread = 0xFF;
        std::uint64_t seq = 0;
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
    /* Philips' order: higher rank, then narrower location, then (not yet
     * pinned down: an internal order in the engine) the later object. */
    auto consider = [](Pick& p, std::uint64_t holder, int rank, const Impl::Resolved* r, std::uint64_t seq) {
        const Best cand{rank, r->spread, seq, r};
        if(seq == holder)
            p.held = cand;
        Best& b = p.best;
        if(rank > b.rank || (rank == b.rank && (cand.spread < b.spread || (cand.spread == b.spread && seq > b.seq))))
            b = cand;
    };
    /* The holder keeps its cell unless something of higher rank arrives. */
    auto settle = [](Pick* picks, std::uint64_t* holders, int n, Best* out) {
        for(int i = 0; i < n; ++i)
        {
            out[i] = picks[i].held.r && picks[i].held.rank >= picks[i].best.rank ? picks[i].held : picks[i].best;
            holders[i] = out[i].r ? out[i].seq : 0;
        }
    };

    for(std::size_t ei = 0; ei < s.experiences.size(); ++ei)
    {
        const Experience& e = s.experiences[ei];
        if(e.level < exclusive_floor)
            continue;
        std::size_t ri = 0;
        for(const Fragment& f : e.fragments)
            for(const Object& o : f.objects)
            {
                const Impl::Resolved& r = resolved[ei][ri++];
                if(!r.active)
                    continue;
                const int rank = Rank(e.level, o.importance);
                const std::uint8_t layers = r.layers ? r.layers : default_layers;
                for(int c = 0; c < kCompassCells; ++c)
                {
                    if(!(r.loc & (1u << c)))
                        continue;
                    if(r.light)
                        for(int l = 0; l < kHeightLayers; ++l)
                            if(layers & (1u << l))
                                consider(light_pick[LightCell(l, c)], s.light_holder[LightCell(l, c)], rank, &r, o.seq);
                    if(r.fan)
                        consider(fan_pick[c], s.fan_holder[c], rank, &r, o.seq);
                    if(r.rumble)
                        consider(rumble_pick[c], s.rumble_holder[c], rank, &r, o.seq);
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
                /* Stepping up to a stronger object uses its fade; dropping back to a
                 * weaker one (e.g. the black background between repeats) leaves at
                 * the outgoing object's speed, so short flashes still pulse. */
                const bool stepping_down = cf.has_target && !cf.fading_out && light[c].rank < cf.rank;
                cf.from = shown;
                cf.target = target;
                cf.t0 = fade_now;
                cf.dur = stepping_down ? std::min(cf.last_fade, r.fade) : r.fade;
            }
            cf.has_target = true;
            cf.fading_out = false;
            cf.winner = light[c].seq;
            cf.rank = light[c].rank;
            cf.last_fade = r.fade;
        }
        else if(cf.has_target && !cf.fading_out)
        {
            /* Nothing drives this cell any more: fade to black at the last fade speed. */
            cf.from = shown;
            cf.target = Rgb{};
            cf.t0 = fade_now;
            cf.dur = cf.last_fade;
            cf.fading_out = true;
        }
        const double t = cf.dur > 0.0 ? std::clamp((fade_now - cf.t0) / cf.dur, 0.0, 1.0) : 1.0;
        if(cf.fading_out && t >= 1.0)
            cf.has_target = false;
        if(cf.has_target)
        {
            out.light[c] = Lerp(cf.from, cf.target, (float)t);
            out.light_set[c] = true;
            out.light_rank[c] = cf.rank;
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
            out.rumble_set[c] = true;
        }
    }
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
    }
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
