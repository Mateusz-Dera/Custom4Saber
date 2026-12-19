#include "bscs/tempo.hpp"

#include <algorithm>
#include <utility>

namespace bscs {

TempoMap::TempoMap(double baseBpm, std::vector<BpmChange> changes) : baseBpm_(baseBpm) {
    // Zero or negative bpm is invalid and treated as no change.
    for (const auto& c : changes)
        if (c.bpm > 0) changes_.push_back(c);
    std::stable_sort(changes_.begin(), changes_.end(),
                     [](const BpmChange& a, const BpmChange& b) { return a.beat < b.beat; });
}

double TempoMap::toBaseBeats(double beat) const {
    double seconds = 0;
    double segStart = 0;
    double bpm = baseBpm_;
    for (const auto& c : changes_) {
        if (c.beat >= beat) break;
        if (c.beat > segStart) {
            seconds += (c.beat - segStart) * 60.0 / bpm;
            segStart = c.beat;
        }
        bpm = c.bpm;
    }
    seconds += (beat - segStart) * 60.0 / bpm;
    return seconds * baseBpm_ / 60.0;
}

bool TempoMap::isConstant() const {
    return std::all_of(changes_.begin(), changes_.end(),
                       [&](const BpmChange& c) { return c.bpm == baseBpm_; });
}

}  // namespace bscs
