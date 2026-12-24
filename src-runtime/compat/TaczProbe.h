// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "TrajectoryModel.h"
#include <string>

namespace bt::compat::tacz {
struct Probe {
    bt::trajectory::TaczCompatibility compatibility = bt::trajectory::TaczCompatibility::Absent;
    bool installed = false;
    bool enabled = false;
    std::string name;
    std::string version;
    std::string reason;
};
Probe probe();
} // namespace bt::compat::tacz
