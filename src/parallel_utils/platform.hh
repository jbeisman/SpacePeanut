#pragma once

#ifdef __EMSCRIPTEN__
inline constexpr bool IS_WEB = true;
#else
inline constexpr bool IS_WEB = false;
#endif
