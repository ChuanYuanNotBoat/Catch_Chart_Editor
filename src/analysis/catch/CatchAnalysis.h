#pragma once

#include "document/ChartSnapshot.h"
#include "utils/MathUtils.h"

#include <array>
#include <memory>
#include <optional>

namespace CatchAnalysis
{
enum class Ruleset { Malody, Osu };
enum class Control { Ctb, Pe };
enum class Judge { A, B, C, D, E };
enum class MalodyMod { Normal, PlusDash, PlusRush };
enum class OsuMod { Normal, Easy, HardRockCs };
enum class Grade { Best, CoolPlus, GoodPlus };
enum class Scope { Local, Selection, Global };

struct Config
{
    Ruleset ruleset = Ruleset::Malody;
    Control control = Control::Ctb;
    Judge judge = Judge::C;
    bool pro = false;
    std::optional<double> customCs;
    double osuCs = 5;
    OsuMod osuMod = OsuMod::Normal;
    MalodyMod malodyMod = MalodyMod::Normal;
    std::optional<double> speedOverride;
    Grade target = Grade::Best;
    bool rain = false;

    // Presentation-only settings, including malodyMod, do not enter the solve key.
    Config solveKey() const;
    bool operator==(const Config &other) const;
    double playbackRate() const;
};

struct Interval
{
    double lo = 1;
    double hi = 0;
    bool loOpen = false;
    bool hiOpen = false;
    bool empty() const { return lo > hi || (lo == hi && (loOpen || hiOpen)); }
    bool contains(double x) const
    {
        return !empty() && (loOpen ? lo < x : lo <= x) && (hiOpen ? x < hi : x <= hi);
    }
    double width() const { return empty() ? 0 : hi - lo; }
    Interval intersect(Interval other) const;
    Interval expanded(double amount) const;
};

struct Parameters
{
    bool valid = false;
    bool nonstandard = false;
    double width = 0;
    double speed = 0;
    double fallMs = 0;
    double lateMs = 0;
    double effectiveCs = 0;
    // Disjoint grades in Chart ms relative to the note. Cool and Good
    // exclude their lower endpoint. Osu reference uses one instant.
    std::array<Interval, 3> bands;
};

std::optional<double> csWidth(double cs);
bool validSpeed(double speed);
Parameters parameters(const Config &config, int metaSpeed);
Interval catcherRange(double x, double width);

struct Hyper
{
    int targetIndex = -1;
    int direction = 0;
    double targetX = 0;
    double multiplier = 1;
    double timeoutMs = 0;
    double osuTimeMs = 0;
    double multiplierAt(double x) const;
    bool enabled() const { return targetIndex >= 0; }
};

enum class Movement { Unknown, SharedStep, Teleport, Walk, Dash, Hyper };
struct Transition
{
    Movement movement = Movement::Unknown;
    std::optional<double> slackMs;
    std::optional<double> windowUpperSlackMs;
    Interval peSwitchMs;
    Interval bestPeSwitchMs;
    bool peSwitchEndOpen = false;
    bool conservative = false;
};

struct NoteResult
{
    int noteIndex = -1;
    double noteMs = 0;
    Interval raw;
    Hyper hyper;
    int group = -1;
};

// Projection of ordered contacts at base keyboard Dash. At a position x,
// earliest and negative-latest times are maxima of three affine functions.
struct TimeProfile
{
    double flat = 0;
    double rise = 0;
    double fall = 0;
    double at(double x) const;
};

struct ContactRegion
{
    Interval positions;
    Interval times;
    TimeProfile earliest;
    TimeProfile reverseLatest;
    Interval positionsAt(double timeMs) const;
    QVector<double> breakpoints(Interval visible) const;
};

struct Group
{
    double firstMs = 0;
    Interval raw;
    QVector<Interval> joint;
    Interval baseJoint;
    std::array<ContactRegion, 3> graded;
    QVector<int> noteIndices;
    Hyper hyper;
    Transition incoming;
    bool hyperCarry = false;
    bool hyperAmbiguous = false;
};

struct Reward
{
    int rainIndex = -1;
    double timeMs = 0;
    double beat = 0;
    double x = 0;
    Interval range;
    bool collected = false;
};

struct FixedEvent
{
    double timeMs = 0;
    Interval range;
    int rewardIndex = -1; // A negative index denotes a mandatory normal step.
    Hyper activation;
};

struct RoutePoint
{
    double timeMs = 0;
    double x = 0;
};

struct RainPath
{
    bool solved = false;
    QVector<int> collected;
    QVector<RoutePoint> route;
};
RainPath optimizeRainPath(const QVector<FixedEvent> &events);

struct Result
{
    ChartReadVersion version;
    Config config;
    Parameters params;
    QVector<MathUtils::BpmCacheEntry> timing;
    QVector<NoteResult> byIndex;
    QVector<Group> groups;
    QVector<double> rainBoundariesMs;
    QVector<Reward> rewards;
    QVector<RoutePoint> rainRoute;
    int collectedRewards = 0;
    bool rainSolved = false;
    bool rainLowerBound = false;
    bool rainUsesOrderedSchedule = false;
    bool timingValid = false;
    bool conservative = false;

    double timeAtBeat(double beat) const;
    double beatAtTime(double timeMs) const;
};

using ResultPtr = std::shared_ptr<const Result>;
void solveOrderedContacts(Result &result);
QVector<double> orderedSchedule(const QVector<Group> &groups, Grade grade);
ResultPtr solve(const ChartSnapshot &snapshot, const Config &config);

// A fixed-step CTB envelope using base keyboard Dash. Its breakpoints also
// include the BPM boundaries needed for a piecewise-linear canvas projection.
QVector<double> envelopeBreaks(const Result &result, int leftGroup, Interval times);
Interval baseEnvelopeAt(const Group &left, const Group &right, double timeMs);

} // namespace CatchAnalysis

