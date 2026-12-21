// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "protocol/Settings.h"
#include "ll/api/event/input/KeyInputEvent.h"
#include "ll/api/event/input/MouseInputEvent.h"
#include <atomic>
namespace bt::overlay {
void load(std::atomic<unsigned>&);
bool enable();
void disable();
void receive(Settings::Data const&);
void open(uint32_t);
void leave();
bool capturesInput();
bool key(ll::event::KeyInputEvent&);
bool mouse(ll::event::MouseInputEvent&);
} // namespace bt::overlay
