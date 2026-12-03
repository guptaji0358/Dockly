#pragma once

#include "dockly_native.h"

// Drives one step machine of the Rust layer: it names a command, `perform` does it and returns the
// answer. A library that cannot answer ends the flow with outcome 0 (nothing done).
namespace Rust {

template <typename Perform>
dn_flow_step runFlow(uint32_t flow, uint32_t flags, int32_t graceMs, Perform perform)
{
    dn_flow state{};
    state.struct_size = sizeof(state);
    state.flow = flow;
    state.flags = flags;
    state.grace_ms = graceMs;
    dn_flow_step step{};
    int32_t reply = 0;
    for (;;) {
        if (dn_flow_next(&state, reply, &step) != DN_OK)
            return {DN_CMD_FINISH, 0, DN_WHY_LOST_TRACK, 0};
        if (step.command == DN_CMD_FINISH)
            return step;
        reply = perform(step);
    }
}

} // namespace Rust
