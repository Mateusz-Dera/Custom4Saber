#pragma once
#include <vector>

namespace bscs {

struct BpmChange {
    double beat;
    double bpm;
};

// Re-expresses beats of a map with tempo changes at a constant base BPM.
class TempoMap {
public:
    // changes may come in any order; changes with bpm <= 0 are ignored.
    TempoMap(double baseBpm, std::vector<BpmChange> changes);
    double toBaseBeats(double beat) const;
    // True when there are no changes or all of them equal baseBpm.
    bool isConstant() const;

private:
    double baseBpm_;
    std::vector<BpmChange> changes_;
};

}  // namespace bscs
