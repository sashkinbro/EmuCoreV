// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
#pragma once

#include <renderer/types.h>

namespace renderer::vulkan {

/// Lets every sample through and leaves the stencil as it is.
inline bool stencil_does_nothing(const GxmStencilStateOp &op) {
    return op.func == SCE_GXM_STENCIL_FUNC_ALWAYS && op.stencil_fail == SCE_GXM_STENCIL_OP_KEEP
        && op.depth_fail == SCE_GXM_STENCIL_OP_KEEP && op.depth_pass == SCE_GXM_STENCIL_OP_KEEP;
}

/// Whether the dynamic stencil test and operations have to be recorded for this draw although they are the ones recorded last.
/// Arm's Mali driver (DriverFacts::stencil_ops_lost) goes back to the state built into the pipeline, which does nothing, once any
/// other state is recorded after them: a reference, a mask, a depth state, a cull mode, a viewport, a depth bias or a pipeline.
/// Measured on a Mali-G57 with random sequences: only recording them before every draw is right in all of them. A stencil that does
/// nothing is what the driver goes back to, so a draw without a use for the stencil costs nothing.
inline bool stencil_record_again(const bool ops_lost, const bool stencil_test, const GxmStencilStateOp &front, const GxmStencilStateOp &back) {
    return ops_lost && stencil_test && !(stencil_does_nothing(front) && stencil_does_nothing(back));
}

} // namespace renderer::vulkan
