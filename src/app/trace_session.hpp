#pragma once

namespace app::trace_session
{
#if defined(NOVA_SHOT_TRACE_ENABLED) && NOVA_SHOT_TRACE_ENABLED
void initialize();
void shutdown() noexcept;
#else
inline void initialize() {}
inline void shutdown() noexcept {}
#endif
}
