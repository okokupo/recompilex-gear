#pragma once

namespace rx::player {

enum class ParkVerdict { Waiting, Parked, Unverified, StillRunning };

struct ParkPolicy {
    double quietBelow = 8.0;
    double runningAbove = 60.0;
    int quietSamples = 2;
    int maxSamples = 16;
};

class ParkWatch {
public:
    explicit ParkWatch(ParkPolicy policy = {}) : policy(policy) {}

    ParkVerdict Observe(double cpuPercent) {
        ++samples;
        const bool measured = cpuPercent >= 0.0;
        quiet = measured && cpuPercent < policy.quietBelow ? quiet + 1 : 0;
        if (quiet >= policy.quietSamples) return ParkVerdict::Parked;
        if (samples < policy.maxSamples) return ParkVerdict::Waiting;
        if (measured && cpuPercent >= policy.runningAbove) return ParkVerdict::StillRunning;
        return ParkVerdict::Unverified;
    }

    int Samples() const { return samples; }

private:
    ParkPolicy policy;
    int samples = 0;
    int quiet = 0;
};

}
